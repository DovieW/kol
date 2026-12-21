#include "audio/capture.h"
#include "session.h"
#import <AppKit/AppKit.h>

namespace kol {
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
