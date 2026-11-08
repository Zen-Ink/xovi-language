#include "Language.h"
#include "xovi-i18n.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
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

namespace {
QString normalizedLanguage(QString code) {
    code.replace('-', '_');
    return code == "en_US" ? QStringLiteral("en") : code;
}
}

Language::Language(QObject *parent, const QString &socketPath) : QObject(parent),
    instanceId_(QUuid::createUuid().toString(QUuid::WithoutBraces)) {
    setObjectName("xoviLanguageV1");
    XoviI18n::prepareCatalog(QStringLiteral("xovi-native-settings"));
    bindingTimingClock_.start();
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
QString Language::nativeLanguageCode() const {
    return settings_ ? normalizedLanguage(settings_->property("languageCode").toString()) : QString();
}
QString Language::languageSource() const {
    if (selectionPending_) return {};
    const auto published = normalizedLanguage(languageCode());
    if (published.isEmpty()) return {};
    if (settings_)
        return nativeLanguageCode() == published ? QStringLiteral("native-settings") : QString();
    for (const auto &entry : nativeTranslators_) {
        if (!entry.object) continue;
        return normalizedLanguage(entry.object->language()) == published
            ? QStringLiteral("native-translator") : QString();
    }
    return nativeObservationEstablished_ && published == "en" ? QStringLiteral("native-source") : QString();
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
    const double started = bindingTimingBegin(2);
    QString result = code;
    for (const auto &entry : languages_) {
        const auto row = entry.toMap();
        if (row.value("code").toString() == code) { result = row.value("name").toString(); break; }
    }
    bindingTimingEnd(2, started);
    return result;
}
double Language::bindingTimingBegin(int kind) const {
    if (QThread::currentThread() != thread() || !bindingTimingActive_ || kind < 0 || kind >= 3) return -1;
    auto &timing = bindingTimings_[kind];
    const qint64 now = bindingTimingClock_.nsecsElapsed();
    ++timing.entered;
    const qint64 relative = now - bindingTimingWindowStartNs_;
    if (timing.firstStartNs < 0) timing.firstStartNs = relative;
    timing.lastStartNs = relative;
    return static_cast<double>(now);
}
void Language::bindingTimingEnd(int kind, double started) const {
    if (QThread::currentThread() != thread() || !bindingTimingActive_ || kind < 0 || kind >= 3) return;
    auto &timing = bindingTimings_[kind];
    if (started < 0 || started < bindingTimingWindowStartNs_) { ++timing.crossedIn; return; }
    const qint64 now = bindingTimingClock_.nsecsElapsed();
    const qint64 duration = qMax<qint64>(0, now - static_cast<qint64>(started));
    ++timing.completed;
    timing.lastEndNs = now - bindingTimingWindowStartNs_;
    timing.totalNs += duration;
    timing.maxNs = qMax(timing.maxNs, duration);
}
void Language::bindingTimingTransition(const QString &operationId, const QString &nextPhase) {
    const qint64 boundary = bindingTimingClock_.nsecsElapsed();
    const qint64 epoch = QDateTime::currentMSecsSinceEpoch();
    if (bindingTimingActive_) {
        if (bindingSnapshotCount_ < 4) {
            auto &snapshot = bindingSnapshots_[bindingSnapshotCount_++];
            snapshot.operation = bindingTimingOperation_;
            snapshot.phase = bindingTimingPhase_;
            snapshot.end = nextPhase;
            snapshot.startEpochMs = bindingTimingWindowEpochMs_;
            snapshot.endEpochMs = epoch;
            snapshot.durationNs = boundary - bindingTimingWindowStartNs_;
            for (int kind = 0; kind < 3; ++kind) snapshot.timings[kind] = bindingTimings_[kind];
        } else {
            ++bindingSnapshotsDropped_;
        }
        bindingTimingActive_ = false;
    }
    if (nextPhase.isEmpty()) {
        for (int index = 0; index < bindingSnapshotCount_; ++index) {
            const auto &snapshot = bindingSnapshots_[index];
            for (int kind = 0; kind < 3; ++kind) {
                const auto &timing = snapshot.timings[kind];
                qInfo().noquote() << "[xovi-language] binding diagnostic operation=" << snapshot.operation
                                  << "phase=" << snapshot.phase << "end=" << snapshot.end << "kind=" << kind
                                  << "start-epoch-ms=" << snapshot.startEpochMs << "end-epoch-ms=" << snapshot.endEpochMs
                                  << "window-ns=" << snapshot.durationNs << "entered=" << timing.entered
                                  << "completed=" << timing.completed << "crossed-in=" << timing.crossedIn
                                  << "open=" << timing.entered - timing.completed << "total-ns=" << timing.totalNs
                                  << "max-ns=" << timing.maxNs << "first-start-ns=" << timing.firstStartNs
                                  << "last-start-ns=" << timing.lastStartNs << "last-end-ns=" << timing.lastEndNs;
            }
        }
        if (bindingSnapshotsDropped_) qWarning() << "[xovi-language] binding diagnostic dropped snapshots=" << bindingSnapshotsDropped_;
        bindingSnapshotCount_ = bindingSnapshotsDropped_ = 0;
    }
    if (!nextPhase.isEmpty()) {
        for (auto &timing : bindingTimings_) timing = {};
        bindingTimingWindowStartNs_ = bindingTimingClock_.nsecsElapsed();
        bindingTimingWindowEpochMs_ = QDateTime::currentMSecsSinceEpoch();
        bindingTimingOperation_ = operationId;
        bindingTimingPhase_ = nextPhase;
        bindingTimingActive_ = true;
    }
}
void Language::attachNative(QObject *settings) {
    if (!settings || settings == settings_) return;
    const auto index = settings->metaObject()->indexOfProperty("languageCode");
    if (index < 0) return;
    const auto property = settings->metaObject()->property(index);
    if (!property.isWritable() || !property.hasNotifySignal()) return;
    if (bindingTimingActive_) bindingTimingTransition(bindingTimingOperation_, {});
    disconnect(changed_);
    disconnect(destroyed_);
    persistenceTimer_.stop();
    selectionPending_ = selectionPersisted_ = false;
    selectionError_ = operation_.isEmpty() ? QString() : QStringLiteral("native-replaced");
    emit selectionChanged();
    settings_ = settings;
    nativeObservationEstablished_ = true;
    watchSettings();
    changed_ = connect(settings, property.notifySignal(), this,
        metaObject()->method(metaObject()->indexOfSlot("synchronize()")));
    destroyed_ = connect(settings, &QObject::destroyed, this, [this]() {
        if (bindingTimingActive_) bindingTimingTransition(bindingTimingOperation_, {});
        settings_.clear();
        persistenceTimer_.stop();
        selectionPending_ = selectionPersisted_ = false;
        selectionError_ = QStringLiteral("native-unavailable");
        emit selectionChanged();
        emit languageChanged();
        scheduleNativeLanguageRefresh();
    });
    rescan();
    synchronize();
}
void Language::attachNavigationHost(QObject *host) {
    if (host && host->thread() == thread()) {
        navigationHost_ = host;
        // This existing hook runs when the native MainView is constructed,
        // after startup translation setup, without opening a settings page.
        nativeObservationEstablished_ = true;
        scheduleNativeLanguageRefresh();
    }
}
void Language::attachLanguageView(QObject *view) {
    if (preparationId_.isEmpty() || !view || view->thread() != thread() || preparedView_ == view) return;
    preparedView_ = view;
    const auto operationId = preparationId_;
    disconnect(viewVisibleChanged_);
    const auto visibleIndex = view->metaObject()->indexOfProperty("visible");
    if (visibleIndex >= 0) {
        const auto visible = view->metaObject()->property(visibleIndex);
        if (visible.hasNotifySignal())
            viewVisibleChanged_ = connect(view, visible.notifySignal(), this,
                metaObject()->method(metaObject()->indexOfSlot("checkNavigationReturn()")));
    }
    connect(view, &QObject::destroyed, this, [this, operationId] {
        if (preparationId_ == operationId) {
            qInfo().noquote() << "[xovi-language] return diagnostic page-destroyed operation=" << operationId
                              << "epoch-ms=" << QDateTime::currentMSecsSinceEpoch();
            preparedView_.clear();
            rememberNavigationReturn(operationId, QStringLiteral("confirmed"));
        }
    });
}
void Language::rememberNavigationReturn(const QString &operationId, const QString &state) {
    if (!finishedPreparations_.contains(operationId)) {
        finishedPreparations_.insert(operationId);
        finishedPreparationOrder_.enqueue(operationId);
        while (finishedPreparationOrder_.size() > 64) {
            const auto expired = finishedPreparationOrder_.dequeue();
            finishedPreparations_.remove(expired);
            navigationReturnStates_.remove(expired);
        }
    }
    navigationReturnStates_[operationId] = state;
    qInfo().noquote() << "[xovi-language] return diagnostic state operation=" << operationId
                      << "state=" << state << "epoch-ms=" << QDateTime::currentMSecsSinceEpoch();
    if (state != "pending" && preparationId_ == operationId) {
        disconnect(viewVisibleChanged_);
        preparedView_.clear();
        preparationId_.clear();
    }
}
void Language::checkNavigationReturn() {
    if (preparationId_.isEmpty() || navigationReturnStates_.value(preparationId_) != "pending" || !preparedView_) return;
    if (!preparedView_->property("visible").toBool()) {
        qInfo().noquote() << "[xovi-language] return diagnostic page-hidden operation=" << preparationId_
                          << "epoch-ms=" << QDateTime::currentMSecsSinceEpoch();
        rememberNavigationReturn(preparationId_, QStringLiteral("confirmed"));
    }
}
bool Language::prepareNavigation(const QString &operationId) {
    if (finishedPreparations_.contains(operationId)) return false;
    if (!preparationId_.isEmpty()) return preparationId_ == operationId;
    if (ready()) return true;
    if (!navigationHost_) return false;
    preparationId_ = operationId;
    QVariant opened;
    if (!QMetaObject::invokeMethod(navigationHost_, "xoviLanguageOpen", Q_RETURN_ARG(QVariant, opened)) || !opened.toBool()) {
        preparationId_.clear();
        return false;
    }
    return true;
}
bool Language::finishNavigation(const QString &operationId) {
    if ((!preparationId_.isEmpty() && preparationId_ != operationId) || selectionPending_) return false;
    if (finishedPreparations_.contains(operationId)) return true;
    auto view = preparedView_;
    if (!view || !view->property("visible").toBool()) {
        if (bindingTimingActive_ && bindingTimingOperation_ == operationId)
            bindingTimingTransition(operationId, {});
        rememberNavigationReturn(operationId, QStringLiteral("unknown"));
        return true;
    }
    rememberNavigationReturn(operationId, QStringLiteral("pending"));
    if (!bindingTimingActive_ || bindingTimingOperation_ == operationId) {
        bindingTimingTransition(operationId, QStringLiteral("pending-to-marker"));
    } else {
        qInfo().noquote() << "[xovi-language] binding diagnostic skipped overlapping operation=" << operationId;
    }
    // Bounded GUI-event-loop markers distinguish delayed dispatch from a slow
    // IPC handler; they neither close the page nor alter return state.
    auto elapsed = std::make_shared<QElapsedTimer>();
    elapsed->start();
    for (const int delay : {0, 200, 500, 1000, 2000}) {
        QTimer::singleShot(delay, Qt::PreciseTimer, this, [this, operationId, delay, elapsed] {
            const auto markerElapsed = elapsed->elapsed();
            const auto markerEpoch = QDateTime::currentMSecsSinceEpoch();
            if (delay == 0 && bindingTimingActive_ && bindingTimingOperation_ == operationId) {
                bindingTimingTransition(operationId, {});
            }
            qInfo().noquote() << "[xovi-language] return diagnostic event-loop operation=" << operationId
                              << "due-ms=" << delay << "elapsed-ms=" << markerElapsed
                              << "epoch-ms=" << markerEpoch;
        });
    }
    if (!QMetaObject::invokeMethod(view, "xoviLanguageClose", Qt::QueuedConnection))
        rememberNavigationReturn(operationId, QStringLiteral("unknown"));
    qInfo().noquote() << "[xovi-language] return diagnostic finish-exit operation=" << operationId
                      << "elapsed-ms=" << elapsed->elapsed() << "epoch-ms=" << QDateTime::currentMSecsSinceEpoch();
    return true;
}
void Language::synchronize() {
    if (!settings_) return;
    const auto code = nativeLanguageCode();
    if (code.isEmpty()) return;
    if (selectionPending_) {
        // Native setter/translator callbacks can run before the setter commits
        // its property. Inspect after the stack unwinds, never classify an echo
        // notification's transient value as an external competing operation.
        if (!writingNative_ && !nativeCheckScheduled_) {
            nativeCheckScheduled_ = true;
            const auto operationId = operation_.value("operationId").toString();
            QTimer::singleShot(0, this, [this, operationId] {
                nativeCheckScheduled_ = false;
                if (selectionPending_ && operation_.value("operationId").toString() == operationId)
                    confirmPersistence();
            });
        }
        // A setter/translator notification is not saved-language evidence.
        return;
    }
    const auto operationId = operation_.value("operationId").toString();
    QElapsedTimer diagnostic;
    diagnostic.start();
    qInfo().noquote() << "[xovi-language] synchronize diagnostic property-enter operation=" << operationId
                      << "epoch-ms=" << QDateTime::currentMSecsSinceEpoch();
    QCoreApplication::instance()->setProperty("xoviNativeUiLanguage", code);
    qInfo().noquote() << "[xovi-language] synchronize diagnostic property-exit operation=" << operationId
                      << "elapsed-ms=" << diagnostic.elapsed() << "epoch-ms=" << QDateTime::currentMSecsSinceEpoch();
    qInfo().noquote() << "[xovi-language] synchronize diagnostic signal-enter operation=" << operationId
                      << "epoch-ms=" << QDateTime::currentMSecsSinceEpoch();
    diagnostic.restart();
    emit languageChanged();
    qInfo().noquote() << "[xovi-language] synchronize diagnostic signal-exit operation=" << operationId
                      << "elapsed-ms=" << diagnostic.elapsed() << "epoch-ms=" << QDateTime::currentMSecsSinceEpoch();
}
bool Language::selectLanguage(const QString &code) {
    return beginSelection(code, QUuid::createUuid().toString(QUuid::WithoutBraces));
}
bool Language::beginSelection(const QString &code, const QString &operationId) {
    if (selectionPending_) return false;
    if (bindingTimingActive_) bindingTimingTransition(bindingTimingOperation_, {});
    operation_ = {{"operationId", operationId}, {"requestedCode", code}};
    selectionPersisted_ = false;
    auto failed = [this](const char *error) {
        if (bindingTimingActive_ && bindingTimingOperation_ == operation_.value("operationId").toString())
            bindingTimingTransition(bindingTimingOperation_, {});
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
    bindingTimingTransition(operationId, QStringLiteral("native-setter"));
    requestedCode_ = code;
    initialNativeCode_ = nativeLanguageCode();
    nativeTargetObserved_ = false;
    persistedReadback_.clear();
    persistenceSource_.clear();
    selectionError_.clear();
    selectionPending_ = true;
    persistenceElapsed_.start();
    emit selectionChanged();
    writingNative_ = true;
    qInfo().noquote() << "[xovi-language] select native-set enter operation=" << operationId << "code=" << code;
    const bool accepted = settings_ && settings_->setProperty("languageCode", code);
    qInfo().noquote() << "[xovi-language] select native-set exit operation=" << operationId << "accepted=" << accepted;
    writingNative_ = false;
    if (bindingTimingActive_ && bindingTimingOperation_ == operationId)
        bindingTimingTransition(operationId, QStringLiteral("persistence"));
    if (!accepted || !settings_)
        return failed("native-rejected");
    if (!selectionPending_) return false;
    synchronize();
    if (selectionPending_) persistenceTimer_.start();
    return true;
}
void Language::confirmPersistence() {
    if (!selectionPending_ || writingNative_) return;
    const auto nativeCode = nativeLanguageCode();
    if (nativeCode == requestedCode_) nativeTargetObserved_ = true;
    else if (nativeTargetObserved_ || nativeCode != initialNativeCode_) {
        persistenceTimer_.stop();
        selectionPending_ = selectionPersisted_ = false;
        selectionError_ = QStringLiteral("selection-conflict");
        if (bindingTimingActive_) bindingTimingTransition(bindingTimingOperation_, {});
        emit selectionChanged();
        return;
    }
    QString persistedCode;
    bool readError = false;
    persistenceSource_.clear();
    // Same precedence as Core. Native settings are the only writer here.
    for (const auto *path : {"/data/xochitl.conf", "/var/lib/uboot/xochitl/xochitl.conf", "/home/root/.config/remarkable/xochitl.conf"}) {
        if (!QFile::exists(QString::fromLatin1(path))) continue;
        persistenceSource_ = QString::fromLatin1(path);
        QSettings persisted(QString::fromLatin1(path), QSettings::IniFormat);
        persisted.sync();
        if (persisted.status() != QSettings::NoError) { readError = true; break; }
        persistedCode = persisted.value("Language").toString().replace('-', '_');
        if (!persistedCode.isEmpty()) break;
    }
    persistedCode = normalizedLanguage(persistedCode);
    persistedReadback_ = persistedCode;
    selectionPersisted_ = !readError && settings_ && nativeLanguageCode() == requestedCode_
        && persistedCode == requestedCode_;
    if (!selectionPersisted_ && persistenceElapsed_.elapsed() < 3000) return;
    persistenceTimer_.stop();
    selectionPending_ = false;
    if (selectionPersisted_) {
        selectionError_.clear();
        synchronize();
    } else if (readError) selectionError_ = QStringLiteral("persistence-read-error");
    else if (nativeLanguageCode() != requestedCode_) selectionError_ = QStringLiteral("native-unconfirmed");
    else if (!persistedCode.isEmpty()) selectionError_ = QStringLiteral("persistence-mismatch");
    else selectionError_ = QStringLiteral("persistence-unconfirmed");
    qInfo().noquote() << "[xovi-language] select finished operation=" << operation_.value("operationId").toString()
                      << "persisted=" << selectionPersisted_ << "error=" << selectionError_;
    const auto timingOperation = operation_.value("operationId").toString();
    if (bindingTimingActive_ && bindingTimingOperation_ == timingOperation) {
        if (selectionPersisted_ && preparationId_ == timingOperation)
            bindingTimingTransition(timingOperation, QStringLiteral("persisted-to-finish"));
        else
            bindingTimingTransition(timingOperation, {});
    }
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
    auto *app = QCoreApplication::instance();
    if (!app) return;
    const QPointer<QTranslator> observed(translator);
    auto publish = [observed]() {
        if (!observed) return;
        auto *service = shared();
        service->removeNativeTranslator(observed.data());
        NativeTranslator entry;
        entry.object = observed;
        entry.destroyed = connect(observed.data(), &QObject::destroyed, service,
            [service, address = observed.data()] { service->removeNativeTranslator(address); });
        // Qt searches the most recently installed translator first. Reinstall
        // moves the same live object to the front, rather than retaining history.
        service->nativeTranslators_.prepend(entry);
        service->nativeObservationEstablished_ = true;
        service->scheduleNativeLanguageRefresh();
    };
    if (QThread::currentThread() == app->thread()) publish();
    else QMetaObject::invokeMethod(app, publish, Qt::QueuedConnection);
}
void Language::forgetTranslator(QTranslator *translator) {
    auto *app = QCoreApplication::instance();
    if (!app || !translator) return;
    auto forget = [translator] { shared()->removeNativeTranslator(translator); };
    if (QThread::currentThread() == app->thread()) forget();
    else QMetaObject::invokeMethod(app, forget, Qt::QueuedConnection);
}
void Language::removeNativeTranslator(QTranslator *translator) {
    bool removed = false;
    for (auto it = nativeTranslators_.begin(); it != nativeTranslators_.end();) {
        if (!it->object || it->object.data() == translator) {
            disconnect(it->destroyed);
            it = nativeTranslators_.erase(it);
            removed = true;
        } else ++it;
    }
    if (removed) scheduleNativeLanguageRefresh();
}
void Language::scheduleNativeLanguageRefresh() {
    if (nativeRefreshScheduled_) return;
    nativeRefreshScheduled_ = true;
    QTimer::singleShot(0, this, [this] {
        nativeRefreshScheduled_ = false;
        refreshNativeLanguage();
    });
}
void Language::refreshNativeLanguage() {
    // Selection completion still owns persistence confirmation and publication.
    // Coalescing remove/install avoids exposing a transient English value.
    if (selectionPending_) return;
    if (settings_) { synchronize(); return; }
    QString code;
    bool installed = false;
    for (const auto &entry : nativeTranslators_) {
        if (!entry.object) continue;
        installed = true;
        code = normalizedLanguage(entry.object->language());
        break;
    }
    if (!installed) {
        if (!nativeObservationEstablished_) return;
        code = QStringLiteral("en");
    }
    QCoreApplication::instance()->setProperty("xoviNativeUiLanguage", code);
    emit languageChanged();
}
