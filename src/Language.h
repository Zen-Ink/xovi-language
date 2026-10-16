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
public:
    explicit Language(QObject *parent = nullptr);
    static Language *shared();
    static void observeTranslator(QTranslator *translator);
    QVariant availableLanguages() const { return languages_; }
    QString languageCode() const;
    bool ready() const { return !settings_.isNull(); }
    QString lastScanTime() const { return lastScanTime_; }
    Q_INVOKABLE void rescan();
    Q_INVOKABLE void attachNative(QObject *settings);
    Q_INVOKABLE bool selectLanguage(const QString &code);
    Q_INVOKABLE QString displayName(const QString &code) const;
signals:
    void languagesChanged();
    void languageChanged();
private slots:
    void synchronize();
    void syncPersistedLanguage();
private:
    QVariantList languages_;
    QString lastScanTime_;
    QPointer<QObject> settings_;
    QMetaObject::Connection changed_, destroyed_;
    QFileSystemWatcher watcher_;
    QTimer debounce_;
    void watchSettings();
};
