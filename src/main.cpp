#include "Language.h"
#include "xovi.h"
#include <QtQml>
#include <QFile>
#include <cstring>
extern "C" void _xovi_construct() {
    qAddPreRoutine(+[]() { Language::shared(); });
    qmlRegisterSingletonType<Language>("org.xovi.Language", 1, 0, "Language",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            auto *service = Language::shared();
            QQmlEngine::setObjectOwnership(service, QQmlEngine::CppOwnership);
            return service;
        });
    QFile release("/etc/os-release");
    if (!release.open(QIODevice::ReadOnly)) return;
    const auto data = release.readAll();
    const char *patch = nullptr;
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
// The firmware constructs LanguageSettings in C++ before its settings page is
// opened. Observe its own change signal rather than constructing a second owner.
extern "C" void override$_ZN11QMetaObject8activateEP7QObjectPKS_iPPv(
    QObject *sender, const QMetaObject *meta, int localSignal, void **arguments) {
    const bool languageSignal = sender && meta
        && std::strcmp(meta->className(), "xofm::libs::localization::LanguageSettings") == 0
        && localSignal == meta->indexOfSignal("languageCodeChanged()") - meta->methodOffset();
    QPointer<QObject> settings = languageSignal ? sender : nullptr;
    auto original = reinterpret_cast<void (*)(QObject *, const QMetaObject *, int, void **)>(
        $_ZN11QMetaObject8activateEP7QObjectPKS_iPPv);
    original(sender, meta, localSignal, arguments);
    if (!settings || !QCoreApplication::instance()) return;
    QMetaObject::invokeMethod(QCoreApplication::instance(), [settings] {
        if (settings) Language::shared()->attachNative(settings.data());
    }, Qt::QueuedConnection);
}
