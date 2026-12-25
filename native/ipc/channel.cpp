#include "channel.h"
#include "core/settings.h"
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTimer>

namespace kol {
QString socketPath(const QString& root) {
    const auto hash = QString::fromLatin1(
        QCryptographicHash::hash(root.toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
#ifdef Q_OS_WIN
    return "kol-" + hash;
#else
    if (root.toUtf8().size() < 84)
        return root + "/session.sock";
    const auto base = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (base.isEmpty() || !privateDirectory(base + "/kol"))
        return {};
    return base + "/kol/" + hash;
#endif
}
QJsonObject ok(QJsonValue data) {
    return {{"ok", true}, {"data", data}};
}
QJsonObject problem(const QString& error) {
    return {{"ok", false}, {"error", error}};
}
QByteArray frame(const QJsonObject& value) {
    return QJsonDocument(value).toJson(QJsonDocument::Compact) + '\n';
}
QJsonObject call(const QString& root, const QJsonObject& command, bool& connected, int timeout) {
    QElapsedTimer clock;
    clock.start();
    QLocalSocket socket;
    socket.setReadBufferSize(responseLimit + 1);
    socket.connectToServer(socketPath(root));
    connected = socket.waitForConnected(qMin(500, timeout));
    if (!connected)
        return problem("Kol desktop is not running.");
    const auto body = frame(command);
    if (body.size() > requestLimit || socket.write(body) != body.size())
        return problem("Could not send the command.");
    socket.flush();
    while (!socket.canReadLine() && socket.bytesAvailable() <= responseLimit &&
           clock.elapsed() < timeout) {
        if (!socket.waitForReadyRead(qMax<qint64>(1, timeout - clock.elapsed())))
            break;
    }
    if (socket.canReadLine()) {
        const auto reply = QJsonDocument::fromJson(socket.readLine()).object();
        if (reply["ok"].isBool())
            return reply;
    }
    return problem("No confirmed reply from Kol. Check status before retrying.");
}
Server::Server() {
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server_, &QLocalServer::newConnection, this, [this] {
        while (auto* socket = server_.nextPendingConnection()) {
            // Keep accepted sockets until QObject disconnects our signal handlers.
            // The listener's destructor runs after window_ has been destroyed.
            socket->setParent(this);
            socket->setReadBufferSize(requestLimit + 1);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] { read(socket); });
            connect(socket, &QLocalSocket::disconnected, this, [this, socket] {
                if (socket == window_) {
                    window_ = nullptr;
                    emit windowClosed();
                }
                socket->deleteLater();
            });
            QTimer::singleShot(5000, socket, [this, socket] {
                if (socket != window_ && !socket->property("awaitingReply").toBool())
                    socket->disconnectFromServer();
            });
            if (socket->bytesAvailable())
                read(socket);
        }
    });
}
bool Server::listen(const QString& root) {
    const auto path = socketPath(root);
    if (path.isEmpty())
        return false;
#ifndef Q_OS_WIN
    const QFileInfo file(path);
    if (file.isSymLink() || file.isFile() || file.isDir())
        return false;
    if (file.exists() && !QLocalServer::removeServer(path))
        return false;
#endif
    return server_.listen(path);
}
QString Server::windowTicket() {
    ticket_ = newId() + newId();
    return ticket_;
}
void Server::notify(const QString& event, const QJsonValue& data) {
    if (!window_)
        return;
    const auto bytes = frame({{"event", event}, {"data", data}});
    if (bytes.size() > responseLimit || window_->bytesToWrite() > responseLimit) {
        window_->abort();
        return;
    }
    window_->write(bytes);
}
void Server::reply(QPointer<QLocalSocket> socket, int id, const QJsonObject& result) {
    if (!socket || socket->state() != QLocalSocket::ConnectedState)
        return;
    auto out = result;
    out["id"] = id;
    auto bytes = frame(out);
    if (bytes.size() > responseLimit) {
        auto smaller = problem("Result too large to display. Export it instead.");
        smaller["id"] = id;
        bytes = frame(smaller);
    }
    socket->write(bytes);
    if (socket != window_)
        socket->disconnectFromServer();
}
void Server::read(QLocalSocket* socket) {
    while (socket->canReadLine()) {
        const auto line = socket->readLine();
        const auto req = QJsonDocument::fromJson(line).object();
        const auto id = req["id"].toInt();
        const auto action = req["action"].toString();
        if (line.size() > requestLimit || action.isEmpty()) {
            socket->abort();
            return;
        }
        if (action == "window.attach") {
            if (window_ || ticket_.isEmpty() || req["ticket"] != ticket_) {
                socket->abort();
                return;
            }
            ticket_.clear();
            window_ = socket;
            reply(socket, id, ok());
            continue;
        }
        if (socket != window_) {
            // The five-second timer limits clients that never send a complete
            // request. Wallet prompts and large local reads can take longer.
            if (socket->property("awaitingReply").toBool()) {
                socket->abort();
                return;
            }
            socket->setProperty("awaitingReply", true);
            QTimer::singleShot(185000, socket, &QLocalSocket::disconnectFromServer);
        }
        emit request(socket, id, action, req["params"].toObject(), socket == window_);
        if (socket != window_)
            return;
    }
    if (socket->bytesAvailable() > requestLimit)
        socket->abort();
}
} // namespace kol
