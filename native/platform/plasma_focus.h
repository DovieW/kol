#pragma once
#include "plasma_script.h"

namespace kol {
// Some Plasma sessions do not advertise plasma-window-management to the tray.
// Keep only the active window ID and application class, never window titles.
class PlasmaFocus final : public PlasmaScript {
  public:
    QByteArray id;
    QString app;
    quint64 generation = 0;
    PlasmaFocus() : PlasmaScript("/KolFocus", "kol-focus-") {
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
        load(code);
    }
  private:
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
