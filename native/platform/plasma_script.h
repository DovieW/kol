#pragma once
#include <QCoreApplication>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QDBusVirtualObject>
#include <QTemporaryFile>
#include <QTimer>

namespace kol {
class PlasmaScript : public QDBusVirtualObject {
  protected:
    QDBusConnection bus = QDBusConnection::sessionBus();
    QTemporaryFile script;
    const QString owner = bus.interface()->serviceOwner("org.kde.KWin").value();
    const QString path, name;
    bool registered = false;
    QDBusServiceWatcher watcher{"org.kde.KWin", bus, QDBusServiceWatcher::WatchForOwnerChange};
    QStringList loaded;
    QDBusMessage command(const QString& method) const {
        return QDBusMessage::createMethodCall(owner, "/Scripting", "org.kde.kwin.Scripting", method);
    }
    PlasmaScript(const QString& path, const QString& prefix)
        : path(path), name(prefix + QString::number(QCoreApplication::applicationPid())) {}
    void load(const QByteArray& code) {
        if (owner.isEmpty() || !script.open() || !bus.registerVirtualObject(path, this))
            return;
        registered = true;
        if (script.write(code) != code.size() || !script.flush()) return;
        // Start after the event loop can receive KWin's initial callback.
        QTimer::singleShot(0, this, [this] { start(); });
    }
    ~PlasmaScript() override {
        if (registered) bus.unregisterObject(path);
        for (const auto& key : loaded) {
            auto unload = command("unloadScript");
            unload << key;
            bus.send(unload);
        }
    }
  private:
    void start() {
        // KWin can return an occupied script number after another script
        // was removed. Never run the pre-existing object's code. Keep our
        // colliding registrations until teardown so the next ID advances.
        const auto inspect = QDBusMessage::createMethodCall(owner, "/Scripting",
            "org.freedesktop.DBus.Introspectable", "Introspect");
        const QDBusReply<QString> before = bus.call(inspect, QDBus::Block, 500);
        if (!before.isValid()) return;
        for (int attempt = 0; attempt < 4; ++attempt) {
            const auto key = attempt ? name + "-" + QString::number(attempt) : name;
            auto load = command("loadScript");
            load << script.fileName() << key;
            QDBusReply<int> reply = bus.call(load, QDBus::Block, 500);
            if (!reply.isValid() || reply.value() < 0) return;
            loaded.append(key);
            const auto node = "Script" + QString::number(reply.value());
            if (before.value().contains("name=\"" + node + "\"")) continue;
            bus.asyncCall(QDBusMessage::createMethodCall(owner,
                "/Scripting/" + node, "org.kde.kwin.Script", "run"));
            return;
        }
    }
    QString introspect(const QString&) const override { return {}; }
};
} // namespace kol
