// Actual language service, without fabricated native settings or preference writes.
#include "Language.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QTextStream>
#include <QResource>
#include <QSocketNotifier>
#include <unistd.h>
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc < 2) return 2;
    for (int i = 2; i < argc; ++i) if (!QResource::registerResource(argv[i])) return 2;
    Language language(&app, QFileInfo(QString::fromLocal8Bit(argv[1])).absoluteFilePath());
    if (!language.ipcListening()) { QTextStream(stderr) << "Socket unavailable\n"; return 1; }
    QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&input, &QSocketNotifier::activated, &language, [&] {
        char buffer[128];
        const auto count = ::read(STDIN_FILENO, buffer, sizeof(buffer));
        if (count <= 0) { input.setEnabled(false); return; }
        const QByteArray command(buffer, int(count));
        if (command.trimmed() == "rescan") language.rescan();
        if (command.trimmed() == "quit") app.quit();
    });
    QTextStream(stdout) << "Language IPC listening; nativeReady=false\n";
    return app.exec();
}
