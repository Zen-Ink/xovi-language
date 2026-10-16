// Read-only host diagnostic for the actual built plugin and installed RCC data.
#include <QCoreApplication>
#include <QLibrary>
#include <QResource>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTextStream>
#include <QVariant>
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    QLibrary plugin(QString::fromLocal8Bit(argv[1]));
    plugin.setLoadHints(QLibrary::PreventUnloadHint);
    if (!plugin.load()) { qCritical("%s", qPrintable(plugin.errorString())); return 1; }
    const auto construct = reinterpret_cast<void (*)()>(plugin.resolve("_xovi_construct"));
    if (!construct) return 1;
    construct();
    QCoreApplication app(argc, argv);
    for (int i = 2; i < argc; ++i) {
        if (!QResource::registerResource(QString::fromLocal8Bit(argv[i]))) {
            qCritical("Cannot register resource: %s", argv[i]); return 1;
        }
    }
    auto *service = app.findChild<QObject *>("xoviLanguageV1", Qt::FindDirectChildrenOnly);
    if (!service) return 1;
    if (!QMetaObject::invokeMethod(service, "rescan", Qt::DirectConnection)) return 1;
    const QJsonObject result{
        {"service", service->objectName()},
        {"ready", service->property("ready").toBool()},
        {"languageCode", service->property("languageCode").toString()},
        {"availableLanguages", QJsonArray::fromVariantList(service->property("availableLanguages").toList())}
    };
    QTextStream(stdout) << QJsonDocument(result).toJson();
    return 0;
}
