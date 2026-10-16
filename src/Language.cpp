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

Language::Language(QObject *parent) : QObject(parent) {
    setObjectName("xoviLanguageV1");
    rescan();
    debounce_.setSingleShot(true);
    debounce_.setInterval(150);
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this]() { debounce_.start(); });
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, [this]() { debounce_.start(); });
    connect(&debounce_, &QTimer::timeout, this, &Language::syncPersistedLanguage);
}
Language *Language::shared() {
    static auto *instance = new Language(QCoreApplication::instance());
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
    settings_ = settings;
    watchSettings();
    changed_ = connect(settings, property.notifySignal(), this,
        metaObject()->method(metaObject()->indexOfSlot("synchronize()")));
    destroyed_ = connect(settings, &QObject::destroyed, this, [this]() {
        settings_.clear();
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
    emit languageChanged();
}
bool Language::selectLanguage(const QString &code) {
    if (!settings_) return false;
    bool found = false;
    for (const auto &row : languages_) if (row.toMap().value("code").toString() == code) found = true;
    if (!found || !settings_->setProperty("languageCode", code)) return false;
    synchronize();
    return settings_->property("languageCode").toString() == code;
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
