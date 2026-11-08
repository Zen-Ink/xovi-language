#include "Language.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QMetaProperty>
#include <QMetaMethod>
#include <QThread>
#include <QGuiApplication>
#include <QWindow>
#include <QQmlContext>
#include <QQmlEngine>
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
constexpr int maxFrame = 4096, maxOutput = 65536, maxClients = 16, maxOperations = 64;
bool validId(const QString &id) {
    static const QRegularExpression pattern("^[A-Za-z0-9._:-]{1,128}$");
    return pattern.match(id).hasMatch();
}
}

Language::~Language() {
    server_.close();
    for (auto *socket : clients_.keys()) {
        socket->disconnect(this);
        socket->abort();
        delete socket;
    }
    clients_.clear();
}

void Language::startIpc(const QString &path) {
    const auto failed = [](const char *stage, int error = 0) {
        qWarning("[xovi-language] IPC startup failed: stage=%s error=%d", stage, error);
    };
    const auto directory = QFileInfo(path).absolutePath();
    const auto directoryBytes = QFile::encodeName(directory);
    const auto socketBytes = QFile::encodeName(path);
    if (!QFileInfo(path).isAbsolute() || socketBytes.size() >= int(sizeof(sockaddr_un{}.sun_path))) {
        failed("socket-path"); return;
    }
    struct stat info{};
    if (::lstat(directoryBytes.constData(), &info) != 0) {
        if (!QDir().mkpath(directory) || ::chmod(directoryBytes.constData(), 0700)) {
            failed("create-directory", errno); return;
        }
    }
    if (::lstat(directoryBytes.constData(), &info) || !S_ISDIR(info.st_mode)
        || info.st_uid != geteuid() || (info.st_mode & 0077)) {
        failed("directory-access", errno); return;
    }
    // This endpoint is local to one kernel. Keep a stable lock inode and let the
    // kernel release ownership on exit, independent of machine-id/boot metadata.
    const auto lockPath = QFile::encodeName(path + ".lock");
    const int fd = ::open(lockPath.constData(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) { failed("open-lock", errno); return; }
    auto lock = std::make_unique<QFile>();
    if (!lock->open(fd, QIODevice::ReadWrite, QFileDevice::AutoCloseHandle)) {
        failed("adopt-lock", int(lock->error())); ::close(fd); return;
    }
    if (::fstat(fd, &info) || !S_ISREG(info.st_mode) || info.st_uid != geteuid()) {
        failed("lock-owner", errno); return;
    }
    if (::flock(fd, LOCK_EX | LOCK_NB)) { failed("lock-busy", errno); return; }
    if (::lstat(socketBytes.constData(), &info) == 0) {
        if (!S_ISSOCK(info.st_mode) || info.st_uid != geteuid()) {
            failed("socket-owner"); return;
        }
        QLocalSocket probe;
        probe.connectToServer(path);
        if (probe.waitForConnected(100)) { failed("already-listening"); return; }
        if (probe.error() != QLocalSocket::ConnectionRefusedError
            && probe.error() != QLocalSocket::ServerNotFoundError) {
            failed("socket-probe", int(probe.error())); return;
        }
        if (!QLocalServer::removeServer(path)) { failed("remove-stale-socket", errno); return; }
    }
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    server_.setMaxPendingConnections(maxClients);
    if (!server_.listen(path)) { failed("listen", int(server_.serverError())); return; }
    if (::chmod(socketBytes.constData(), 0600)) {
        failed("socket-access", errno); server_.close(); return;
    }
    socketLock_ = std::move(lock);
    qInfo("[xovi-language] Local language endpoint listening");
    connect(&server_, &QLocalServer::newConnection, this, [this] {
        if (persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
            qInfo().noquote() << "[xovi-language] IPC newConnection enter elapsed-ms=" << persistenceElapsed_.elapsed();
        while (server_.hasPendingConnections()) {
            auto *socket = server_.nextPendingConnection();
            if (!socket) continue;
            struct ucred peer{};
            socklen_t length = sizeof(peer);
            if (clients_.size() >= maxClients || getsockopt(int(socket->socketDescriptor()),
                SOL_SOCKET, SO_PEERCRED, &peer, &length) || peer.uid != geteuid()) {
                socket->abort(); socket->deleteLater(); continue;
            }
            auto *deadline = new QTimer(socket);
            deadline->setSingleShot(true);
            deadline->setInterval(5000);
            connect(deadline, &QTimer::timeout, socket, &QLocalSocket::abort);
            deadline->start();
            socket->setReadBufferSize(maxFrame + 1);
            const auto traceId = ++nextTraceId_;
            clients_.insert(socket, {{}, false, deadline, traceId});
            char byte;
            const auto peekResult = ::recv(int(socket->socketDescriptor()), &byte, 1, MSG_PEEK | MSG_DONTWAIT);
            const int peekError = peekResult < 0 ? errno : 0;
            if (persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000) {
                qInfo().noquote() << "[xovi-language] IPC accept connection=" << traceId
                                  << "elapsed-ms=" << persistenceElapsed_.elapsed()
                                  << "buffered=" << socket->bytesAvailable()
                                  << "kernel-peek-result=" << peekResult << "kernel-peek-error=" << peekError;
            }
            connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
                if (clients_.contains(socket) && persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
                    qInfo().noquote() << "[xovi-language] IPC disconnect connection=" << clients_.value(socket).traceId
                                      << "elapsed-ms=" << persistenceElapsed_.elapsed();
                clients_.remove(socket); socket->deleteLater();
            });
            connect(socket, &QLocalSocket::readyRead, this, [this, socket, traceId] {
                if (clients_.contains(socket) && persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
                    qInfo().noquote() << "[xovi-language] IPC readyRead connection=" << clients_.value(socket).traceId
                                      << "elapsed-ms=" << persistenceElapsed_.elapsed() << "buffered=" << socket->bytesAvailable();
                readClient(socket);
                if (persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
                    qInfo().noquote() << "[xovi-language] IPC readyRead return connection=" << traceId
                                      << "elapsed-ms=" << persistenceElapsed_.elapsed();
            });
            if (peekResult > 0 && !socket->bytesAvailable()) {
                const bool ready = socket->waitForReadyRead(0);
                if (persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
                    qInfo().noquote() << "[xovi-language] IPC immediate-read connection=" << traceId
                                      << "elapsed-ms=" << persistenceElapsed_.elapsed() << "ready=" << ready;
            }
            if (clients_.contains(socket) && socket->bytesAvailable()) readClient(socket);
            if (persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
                qInfo().noquote() << "[xovi-language] IPC accept iteration return connection=" << traceId
                                  << "elapsed-ms=" << persistenceElapsed_.elapsed();
        }
        if (persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
            qInfo().noquote() << "[xovi-language] IPC newConnection return elapsed-ms=" << persistenceElapsed_.elapsed();
    });
}

QJsonObject Language::snapshot() const {
    return {{"instanceId", instanceId_}, {"revision", QString::number(revision_)},
        {"ready", ready()}, {"readable", readable()}, {"languageSource", languageSource()}, {"languageCode", languageCode()},
        {"nativeLanguageCode", nativeLanguageCode()}, {"persistedLanguageCode", persistedReadback_},
        {"persistenceSource", persistenceSource_},
        {"availableLanguages", QJsonArray::fromVariantList(languages_)},
        {"operation", operation_.isEmpty() ? QJsonObject{{"state", "idle"}} : operation_}};
}

QJsonObject Language::bindingDiagnostic() const {
    QJsonObject result{{"schema", 1}, {"bound", ready()}, {"readOnly", true},
        {"scope", "bound-settings-and-parent-chain"}, {"publicStartupGetterEstablished", false},
        {"objectNames", "omitted-unclassified"}, {"propertyValuesRead", false},
        {"nativeMethodsInvoked", false}};
    QJsonArray chain;
    // Inspect only the named candidate in the GUI window's QML contexts. This
    // diagnostic never creates a QML component or mutates a native object.
    QJsonArray contexts;
    const auto windows = QGuiApplication::allWindows();
    for (int i = 0; i < windows.size() && i < 8; ++i) {
        auto *context = QQmlEngine::contextForObject(windows.at(i));
        if (!context || !context->engine()) continue;
        for (auto *candidate : {context, context->engine()->rootContext()}) {
            if (!candidate) continue;
            const auto value = candidate->contextProperty(QStringLiteral("languageSettings"));
            auto *object = value.value<QObject *>();
            contexts.append(QJsonObject{{"scope", candidate == context ? "window" : "root"},
                {"objectFound", object != nullptr},
                {"className", object ? QString::fromLatin1(object->metaObject()->className()).left(128) : QString()}});
            if (candidate == context->engine()->rootContext()) break;
        }
    }
    result["startupContexts"] = contexts;
    QObject *object = settings_.data();
    constexpr int maxNodes = 6, maxProperties = 16, maxMethods = 16;
    // This runs synchronously on the service thread; no event processing or
    // arbitrary property reads. Never follow children or QObject-valued properties.
    while (object && chain.size() < maxNodes) {
        if (object->thread() != QThread::currentThread()) {
            result["stopReason"] = "different-thread";
            break;
        }
        const auto *meta = object->metaObject();
        QJsonArray properties, methods;
        for (int i = 0; i < meta->propertyCount() && i < maxProperties; ++i) {
            const auto property = meta->property(i);
            properties.append(QJsonObject{{"name", QString::fromLatin1(property.name()).left(128)},
                {"type", QString::fromLatin1(property.typeName()).left(128)},
                {"readable", property.isReadable()}, {"writable", property.isWritable()},
                {"notify", property.hasNotifySignal()}});
        }
        // Prioritize declarations on the actual class over inherited QObject
        // methods; count/truncation explicitly prevents treating this as complete.
        for (int i = meta->methodOffset(); i < meta->methodCount() && methods.size() < maxMethods; ++i) {
            const auto method = meta->method(i);
            methods.append(QJsonObject{{"signature", QString::fromLatin1(method.methodSignature()).left(256)},
                {"returnType", QString::fromLatin1(method.typeName()).left(128)},
                {"access", int(method.access())}, {"kind", int(method.methodType())}});
        }
        chain.append(QJsonObject{{"depth", chain.size()},
            {"className", QString::fromLatin1(meta->className()).left(128)},
            {"properties", properties}, {"propertyCount", meta->propertyCount()},
            {"propertiesTruncated", meta->propertyCount() > maxProperties},
            {"declaredMethods", methods}, {"declaredMethodCount", meta->methodCount() - meta->methodOffset()},
            {"methodsTruncated", meta->methodCount() - meta->methodOffset() > maxMethods}});
        object = object->parent();
    }
    result["chain"] = chain;
    result["chainTruncated"] = object != nullptr;
    return result;
}

void Language::publish() {
    ++revision_;
    if (!operation_.isEmpty()) {
        const auto id = operation_.value("operationId").toString();
        const auto previous = operations_.value(id);
        if (previous.isEmpty() || previous.value("state") == "pending") {
            operation_["state"] = selectionPending_ ? "pending" : selectionPersisted_ ? "persisted" : "error";
            operation_["error"] = selectionError_;
            if (previous.isEmpty()) operationOrder_.enqueue(id);
            operations_[id] = operation_;
        } else {
            // Completed operations are historical results, not current language.
            operation_ = previous;
        }
        while (operationOrder_.size() > maxOperations) operations_.remove(operationOrder_.dequeue());
    }
    const QJsonObject event{{"v", 1}, {"event", "language.changed"}, {"snapshot", snapshot()}};
    for (auto *socket : clients_.keys())
        if (clients_.value(socket).subscribed) send(socket, event);
}

void Language::send(QLocalSocket *socket, const QJsonObject &message) {
    const auto frame = QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
    if (frame.size() > maxOutput || socket->bytesToWrite() + frame.size() > maxOutput) {
        socket->abort(); return;
    }
    const auto written = socket->write(frame);
    if (clients_.contains(socket) && persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
        qInfo().noquote() << "[xovi-language] IPC write connection=" << clients_.value(socket).traceId
                          << "elapsed-ms=" << persistenceElapsed_.elapsed() << "id=" << message.value("id").toString()
                          << "written=" << written << "frame-bytes=" << frame.size();
    if (written != frame.size()) { socket->abort(); return; }
    const auto queued = socket->bytesToWrite();
    const bool flushed = socket->flush();
    if (clients_.contains(socket) && persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
        qInfo().noquote() << "[xovi-language] IPC flush connection=" << clients_.value(socket).traceId
                          << "elapsed-ms=" << persistenceElapsed_.elapsed() << "id=" << message.value("id").toString()
                          << "queued-before=" << queued << "queued-after=" << socket->bytesToWrite()
                          << "flushed=" << flushed;
}

void Language::readClient(QLocalSocket *socket) {
    if (!clients_.contains(socket)) return;
    static thread_local int readDepth = 0;
    struct ReadTrace {
        int &depth;
        const quint64 connection;
        const QElapsedTimer &elapsed;
        ReadTrace(int &d, quint64 c, const QElapsedTimer &e) : depth(d), connection(c), elapsed(e) {
            ++depth;
            if (elapsed.isValid() && elapsed.elapsed() < 15000)
                qInfo().noquote() << "[xovi-language] IPC readClient enter connection=" << connection
                                  << "depth=" << depth << "elapsed-ms=" << elapsed.elapsed();
        }
        ~ReadTrace() {
            if (elapsed.isValid() && elapsed.elapsed() < 15000)
                qInfo().noquote() << "[xovi-language] IPC readClient return connection=" << connection
                                  << "depth=" << depth << "elapsed-ms=" << elapsed.elapsed();
            --depth;
        }
    } trace(readDepth, clients_.value(socket).traceId, persistenceElapsed_);
    auto &client = clients_[socket];
    client.input += socket->read(maxFrame + 1 - client.input.size());
    // Limit each event-loop turn; queued continuation preserves UI responsiveness.
    for (int count = 0; count < 16; ++count) {
        const auto newline = client.input.indexOf('\n');
        if (newline < 0) break;
        const auto frame = client.input.left(newline);
        client.input.remove(0, newline + 1);
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(frame, &error);
        if (frame.size() > maxFrame || error.error != QJsonParseError::NoError || !document.isObject()) {
            socket->abort(); return;
        }
        handleRequest(socket, document.object());
        if (!clients_.contains(socket)) return;
        client.deadline->start();
    }
    if (client.input.size() > maxFrame) { socket->abort(); return; }
    if (client.input.isEmpty() && client.subscribed) client.deadline->stop();
    else if (!client.deadline->isActive()) client.deadline->start();
    if (client.input.contains('\n') || socket->bytesAvailable())
        QTimer::singleShot(0, socket, [this, socket] { readClient(socket); });
}

void Language::handleRequest(QLocalSocket *socket, const QJsonObject &request) {
    const auto id = request.value("id").toString();
    const auto method = request.value("method").toString();
    if (clients_.contains(socket) && persistenceElapsed_.isValid() && persistenceElapsed_.elapsed() < 15000)
        qInfo().noquote() << "[xovi-language] IPC request connection=" << clients_.value(socket).traceId
                          << "elapsed-ms=" << persistenceElapsed_.elapsed() << "id=" << id
                          << "method=" << method << "operation=" << request.value("operationId").toString();
    auto reply = [&](bool ok, const QString &error = {}, const QJsonObject &operation = {}) {
        QJsonObject response{{"v", 1}, {"id", id}, {"ok", ok}, {"snapshot", snapshot()}};
        if (!error.isEmpty()) response["error"] = QJsonObject{{"code", error}};
        if (!operation.isEmpty()) response["operation"] = operation;
        send(socket, response);
    };
    if (request.value("v") != QJsonValue(1) || !validId(id)) { reply(false, "invalid-request"); return; }
    if (method == "prepare" || method == "finish" || method == "return_status") {
        const auto operationId = request.value("operationId").toString();
        if (request.size() != 4 || !validId(operationId)) { reply(false, "invalid-request"); return; }
        const bool ok = method == "return_status" || (method == "prepare" ? prepareNavigation(operationId) : finishNavigation(operationId));
        QJsonObject response{{"v", 1}, {"id", id}, {"ok", ok}, {"snapshot", snapshot()}};
        if (!ok) response["error"] = QJsonObject{{"code", "native-unavailable"}};
        if (method != "prepare") {
            const auto state = navigationReturnStates_.value(operationId, QStringLiteral("unknown"));
            response["returnState"] = state;
            qInfo().noquote() << "[xovi-language] return diagnostic response operation=" << operationId
                              << "request=" << id << "method=" << method << "state=" << state
                              << "epoch-ms=" << QDateTime::currentMSecsSinceEpoch();
        }
        send(socket, response);
        return;
    }
    if (method == "binding_diagnostic") {
        if (request.size() != 3) { reply(false, "invalid-request"); return; }
        QJsonObject response{{"v", 1}, {"id", id}, {"ok", true}, {"instanceId", instanceId_},
            {"revision", QString::number(revision_)}, {"diagnostic", bindingDiagnostic()}};
        if (QJsonDocument(response).toJson(QJsonDocument::Compact).size() > 32768) {
            response.remove("diagnostic");
            response["ok"] = false;
            response["error"] = QJsonObject{{"code", "diagnostic-budget-exceeded"}};
        }
        send(socket, response);
        return;
    }
    if (method == "get" || method == "subscribe") {
        const auto op = request.value("operationId").toString();
        if (request.size() != 3 && !(method == "get" && request.size() == 5
            && validId(op) && request.contains("instanceId"))) { reply(false, "invalid-request"); return; }
        if (!op.isEmpty()) {
            qInfo().noquote() << "[xovi-language] operation query received operation=" << op;
            if (request.value("instanceId").toString() != instanceId_) { reply(false, "instance-changed"); return; }
            if (!operations_.contains(op)) { reply(false, "operation-unknown"); return; }
        }
        reply(true, {}, operations_.value(op));
        if (!op.isEmpty()) qInfo().noquote() << "[xovi-language] operation query reply queued operation=" << op;
        if (method == "subscribe" && clients_.contains(socket)) clients_[socket].subscribed = true;
        return;
    }
    if (method != "select") { reply(false, "unknown-method"); return; }
    const auto op = request.value("operationId").toString();
    const auto code = request.value("code").toString();
    if (request.size() != 7 || !validId(op) || code.isEmpty() || code.size() > 64
        || !request.value("expectedRevision").isString()) { reply(false, "invalid-request"); return; }
    if (request.value("instanceId").toString() != instanceId_) { reply(false, "instance-changed"); return; }
    if (operations_.contains(op)) {
        const auto previous = operations_.value(op);
        if (previous.value("requestedCode").toString() != code) { reply(false, "operation-conflict"); return; }
        reply(previous.value("state") != "error", previous.value("error").toString(), previous);
        return;
    }
    if (selectionPending_) { reply(false, "busy"); return; }
    if (request.value("expectedRevision").toString() != QString::number(revision_)) { reply(false, "conflict"); return; }
    if (!ready()) { reply(false, "unavailable"); return; }
    qInfo().noquote() << "[xovi-language] select received operation=" << op << "code=" << code;
    const bool accepted = beginSelection(code, op);
    qInfo().noquote() << "[xovi-language] select replying operation=" << op << "accepted=" << accepted;
    reply(accepted, accepted ? QString() : operation_.value("error").toString(), operation_);
}
