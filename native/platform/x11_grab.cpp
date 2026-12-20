#include <QImage>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xcomposite.h>

namespace kol {
namespace {
// Xlib reports an unmapped window via the display error handler, even if
// the call also returns null. Scope the trap to our private connection.
Display* capturing = nullptr;
XErrorHandler previous = nullptr;
bool failed = false;
int captureError(Display* display, XErrorEvent* error) {
    if (display != capturing)
        return previous ? previous(display, error) : 0;
    failed = true;
    return 0;
}
} // namespace
QImage grabXWindow(quintptr id) {
    QImage result;
    auto* display = XOpenDisplay(nullptr);
    if (!display)
        return result;
    capturing = display;
    failed = false;
    previous = XSetErrorHandler(captureError);
    int major = 0, minor = 0;
    XWindowAttributes a{};
    if (XCompositeQueryExtension(display, &major, &minor) && XGetWindowAttributes(display, id, &a) &&
        a.map_state == IsViewable && qint64(a.width) * a.height <= 48000000 &&
        (a.depth == 24 || a.depth == 32)) {
        const auto pixmap = XCompositeNameWindowPixmap(display, id);
        XSync(display, False);
        if (pixmap && !failed) {
            auto* image = XGetImage(display, pixmap, a.border_width, a.border_width, a.width, a.height,
                                    AllPlanes, ZPixmap);
            if (image) {
                if (!failed && image->bits_per_pixel == 32 && a.visual->red_mask == 0xff0000 &&
                    a.visual->blue_mask == 0xff)
                    result =
                        QImage(reinterpret_cast<uchar*>(image->data), a.width, a.height,
                               image->bytes_per_line,
                               a.depth == 32 ? QImage::Format_ARGB32_Premultiplied : QImage::Format_RGB32)
                            .copy();
                XDestroyImage(image);
            }
            XFreePixmap(display, pixmap);
        }
    }
    XCloseDisplay(display);
    XSetErrorHandler(previous);
    capturing = nullptr;
    return result;
}
} // namespace kol
