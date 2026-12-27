#include "overlay_desktops.h"
#include <QGuiApplication>
#include <QTimer>
#include <QWindow>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shobjidl.h>
#include <wrl/client.h>
#elif defined(Q_OS_MACOS)
#include "session.h"
#elif defined(Q_OS_LINUX)
#include "plasma_script.h"
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#endif

namespace kol {
namespace {
using Report = std::function<void(QString)>;
#ifdef Q_OS_WIN
// The public shell interface has no permanent pin operation. Move only
// Kol's panel, using the foreground window as a verified desktop reference.
const auto warning = QStringLiteral("Kol could not follow the active desktop. Focus a window on this desktop. If the overlay stays hidden, return to the original desktop with Win + Tab.");
bool onDesktop(QWindow* window) {
    const auto panel = reinterpret_cast<HWND>(window->winId());
    Microsoft::WRL::ComPtr<IVirtualDesktopManager> manager;
    if (FAILED(CoCreateInstance(CLSID_VirtualDesktopManager, nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(manager.GetAddressOf()))))
        return false;
    BOOL here = FALSE;
    if (FAILED(manager->IsWindowOnCurrentVirtualDesktop(panel, &here)))
        return false;
    if (here) return true;
    HWND target = GetForegroundWindow();
    GUID desktop{};
    if (!target || FAILED(manager->GetWindowDesktopId(target, &desktop)) ||
        IsEqualGUID(desktop, GUID_NULL) ||
        FAILED(manager->IsWindowOnCurrentVirtualDesktop(target, &here)) || !here ||
        FAILED(manager->MoveWindowToDesktop(panel, desktop)))
        return false;
    return SUCCEEDED(manager->IsWindowOnCurrentVirtualDesktop(panel, &here)) && here;
}
#elif defined(Q_OS_MACOS)
const auto warning = QStringLiteral("Kol could not show the overlay in this Space. Exit full screen or switch Spaces in Mission Control, then reopen Kol when idle.");
bool onDesktop(QWindow* window) {
    // showFloatingWindow already restores the panel. Report persistent failures only.
    return macPanelOnActiveSpace(window);
}
#elif defined(Q_OS_LINUX)
class PlasmaOverlay final : public PlasmaScript {
    Report report;
    QTimer confirmation;
    void unavailable() {
        report("Kol could not confirm the overlay on all desktops. Restart Kol after signing in to Plasma. If it stays missing, switch to the desktop where you started recording.");
    }
  public:
    PlasmaOverlay(QWindow* panel, Report callback)
        : PlasmaScript("/KolOverlay", "kol-overlay-"), report(std::move(callback)) {
        setParent(panel);
        connect(&watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this] { unavailable(); });
        // Only this resident process owns the panel. The library has its own
        // PID. Never change another application's or the library's desktop.
        load(QString(R"JS(
            function reportOverlay(ok) {
                callDBus("%1", "/KolOverlay", "app.kol.Overlay", "Pinned", ok);
            }
            function pin(w) {
                if (w.pid !== %2) return;
                // XWayland can expose just one EWMH desktop across multiple
                // Plasma desktops. Match the Qt tool window there as well.
                if (!(w.skipTaskbar && w.layer === 9) &&
                    !(w.utility && w.caption === "Kol dictation")) return;
                if (!w.onAllDesktops) w.desktops = [];
                reportOverlay(w.onAllDesktops);
            }
            function check() { workspace.windowList().forEach(pin); }
            workspace.windowAdded.connect(pin);
            workspace.currentDesktopChanged.connect(check);
            check();
        )JS").arg(bus.baseService()).arg(QCoreApplication::applicationPid()).toUtf8());
        confirmation.setSingleShot(true);
        connect(&confirmation, &QTimer::timeout, this, [this] { unavailable(); });
        connect(panel, &QWindow::visibleChanged, this, [this](bool visible) {
            if (visible) confirmation.start(1800);
            else confirmation.stop();
        });
    }
  private:
    bool handleMessage(const QDBusMessage& msg, const QDBusConnection& connection) override {
        if (msg.service() != owner || msg.interface() != "app.kol.Overlay" ||
            msg.member() != "Pinned" || msg.signature() != "b") return false;
        confirmation.stop();
        connection.send(msg.createReply());
        if (msg.arguments().first().toBool()) report({});
        else unavailable();
        return true;
    }
};
void pinX11(QWindow* panel, Report report) {
    auto* x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!x11 || !panel->isVisible()) return;
    auto* display = x11->display();
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = panel->winId();
    event.xclient.message_type = XInternAtom(display, "_NET_WM_DESKTOP", False);
    event.xclient.format = 32;
    event.xclient.data.l[0] = 0xffffffffL;
    event.xclient.data.l[1] = 1;
    XSendEvent(display, DefaultRootWindow(display), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &event);
    XFlush(display);
    QTimer::singleShot(500, panel, [panel, report, display, event] {
        if (!panel->isVisible() || panel->winId() != event.xclient.window) return;
        Atom type;
        int format;
        unsigned long count, rest;
        unsigned char* value = nullptr;
        if (XGetWindowProperty(display, panel->winId(), event.xclient.message_type, 0, 1,
                               False, XA_CARDINAL, &type, &format, &count, &rest, &value) == Success &&
            value && format == 32 && count == 1)
            report(quint32(*reinterpret_cast<unsigned long*>(value)) == 0xffffffffu ? QString{} :
                   QStringLiteral("Your window manager kept the overlay on one desktop. Set the Kol overlay window rule to show on all desktops."));
        if (value) XFree(value);
    });
}
#endif
} // namespace

void followDesktops(QWindow* panel, Report report) {
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() != "windows") return;
#elif defined(Q_OS_MACOS)
    if (QGuiApplication::platformName() != "cocoa") return;
#endif
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    auto* timer = new QTimer(panel);
    timer->setInterval(500);
    QObject::connect(timer, &QTimer::timeout, panel, [panel, report, misses = 0]() mutable {
        if (!panel->isVisible() || !panel->handle()) return;
        if (onDesktop(panel)) {
            misses = 0;
            report({});
        } else if (++misses == 3) {
            report(warning);
        }
    });
    QObject::connect(panel, &QWindow::visibleChanged, timer, [timer](bool visible) {
        if (visible) timer->start();
        else timer->stop();
    });
#elif defined(Q_OS_LINUX)
    const auto platform = QGuiApplication::platformName();
    if ((platform.startsWith("wayland") || platform == "xcb") &&
        qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("KDE"))
        new PlasmaOverlay(panel, std::move(report));
    else if (platform == "xcb")
        QObject::connect(panel, &QWindow::visibleChanged, panel, [panel, report](bool visible) {
            if (visible) QTimer::singleShot(0, panel, [panel, report] { pinX11(panel, report); });
        });
#else
    Q_UNUSED(panel)
    Q_UNUSED(report)
#endif
}
} // namespace kol
