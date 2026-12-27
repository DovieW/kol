#include "audio/capture.h"
#include "desktop/overlay_design.h"
#include "session.h"
#import <AppKit/AppKit.h>
#include <QGuiApplication>
#include <QTimer>

namespace kol {
// The resident and library executables share an LSUIElement bundle.
// Only the library should be a normal Dock and Command-Tab application.
void prepareMacLibrary() {
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
}
void presentMacLibrary(QWindow* window) {
    if (!window)
        return;
    if (NSApp.hidden)
        [NSApp unhide:nil];
    if (!window->isVisible())
        window->show();
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window->winId());
    NSWindow* library = view.window;
    if (library.miniaturized)
        [library deminiaturize:nil];
    [library makeKeyAndOrderFront:nil];
    window->requestActivate();
}
bool macPanelOnActiveSpace(QWindow* window) {
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window->winId());
    NSWindow* panel = view.window;
    return panel && panel.visible && panel.onActiveSpace;
}

void showFloatingWindow(QWindow* window) {
    if (QGuiApplication::platformName() != "cocoa") {
        window->show();
        return;
    }
    // Qt.Tool creates a panel that normally disappears when another app
    // takes focus. Both recording controls must stay on the active Space.
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window->winId());
    NSWindow* panel = view.window;
    if ([panel isKindOfClass:NSPanel.class]) {
        panel.hidesOnDeactivate = NO;
        panel.styleMask |= NSWindowStyleMaskNonactivatingPanel;
        auto mode = panel.collectionBehavior;
        mode &= ~(NSWindowCollectionBehaviorMoveToActiveSpace |
                  NSWindowCollectionBehaviorFullScreenPrimary | NSWindowCollectionBehaviorFullScreenNone);
        // Joining desktop Spaces alone does not opt a floating panel into
        // another application's full-screen Space or Stage Manager set.
        if (@available(macOS 13.0, *)) {
            mode &= ~(NSWindowCollectionBehaviorPrimary | NSWindowCollectionBehaviorAuxiliary);
            mode |= NSWindowCollectionBehaviorCanJoinAllApplications;
        }
        panel.collectionBehavior = mode | NSWindowCollectionBehaviorCanJoinAllSpaces |
                                   NSWindowCollectionBehaviorFullScreenAuxiliary;
    }
    window->show();
    // Raising via QWindow::raise() would also activate the process.
    if (!NSApp.active || !panel.visible || !panel.onActiveSpace)
        [panel orderFrontRegardless];

    // AppKit can order a panel out while the QWindow still considers it
    // visible. Recover only live panels, without activating the application.
    if (!window->findChild<QTimer*>("kolPanelVisibility", Qt::FindDirectChildrenOnly)) {
        auto* timer = new QTimer(window);
        timer->setObjectName("kolPanelVisibility");
        timer->setInterval(500);
        QObject::connect(window, &QWindow::visibleChanged, timer, [timer](bool visible) {
            if (visible)
                timer->start();
            else
                timer->stop();
        });
        QObject::connect(timer, &QTimer::timeout, window, [window] {
            if (!window->isVisible() || !window->handle() || NSApp.hidden)
                return;
            NSView* current = (__bridge NSView*)reinterpret_cast<void*>(window->winId());
            NSWindow* native = current.window;
            if (native && !native.miniaturized && (!native.visible || !native.onActiveSpace))
                showFloatingWindow(window);
        });
        timer->start();
    }
}

bool systemReducedMotion() {
    return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion;
}
void watchSession(Capture* audio) {
    auto observe = [audio](NSNotificationCenter* center, NSString* name) {
        id token = [center addObserverForName:name
                                       object:nil
                                        queue:NSOperationQueue.mainQueue
                                   usingBlock:^(NSNotification*) {
                                     audio->sessionAway();
                                   }];
        QObject::connect(audio, &QObject::destroyed, [center, token] { [center removeObserver:token]; });
    };
    auto* workspace = NSWorkspace.sharedWorkspace.notificationCenter;
    observe(workspace, NSWorkspaceWillSleepNotification);
    // Display sleep alone is common during a meeting and need not end a take.
    observe(workspace, NSWorkspaceSessionDidResignActiveNotification);
    observe(NSDistributedNotificationCenter.defaultCenter, @"com.apple.screenIsLocked");
}
} // namespace kol
