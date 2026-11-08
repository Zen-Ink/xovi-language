#include "Language.h"
#include "xovi-i18n.h"
#include "xovi.h"
#include <QtQml>
#include <QFile>
extern "C" void _xovi_construct() {
    qAddPreRoutine(+[]() { Language::shared(); });
    qmlRegisterSingletonType<Language>("org.xovi.Language", 1, 0, "Language",
        [](QQmlEngine *engine, QJSEngine *) -> QObject * {
            XoviI18n::attach(engine, QStringLiteral("xovi-native-settings"));
            auto *service = Language::shared();
            QQmlEngine::setObjectOwnership(service, QQmlEngine::CppOwnership);
            return service;
        });
    QFile release("/etc/os-release");
    if (!release.open(QIODevice::ReadOnly)) return;
    const auto data = release.readAll();
    const char *patch = nullptr;
#if defined(__arm__)
    QByteArray version;
    for (const auto &line : data.split('\n'))
        if (line.startsWith("IMG_VERSION=")) version = line.mid(12).replace('"', QByteArray()).trimmed();
    if (version == "3.30.0.109") patch = r$language330Rm2;
    else
#endif
    if (data.contains("3.29.")) patch = r$language329;
    else if (data.contains("3.28.")) patch = r$language328;
    else if (data.contains("3.27.")) patch = r$language327;
    if (patch) qt_resource_rebuilder$qmldiff_add_external_diff(patch, "xovi-language native language hooks");
}
extern "C" bool override$_ZN16QCoreApplication17installTranslatorEP11QTranslator(QTranslator *translator) {
    auto original = reinterpret_cast<bool (*)(QTranslator *)>($_ZN16QCoreApplication17installTranslatorEP11QTranslator);
    const bool installed = original(translator);
    if (installed) Language::observeTranslator(translator);
    return installed;
}
extern "C" bool override$_ZN16QCoreApplication16removeTranslatorEP11QTranslator(QTranslator *translator) {
    auto original = reinterpret_cast<bool (*)(QTranslator *)>($_ZN16QCoreApplication16removeTranslatorEP11QTranslator);
    const bool removed = original(translator);
    if (removed) Language::forgetTranslator(translator);
    return removed;
}
