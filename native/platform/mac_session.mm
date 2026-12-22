#include "audio/capture.h"
#include "desktop/overlay_design.h"
#include "session.h"
#import <AppKit/AppKit.h>
#include <QGuiApplication>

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
        panel.collectionBehavior = mode | NSWindowCollectionBehaviorCanJoinAllSpaces |
                                   NSWindowCollectionBehaviorFullScreenAuxiliary;
    }
    window->show();
    // Raising via QWindow::raise() would also activate the process.
    if (!NSApp.active)
        [panel orderFrontRegardless];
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
