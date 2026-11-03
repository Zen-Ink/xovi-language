#include "Language.h"
#include "xovi.h"
#include <QtQml>
#include <QFile>
#include <QQmlDebuggingEnabler>
#include <cstdlib>
#include <cstring>
#include <limits.h>
#include <unistd.h>
extern "C" void _xovi_construct() {
    // Explicit, private QA-only opt-in; normal launches do not enable debugging.
    const char *profile = std::getenv("NFJ_QA_QML_PROFILER");
    if (profile && std::strcmp(profile, "1") == 0) {
        char executable[PATH_MAX];
        const auto length = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
        if (length > 0 && length < static_cast<ssize_t>(sizeof(executable) - 1)) {
            executable[length] = '\0';
            const char *name = std::strrchr(executable, '/');
            if (name && std::strcmp(name + 1, "xochitl") == 0) {
                QQmlDebuggingEnabler::enableDebugging(true);
                qInfo("[xovi-language] QA profiler public enable invoked before QML registration");
            }
        }
    }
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
