#pragma once
#include <QObject>
#include <QPointer>
#include <QList>
#include <QVariant>
#include <QTranslator>
#include <QFileSystemWatcher>
#include <QTimer>
#include <QLocalServer>
#include <QLocalSocket>
#include <QFile>
#include <QJsonObject>
#include <QHash>
#include <QQueue>
#include <QSet>
#include <QElapsedTimer>
#include <memory>

class Language : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariant availableLanguages READ availableLanguages NOTIFY languagesChanged)
    Q_PROPERTY(QString languageCode READ languageCode NOTIFY languageChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY languageChanged)
    Q_PROPERTY(bool readable READ readable NOTIFY languageChanged)
    Q_PROPERTY(QString languageSource READ languageSource NOTIFY languageChanged)
    Q_PROPERTY(QString lastScanTime READ lastScanTime NOTIFY languagesChanged)
    Q_PROPERTY(bool selectionPending READ selectionPending NOTIFY selectionChanged)
    Q_PROPERTY(bool selectionPersisted READ selectionPersisted NOTIFY selectionChanged)
    Q_PROPERTY(QString selectionError READ selectionError NOTIFY selectionChanged)
    Q_PROPERTY(QString nativeLanguageCode READ nativeLanguageCode NOTIFY languageChanged)
    Q_PROPERTY(QString persistedLanguageCode READ persistedLanguageCode NOTIFY selectionChanged)
    Q_PROPERTY(QString persistenceSource READ persistenceSource NOTIFY selectionChanged)
public:
    explicit Language(QObject *parent = nullptr, const QString &socketPath = {});
    ~Language() override;
    bool ipcListening() const { return server_.isListening(); }
    static Language *shared();
    static void observeTranslator(QTranslator *translator);
    static void forgetTranslator(QTranslator *translator);
    QVariant availableLanguages() const { return languages_; }
    QString languageCode() const;
    bool ready() const { return !settings_.isNull(); }
    bool readable() const { return !languageSource().isEmpty(); }
    QString languageSource() const;
    QString lastScanTime() const { return lastScanTime_; }
    bool selectionPending() const { return selectionPending_; }
    bool selectionPersisted() const { return selectionPersisted_; }
    QString selectionError() const { return selectionError_; }
    QString nativeLanguageCode() const;
    QString persistedLanguageCode() const { return persistedReadback_; }
    QString persistenceSource() const { return persistenceSource_; }
    Q_INVOKABLE void rescan();
    Q_INVOKABLE void attachNative(QObject *settings);
    Q_INVOKABLE void attachNavigationHost(QObject *host);
    Q_INVOKABLE void attachLanguageView(QObject *view);
    Q_INVOKABLE bool selectLanguage(const QString &code);
    Q_INVOKABLE QString displayName(const QString &code) const;
    Q_INVOKABLE double bindingTimingBegin(int kind) const;
    Q_INVOKABLE void bindingTimingEnd(int kind, double started) const;
signals:
    void languagesChanged();
    void languageChanged();
    void selectionChanged();
private slots:
    void synchronize();
    void syncPersistedLanguage();
    void confirmPersistence();
    void checkNavigationReturn();
private:
    struct BindingTiming {
        quint64 entered = 0, completed = 0, crossedIn = 0;
        qint64 totalNs = 0, maxNs = 0, firstStartNs = -1, lastStartNs = -1, lastEndNs = -1;
    };
    struct BindingSnapshot {
        QString operation, phase, end;
        qint64 startEpochMs = 0, endEpochMs = 0, durationNs = 0;
        BindingTiming timings[3];
    };
    mutable BindingTiming bindingTimings_[3];
    BindingSnapshot bindingSnapshots_[4];
    int bindingSnapshotCount_ = 0, bindingSnapshotsDropped_ = 0;
    mutable QElapsedTimer bindingTimingClock_;
    qint64 bindingTimingWindowStartNs_ = 0;
    qint64 bindingTimingWindowEpochMs_ = 0;
    mutable bool bindingTimingActive_ = false;
    QString bindingTimingOperation_;
    QString bindingTimingPhase_;
    void bindingTimingTransition(const QString &operationId, const QString &nextPhase);
    struct Client { QByteArray input; bool subscribed = false; QTimer *deadline = nullptr; quint64 traceId = 0; };
    QLocalServer server_;
    std::unique_ptr<QFile> socketLock_;
    QHash<QLocalSocket *, Client> clients_;
    quint64 nextTraceId_ = 0;
    QString instanceId_;
    quint64 revision_ = 0;
    QJsonObject operation_;
    QHash<QString, QJsonObject> operations_;
    QQueue<QString> operationOrder_;
    void startIpc(const QString &path);
    void readClient(QLocalSocket *socket);
    void handleRequest(QLocalSocket *socket, const QJsonObject &request);
    void send(QLocalSocket *socket, const QJsonObject &message);
    QJsonObject snapshot() const;
    QJsonObject bindingDiagnostic() const;
    void publish();
    bool beginSelection(const QString &code, const QString &operationId);
    QVariantList languages_;
    QString lastScanTime_;
    QPointer<QObject> settings_;
    struct NativeTranslator {
        QPointer<QTranslator> object;
        QMetaObject::Connection destroyed;
    };
    QList<NativeTranslator> nativeTranslators_;
    bool nativeObservationEstablished_ = false;
    bool nativeRefreshScheduled_ = false;
    void removeNativeTranslator(QTranslator *translator);
    void scheduleNativeLanguageRefresh();
    void refreshNativeLanguage();
    QPointer<QObject> navigationHost_, preparedView_;
    QString preparationId_;
    QSet<QString> finishedPreparations_;
    QQueue<QString> finishedPreparationOrder_;
    QHash<QString, QString> navigationReturnStates_;
    QMetaObject::Connection viewVisibleChanged_;
    void rememberNavigationReturn(const QString &operationId, const QString &state);
    bool prepareNavigation(const QString &operationId);
    bool finishNavigation(const QString &operationId);
    QMetaObject::Connection changed_, destroyed_;
    QFileSystemWatcher watcher_;
    QTimer debounce_;
    QTimer persistenceTimer_;
    QString requestedCode_, selectionError_;
    QString initialNativeCode_, persistedReadback_, persistenceSource_;
    bool writingNative_ = false, nativeTargetObserved_ = false;
    bool nativeCheckScheduled_ = false;
    bool selectionPending_ = false, selectionPersisted_ = false;
    QElapsedTimer persistenceElapsed_;
    void watchSettings();
};
