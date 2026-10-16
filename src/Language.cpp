#include "Language.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaProperty>
#include <QSet>
#include <QThread>
#include <QSettings>
#include <QFileInfo>
#include <QUuid>

Language::Language(QObject *parent, const QString &socketPath) : QObject(parent),
    instanceId_(QUuid::createUuid().toString(QUuid::WithoutBraces)) {
    setObjectName("xoviLanguageV1");
    connect(this, &Language::languagesChanged, this, &Language::publish);
    connect(this, &Language::languageChanged, this, &Language::publish);
    connect(this, &Language::selectionChanged, this, &Language::publish);
    rescan();
    debounce_.setSingleShot(true);
    debounce_.setInterval(150);
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this]() { debounce_.start(); });
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, [this]() { debounce_.start(); });
    connect(&debounce_, &QTimer::timeout, this, &Language::syncPersistedLanguage);
    persistenceTimer_.setInterval(100);
    connect(&persistenceTimer_, &QTimer::timeout, this, &Language::confirmPersistence);
    if (!socketPath.isEmpty()) {
        startIpc(socketPath);
        if (!ipcListening()) qWarning("[xovi-language] Local language endpoint unavailable");
    }
}
Language *Language::shared() {
    // Never open the device endpoint in a renderer or host inspection process.
    static auto *instance = new Language(QCoreApplication::instance(),
        QFileInfo(QCoreApplication::applicationFilePath()).fileName() == "xochitl"
            ? QStringLiteral("/home/root/.local/share/xovi-language/control.sock") : QString());
    return instance;
}
QString Language::languageCode() const {
    return QCoreApplication::instance()->property("xoviNativeUiLanguage").toString();
}
void Language::rescan() {
    QJsonObject names;
    QFile mappings(":/xovi-language/data/lang_mappings.json");
    if (mappings.open(QIODevice::ReadOnly))
        names = QJsonDocument::fromJson(mappings.readAll()).object()["languageNames"].toObject();
    QSet<QString> codes{QStringLiteral("en")};
    for (const auto &path : {QStringLiteral("/usr/share/remarkable/xochitl/translations"), QStringLiteral(":/i18n/translations")}) {
        for (const auto &file : QDir(path).entryList({"reMarkable_*.qm"}, QDir::Files)) {
            // Advertise usable native catalogs only; never present a broken Chinese option.
            QTranslator catalog;
            if (catalog.load(QDir(path).filePath(file))) codes.insert(file.mid(11, file.size()-14));
        }
    }
    auto sorted = codes.values();
    sorted.sort();
    languages_.clear();
    for (const auto &code : sorted)
        languages_.append(QVariantMap{{"code", code}, {"name", names.value(code).toString(code)}});
    lastScanTime_ = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    emit languagesChanged();
}
QString Language::displayName(const QString &code) const {
    for (const auto &entry : languages_) {
        const auto row = entry.toMap();
        if (row.value("code").toString() == code) return row.value("name").toString();
    }
    return code;
}
void Language::attachNative(QObject *settings) {
    if (!settings || settings == settings_) return;
    const auto index = settings->metaObject()->indexOfProperty("languageCode");
    if (index < 0) return;
    const auto property = settings->metaObject()->property(index);
    if (!property.isWritable() || !property.hasNotifySignal()) return;
    disconnect(changed_);
    disconnect(destroyed_);
    persistenceTimer_.stop();
    selectionPending_ = selectionPersisted_ = false;
    selectionError_ = operation_.isEmpty() ? QString() : QStringLiteral("native-replaced");
    emit selectionChanged();
    settings_ = settings;
    watchSettings();
    changed_ = connect(settings, property.notifySignal(), this,
        metaObject()->method(metaObject()->indexOfSlot("synchronize()")));
    destroyed_ = connect(settings, &QObject::destroyed, this, [this]() {
        settings_.clear();
        persistenceTimer_.stop();
        selectionPending_ = selectionPersisted_ = false;
        selectionError_ = QStringLiteral("native-unavailable");
        emit selectionChanged();
        emit languageChanged();
    });
    rescan();
    synchronize();
}
void Language::synchronize() {
    if (!settings_) return;
    const auto code = settings_->property("languageCode").toString();
    if (code.isEmpty()) return;
    QCoreApplication::instance()->setProperty("xoviNativeUiLanguage", code);
    if (selectionPending_ && code != requestedCode_) {
        persistenceTimer_.stop();
        selectionPending_ = selectionPersisted_ = false;
        selectionError_ = QStringLiteral("selection-conflict");
        emit selectionChanged();
    }
    emit languageChanged();
}
bool Language::selectLanguage(const QString &code) {
    return beginSelection(code, QUuid::createUuid().toString(QUuid::WithoutBraces));
}
bool Language::beginSelection(const QString &code, const QString &operationId) {
    if (selectionPending_) return false;
    operation_ = {{"operationId", operationId}, {"requestedCode", code}};
    selectionPersisted_ = false;
    auto failed = [this](const char *error) {
        persistenceTimer_.stop();
        selectionPending_ = false;
        selectionError_ = QString::fromLatin1(error);
        emit selectionChanged();
        return false;
    };
    if (!settings_) return failed("native-unavailable");
    bool found = false;
    for (const auto &row : languages_) if (row.toMap().value("code").toString() == code) found = true;
    if (!found) return failed("language-unavailable");
    requestedCode_ = code;
    selectionError_.clear();
    selectionPending_ = true;
    persistenceElapsed_.start();
    emit selectionChanged();
    if (!settings_ || !settings_->setProperty("languageCode", code) || !settings_ || settings_->property("languageCode").toString() != code)
        return failed("native-rejected");
    if (!selectionPending_) return false;
    synchronize();
    confirmPersistence();
    if (selectionPending_) persistenceTimer_.start();
    return true;
}
void Language::confirmPersistence() {
    if (!selectionPending_) return;
    QString persistedCode;
    // Same precedence as Core. Native settings are the only writer here.
    for (const auto *path : {"/data/xochitl.conf", "/var/lib/uboot/xochitl/xochitl.conf", "/home/root/.config/remarkable/xochitl.conf"}) {
        if (!QFile::exists(QString::fromLatin1(path))) continue;
        QSettings persisted(QString::fromLatin1(path), QSettings::IniFormat);
        persisted.sync();
        if (persisted.status() != QSettings::NoError) break;
        persistedCode = persisted.value("Language").toString().replace('-', '_');
        if (!persistedCode.isEmpty()) break;
    }
    if (persistedCode == "en_US") persistedCode = "en";
    selectionPersisted_ = settings_ && settings_->property("languageCode").toString() == requestedCode_
        && persistedCode == requestedCode_;
    if (!selectionPersisted_ && persistenceElapsed_.elapsed() < 3000) return;
    persistenceTimer_.stop();
    selectionPending_ = false;
    if (!selectionPersisted_) selectionError_ = QStringLiteral("persistence-unconfirmed");
    emit selectionChanged();
}
void Language::watchSettings() {
    for (const auto *path : {"/data", "/var/lib/uboot/xochitl", "/home/root/.config/remarkable"}) {
        const QString directory = QString::fromLatin1(path);
        if (QDir(directory).exists() && !watcher_.directories().contains(directory)) watcher_.addPath(directory);
        const auto file = directory + "/xochitl.conf";
        if (QFile::exists(file) && !watcher_.files().contains(file)) watcher_.addPath(file);
    }
}
void Language::syncPersistedLanguage() {
    if (!settings_) return;
    watchSettings();
    if (selectionPending_) { confirmPersistence(); return; }
    // Preserve external profile-language refresh, with one process-wide owner.
    // Never read fallback files during attach/startup over native startup state.
    for (const auto *path : {"/data/xochitl.conf", "/var/lib/uboot/xochitl/xochitl.conf", "/home/root/.config/remarkable/xochitl.conf"}) {
        if (!QFile::exists(QString::fromLatin1(path))) continue;
        QSettings persisted(QString::fromLatin1(path), QSettings::IniFormat);
        auto code = persisted.value("Language").toString().replace('-', '_');
        if (code.isEmpty()) continue;
        if (code == "en_US") code = "en";
        if (settings_->property("languageCode").toString() != code) selectLanguage(code);
        break;
    }
}
void Language::observeTranslator(QTranslator *translator) {
    if (!translator) return;
    const auto file = translator->filePath().section('/', -1);
    if (!file.startsWith("reMarkable_") || !file.endsWith(".qm")) return;
    const auto code = translator->language();
    auto *app = QCoreApplication::instance();
    if (!app || code.isEmpty()) return;
    auto publish = [code]() {
        auto *service = shared();
        // A bound native LanguageSettings is the authority, including English
        // transitions where Qt removes a translator without installing another.
        if (service->ready()) service->synchronize();
        else {
            QCoreApplication::instance()->setProperty("xoviNativeUiLanguage", code);
            emit service->languageChanged();
        }
    };
    if (QThread::currentThread() == app->thread()) publish();
    else QMetaObject::invokeMethod(app, publish, Qt::QueuedConnection);
}
