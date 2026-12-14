#include "portal.h"
#include "core/settings.h"
#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QTimer>
#include <utility>

namespace kol {
namespace {
constexpr auto requestInterface = "org.freedesktop.portal.Request";
constexpr auto sessionInterface = "org.freedesktop.portal.Session";
QString token() {
    return "kol" + newId();
}
void dismiss(const QString& path, const QString& interface) {
    if (!path.isEmpty())
        QDBusConnection::sessionBus().send(
            QDBusMessage::createMethodCall(desktopService, path, interface, "Close"));
}
} // namespace
Portal::Portal(const QString& interface) : interface_("org.freedesktop.portal." + interface) {
    auto bus = QDBusConnection::sessionBus();
    bus.connect(desktopService, {}, requestInterface, "Response", this,
                SLOT(response(uint, QVariantMap, QDBusMessage)));
    bus.connect(desktopService, {}, sessionInterface, "Closed", this, SLOT(expired(QDBusMessage)));
    auto* watcher =
        new QDBusServiceWatcher(desktopService, bus, QDBusServiceWatcher::WatchForUnregistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        const auto active = !path_.path().isEmpty() || !requestPath_.isEmpty();
        handler_ = {};
        path_ = {};
        requestPath_.clear();
        if (active)
            emit closed();
    });
}
Portal::~Portal() {
    close();
}
void Portal::close() {
    handler_ = {};
    dismiss(std::exchange(requestPath_, {}), requestInterface);
    dismiss(std::exchange(path_, {}).path(), sessionInterface);
}
bool Portal::accepts(const QDBusObjectPath& path) const {
    return !path_.path().isEmpty() && path_ == path;
}
void Portal::open(Handler handler) {
    close();
    request("CreateSession", {}, {{"session_handle_token", token()}},
            [this, handler = std::move(handler)](bool ok, QVariantMap result) {
                const auto handle = result.value("session_handle");
                QString value = handle.metaType() == QMetaType::fromType<QDBusObjectPath>()
                                    ? handle.value<QDBusObjectPath>().path()
                                    : handle.toString();
                if (ok && value.startsWith(QString(desktopPath) + "/session/"))
                    path_ = QDBusObjectPath(value);
                handler(!path_.path().isEmpty(), result);
            });
}
void Portal::request(const QString& method, QVariantList args, QVariantMap options, Handler handler) {
    if (handler_) {
        handler(false, {});
        return;
    }
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        handler(false, {});
        return;
    }
    const auto handle = token();
    options["handle_token"] = handle;
    const auto sender = bus.baseService().mid(1).replace('.', '_');
    const auto path = QString(desktopPath) + "/request/" + sender + "/" + handle;
    handler_ = std::move(handler);
    requestPath_ = path;
    auto msg = QDBusMessage::createMethodCall(desktopService, desktopPath, interface_, method);
    if (!path_.path().isEmpty())
        args.prepend(QVariant::fromValue(path_));
    args.append(options);
    msg.setArguments(args);
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, path] {
        watcher->deleteLater();
        const QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (requestPath_ != path)
            return;
        if (reply.isError() || reply.value().path() != path)
            finish(false, {});
    });
    QTimer::singleShot(120000, this, [this, path] {
        if (path == requestPath_) {
            dismiss(path, requestInterface);
            finish(false, {});
        }
    });
}
void Portal::finish(bool ok, const QVariantMap& data) {
    requestPath_.clear();
    auto handler = std::exchange(handler_, {});
    if (handler)
        handler(ok, data);
}
void Portal::response(uint code, const QVariantMap& data, const QDBusMessage& message) {
    if (message.path() == requestPath_)
        finish(code == 0, data);
}
void Portal::expired(const QDBusMessage& message) {
    if (message.path() != path_.path())
        return;
    path_ = {};
    close();
    emit closed();
}
} // namespace kol
