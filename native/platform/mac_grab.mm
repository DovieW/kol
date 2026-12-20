#include "screen_grab.h"
#include <QPointer>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

namespace kol {
namespace {
constexpr size_t maxPixels = 48'000'000;

QImage copyFrame(CGImageRef frame) {
    if (!frame)
        return {};
    const size_t width = CGImageGetWidth(frame), height = CGImageGetHeight(frame);
    if (!width || !height || width > maxPixels / height)
        return {};
    QImage image(int(width), int(height), QImage::Format_RGB32);
    if (image.isNull())
        return {};
    image.fill(Qt::black);
    auto space = CGColorSpaceCreateDeviceRGB();
    if (!space)
        return {};
    auto dc = CGBitmapContextCreate(image.bits(), width, height, 8, image.bytesPerLine(), space,
                                    kCGBitmapByteOrder32Host | kCGImageAlphaNoneSkipFirst);
    CGColorSpaceRelease(space);
    if (!dc)
        return {};
    CGContextDrawImage(dc, CGRectMake(0, 0, width, height), frame);
    CGContextRelease(dc);
    return image;
}

API_AVAILABLE(macos(14.0))
void captureWindow(SCWindow* target, QPointer<QObject> guard, GrabResult done) {
    auto filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:target];
    auto config = [[SCStreamConfiguration alloc] init];
    config.showsCursor = NO;
    const auto width = target.frame.size.width * filter.pointPixelScale;
    const auto height = target.frame.size.height * filter.pointPixelScale;
    if (!(width >= 1 && height >= 1 && width * height <= maxPixels))
        return done({}, "App window has unsupported dimensions");
    config.width = width;
    config.height = height;
    [SCScreenshotManager
        captureImageWithFilter:filter
                 configuration:config
             completionHandler:^(CGImageRef frame, NSError*) {
               const auto image = copyFrame(frame);
               dispatch_async(dispatch_get_main_queue(), ^{
                 if (guard)
                     done(image, image.isNull() ? "Window capture unavailable" : QString{});
               });
             }];
}
} // namespace

void grabMacWindow(QObject* owner, quint32 id, quint32 process, GrabResult done) {
    if (@available(macOS 14.0, *)) {
        QPointer<QObject> guard(owner);
        [SCShareableContent
            getShareableContentExcludingDesktopWindows:YES
                                   onScreenWindowsOnly:YES
                                     completionHandler:^(SCShareableContent* content, NSError*) {
                                       dispatch_async(dispatch_get_main_queue(), ^{
                                         if (!guard)
                                             return;
                                         for (SCWindow* window in content.windows) {
                                             if (window.windowID == id && window.owningApplication &&
                                                 quint32(window.owningApplication.processID) == process)
                                                 return captureWindow(window, guard, done);
                                         }
                                         done({}, "App window unavailable");
                                       });
                                     }];
    } else {
        done({}, "App window capture requires macOS 14 or newer");
    }
}
} // namespace kol
