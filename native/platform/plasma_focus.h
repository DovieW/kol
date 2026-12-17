#pragma once
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QDBusVirtualObject>
#include <QTemporaryFile>

namespace kol {
// Some Plasma sessions do not advertise plasma-window-management to the tray.
// Keep only the active window ID and application class, never window titles.
class PlasmaFocus final : public QDBusVirtualObject {
    QDBusConnection bus = QDBusConnection::sessionBus();
    QTemporaryFile script;
    const QString owner = bus.interface()->serviceOwner("org.kde.KWin").value();
    const QString name = "kol-focus-" + QString::number(QCoreApplication::applicationPid());
    QDBusServiceWatcher watcher{"org.kde.KWin", bus, QDBusServiceWatcher::WatchForOwnerChange};
    bool loaded = false;
    QDBusMessage command(const QString& method) const {
        return QDBusMessage::createMethodCall(owner, "/Scripting", "org.kde.kwin.Scripting", method);
    }
  public:
    QByteArray id;
    QString app;
    quint64 generation = 0;
    PlasmaFocus() {
        if (owner.isEmpty() || !script.open() || !bus.registerVirtualObject("/KolFocus", this))
            return;
        connect(&watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] {
            id.clear();
            app.clear();
            ++generation;
        });
        const auto code = QString(R"JS(
            function updateKol() {
                const w = workspace.activeWindow;
                callDBus("%1", "/KolFocus", "app.kol.Focus", "Changed",
                    w && w.normalWindow ? String(w.internalId) : "",
                    w && w.normalWindow ? String(w.resourceClass) : "");
            }
            workspace.windowActivated.connect(updateKol);
            updateKol();
        )JS").arg(bus.baseService()).toUtf8();
        if (script.write(code) != code.size() || !script.flush()) return;
        auto load = command("loadScript");
        load << script.fileName() << name;
        QDBusReply<int> reply = bus.call(load, QDBus::Block, 500);
        if (!reply.isValid() || reply.value() < 0) return;
        loaded = true;
        bus.asyncCall(QDBusMessage::createMethodCall(owner,
            "/Scripting/Script" + QString::number(reply.value()), "org.kde.kwin.Script", "run"));
    }
    ~PlasmaFocus() override {
        bus.unregisterObject("/KolFocus");
        if (loaded) {
            auto unload = command("unloadScript");
            unload << name;
            bus.send(unload);
        }
    }
    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& msg, const QDBusConnection& connection) override {
        if (msg.service() != owner || msg.interface() != "app.kol.Focus" ||
            msg.member() != "Changed" || msg.signature() != "ss") return false;
        id = msg.arguments()[0].toByteArray();
        app = msg.arguments()[1].toString();
        ++generation;
        connection.send(msg.createReply());
        return true;
    }
};
} // namespace kol
