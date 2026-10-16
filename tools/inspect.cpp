// Read-only host diagnostic for the actual built plugin and installed RCC data.
#include <QCoreApplication>
#include <QLibrary>
#include <QResource>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTextStream>
#include <QVariant>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QScopedPointer>
#include <QEventLoop>
#include <QTimer>
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    QLibrary plugin(QString::fromLocal8Bit(argv[1]));
    plugin.setLoadHints(QLibrary::PreventUnloadHint);
    if (!plugin.load()) { qCritical("%s", qPrintable(plugin.errorString())); return 1; }
    const auto construct = reinterpret_cast<void (*)()>(plugin.resolve("_xovi_construct"));
    if (!construct) { qCritical("Plugin construct export is unavailable"); return 1; }
    construct();
    QCoreApplication app(argc, argv);
    for (int i = 2; i < argc; ++i) {
        if (!QResource::registerResource(QString::fromLocal8Bit(argv[i]))) {
            qCritical("Cannot register resource: %s", argv[i]); return 1;
        }
    }
    auto *service = app.findChild<QObject *>("xoviLanguageV1", Qt::FindDirectChildrenOnly);
    if (!service) { qCritical("Language service was not created at application startup"); return 1; }
    if (!QMetaObject::invokeMethod(service, "rescan", Qt::DirectConnection)) return 1;
    QJsonArray dynamicPages;
    for (int generation = 0; generation < 2; ++generation) {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"QML(import QtQml 2.15
QtObject {
    property QtObject page: Qt.createQmlObject('import QtQml 2.15; import org.xovi.Language 1.0; QtObject { property int languageCount: Language.availableLanguages.length; property bool nativeReady: Language.ready; property string languageCode: Language.languageCode; property bool pending: Language.selectionPending }', this, 'dynamic-intro-language')
})QML", QUrl("inmemory:/IntroLanguageInspection.qml"));
        if (component.isLoading()) {
            QEventLoop loading;
            QObject::connect(&component, &QQmlComponent::statusChanged, &loading, &QEventLoop::quit);
            QTimer::singleShot(5000, &loading, &QEventLoop::quit);
            loading.exec();
        }
        QScopedPointer<QObject> root(component.create());
        if (!root) {
            for (const auto &error : component.errors()) QTextStream(stderr) << error.toString() << '\n';
            return 1;
        }
        auto *page = root->property("page").value<QObject *>();
        if (!page) { qCritical() << "Dynamic language page unavailable" << root->property("page"); return 1; }
        QMetaObject::invokeMethod(service, "rescan", Qt::DirectConnection);
        app.processEvents();
        dynamicPages.append(QJsonObject{{"engineGeneration", generation},
            {"languageCount", page->property("languageCount").toInt()},
            {"nativeReady", page->property("nativeReady").toBool()},
            {"languageCode", page->property("languageCode").toString()},
            {"selectionPending", page->property("pending").toBool()}});
    }
    const QJsonObject result{
        {"service", service->objectName()},
        {"ready", service->property("ready").toBool()},
        {"languageCode", service->property("languageCode").toString()},
        {"availableLanguages", QJsonArray::fromVariantList(service->property("availableLanguages").toList())},
        {"dynamicPages", dynamicPages}
    };
    QTextStream(stdout) << QJsonDocument(result).toJson();
    return 0;
}
