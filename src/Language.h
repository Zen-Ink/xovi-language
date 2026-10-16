#pragma once
#include <QObject>
#include <QPointer>
#include <QVariant>
#include <QTranslator>
#include <QFileSystemWatcher>
#include <QTimer>

class Language : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariant availableLanguages READ availableLanguages NOTIFY languagesChanged)
    Q_PROPERTY(QString languageCode READ languageCode NOTIFY languageChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY languageChanged)
    Q_PROPERTY(QString lastScanTime READ lastScanTime NOTIFY languagesChanged)
    Q_PROPERTY(bool selectionPending READ selectionPending NOTIFY selectionChanged)
    Q_PROPERTY(bool selectionPersisted READ selectionPersisted NOTIFY selectionChanged)
    Q_PROPERTY(QString selectionError READ selectionError NOTIFY selectionChanged)
public:
    explicit Language(QObject *parent = nullptr);
    static Language *shared();
    static void observeTranslator(QTranslator *translator);
    QVariant availableLanguages() const { return languages_; }
    QString languageCode() const;
    bool ready() const { return !settings_.isNull(); }
    QString lastScanTime() const { return lastScanTime_; }
    bool selectionPending() const { return selectionPending_; }
    bool selectionPersisted() const { return selectionPersisted_; }
    QString selectionError() const { return selectionError_; }
    Q_INVOKABLE void rescan();
    Q_INVOKABLE void attachNative(QObject *settings);
    Q_INVOKABLE bool selectLanguage(const QString &code);
    Q_INVOKABLE QString displayName(const QString &code) const;
signals:
    void languagesChanged();
    void languageChanged();
    void selectionChanged();
private slots:
    void synchronize();
    void syncPersistedLanguage();
    void confirmPersistence();
private:
    QVariantList languages_;
    QString lastScanTime_;
    QPointer<QObject> settings_;
    QMetaObject::Connection changed_, destroyed_;
    QFileSystemWatcher watcher_;
    QTimer debounce_;
    QTimer persistenceTimer_;
    QString requestedCode_, selectionError_;
    bool selectionPending_ = false, selectionPersisted_ = false;
    int persistenceAttempts_ = 0;
    void watchSettings();
};
