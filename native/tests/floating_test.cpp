#include "core/settings.h"
#include "desktop/overlay.h"
#include "platform/session.h"
#include <QApplication>
#include <QQuickWindow>
#include <QEventLoop>
#include <QTimer>
#ifdef Q_OS_MACOS
#import <AppKit/AppKit.h>
#else
#include <windows.h>
#endif

namespace {
bool verify(QWindow& window) {
    QCoreApplication::processEvents();
    if (!window.isVisible() || window.isActive())
        return false;
#ifdef Q_OS_MACOS
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window.winId());
    NSWindow* panel = view.window;
    const auto mode = panel.collectionBehavior;
    return [panel isKindOfClass:NSPanel.class] && !panel.hidesOnDeactivate && !panel.keyWindow &&
           (panel.styleMask & NSWindowStyleMaskNonactivatingPanel) &&
           (mode & NSWindowCollectionBehaviorCanJoinAllSpaces) &&
           (mode & NSWindowCollectionBehaviorFullScreenAuxiliary);
#else
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    return hwnd && GetForegroundWindow() != hwnd && (style & WS_EX_NOACTIVATE) &&
           (style & WS_EX_TOOLWINDOW);
#endif
}
} // namespace

int main(int argc, char** argv) {
    qputenv("QT_QUICK_BACKEND", "software");
    QApplication app(argc, argv);
    kol::Overlay overlay;
    overlay.configure(kol::defaults());
    overlay.state(kol::Dictation::State::Starting);
    if (overlay.isVisible() || overlay.isActive())
        qFatal("Starting dictation exposed the overlay before the grace period");
    QEventLoop waitForSpinner;
    QObject::connect(&overlay, &QWindow::visibleChanged, &waitForSpinner, &QEventLoop::quit);
    QTimer::singleShot(2000, &waitForSpinner, &QEventLoop::quit);
    waitForSpinner.exec();
    if (!verify(overlay))
        qFatal("Delayed startup indicator took focus or failed to appear");
    overlay.state(kol::Dictation::State::Recording);
    overlay.suppress(true);
    overlay.suppress(false);
    if (!verify(overlay))
        qFatal("Remapping the recording overlay changed its native flags");
    overlay.hide();
    QQuickWindow meeting;
    meeting.setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                     Qt::WindowDoesNotAcceptFocus);
    meeting.resize(200, 54);
    kol::showFloatingWindow(&meeting);
    if (!verify(meeting))
        qFatal("Meeting controls could take focus or disappear while minimized");
#ifdef Q_OS_MACOS
    meeting.hide();
    kol::prepareMacLibrary();
    if (NSApp.activationPolicy != NSApplicationActivationPolicyRegular)
        qFatal("Library missing from the Dock");
    QQuickWindow library;
    library.resize(640, 480);
    kol::presentMacLibrary(&library);
    auto settle = [] {
        QEventLoop events;
        QTimer::singleShot(800, &events, &QEventLoop::quit);
        events.exec();
    };
    settle();
    library.showMinimized();
    settle();
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(library.winId());
    if (!view.window.miniaturized)
        qFatal("Library did not minimize");
    kol::presentMacLibrary(&library);
    settle();
    if (!view.window.visible || view.window.miniaturized || NSApp.hidden)
        qFatal("Library did not stay visible after restore");
#endif
}
