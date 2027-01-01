#include "core/settings.h"
#include "desktop/overlay.h"
#include "platform/session.h"
#include <QApplication>
#include <QCursor>
#include <QQuickWindow>
#include <QEventLoop>
#include <QTimer>
#include <QElapsedTimer>
#ifdef Q_OS_MACOS
#import <AppKit/AppKit.h>
#else
#include "platform/windows_dpi.h"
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
    if (@available(macOS 13.0, *)) {
        if (!(mode & NSWindowCollectionBehaviorCanJoinAllApplications) ||
            (mode & (NSWindowCollectionBehaviorPrimary | NSWindowCollectionBehaviorAuxiliary)))
            return false;
    }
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
#ifdef Q_OS_WIN
    const kol::PerMonitorScope dpi;
#endif
    QApplication app(argc, argv);
#ifdef Q_OS_WIN
    // Reproduce a hotkey callback entered under a compatibility context.
    // Inspect the actual HWND and the last painted image, not just Qt's screen.
    {
        kol::Overlay live;
        live.configure(kol::defaults());
        const auto previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED);
        if (!previous)
            qFatal("Could not simulate a compatibility callback");
        live.state(kol::Dictation::State::Recording);
        if (!AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED))
            qFatal("Overlay changed its caller's DPI context");
        SetThreadDpiAwarenessContext(previous);
        QElapsedTimer wait;
        wait.start();
        while (live.lastFrame().isNull() && wait.elapsed() < 2000)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
        const auto metrics = live.displayMetrics();
        qInfo() << "Live dictation overlay" << metrics;
        if (!verify(live) || !metrics["perMonitorV2"].toBool() || live.lastFrame().isNull() ||
            metrics["framePixels"] != metrics["windowPixels"] ||
            !qFuzzyCompare(metrics["windowDpr"].toDouble(), metrics["frameDpr"].toDouble()) ||
            qRound(96 * metrics["windowDpr"].toDouble()) != metrics["dpi"].toInt())
            qFatal("Recording overlay did not render at native display resolution");
        live.hide();
    }
#endif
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
#ifdef Q_OS_WIN
    const auto hiddenPill = reinterpret_cast<HWND>(overlay.winId());
    if (!SetWindowPos(hiddenPill, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE))
        qFatal("Could not demote the hidden recording overlay");
    const auto foreground = GetForegroundWindow();
#endif
    overlay.suppress(false);
#ifdef Q_OS_WIN
    // Check synchronously, before verify() processes any timer events.
    if (!(GetWindowLongPtrW(reinterpret_cast<HWND>(overlay.winId()), GWL_EXSTYLE) & WS_EX_TOPMOST) ||
        GetForegroundWindow() != foreground)
        qFatal("Overlay did not immediately return to the top without taking focus");
#endif
    if (!verify(overlay))
        qFatal("Remapping the recording overlay changed its native flags");
#ifdef Q_OS_WIN
    const auto pill = reinterpret_cast<HWND>(overlay.winId());
    if (!SetWindowPos(pill, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE))
        qFatal("Could not simulate the overlay losing topmost status");
    QEventLoop recovery;
    QTimer::singleShot(1200, &recovery, &QEventLoop::quit);
    recovery.exec();
    if (!(GetWindowLongPtrW(pill, GWL_EXSTYLE) & WS_EX_TOPMOST) || !verify(overlay))
        qFatal("Overlay did not recover topmost status without activation");
#endif
#ifdef Q_OS_MACOS
    NSView* pillView = (__bridge NSView*)reinterpret_cast<void*>(overlay.winId());
    [pillView.window orderOut:nil];
    QEventLoop recovery;
    QTimer::singleShot(1200, &recovery, &QEventLoop::quit);
    recovery.exec();
    if (!pillView.window.visible || !verify(overlay))
        qFatal("Recording panel did not recover after being ordered out");
    // Only move the cursor in the disposable hosted desktop. Test the
    // nonactivating panel at its real position without native mouse events.
    if (qEnvironmentVariable("RUNNER_ENVIRONMENT") == "github-hosted") {
        struct IgnoreMotion final : QObject {
            bool eventFilter(QObject*, QEvent* event) override {
                return event->type() == QEvent::Enter || event->type() == QEvent::Leave ||
                       event->type() == QEvent::MouseMove;
            }
        } filter;
        overlay.installEventFilter(&filter);
        const auto original = QCursor::pos();
        auto expectHover = [&](QPoint point, bool hovering) {
            QCursor::setPos(overlay.mapToGlobal(point));
            QEventLoop loop;
            QTimer::singleShot(300, &loop, &QEventLoop::quit);
            loop.exec();
            if ((overlay.cursor().shape() == Qt::PointingHandCursor) != hovering) {
                qWarning() << "Hover probe" << point << overlay.mapFromGlobal(QCursor::pos())
                           << overlay.geometry() << overlay.cursor().shape() << overlay.isVisible();
                qFatal("Inactive panel failed to update hover without mouse events");
            }
        };
        expectHover({-30, -30}, false);
        expectHover({121, 30}, true);
        expectHover({-30, -30}, false);
        QCursor::setPos(original);
        overlay.removeEventFilter(&filter);
    }
#endif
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
