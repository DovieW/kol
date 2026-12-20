#include "screen_grab.h"
#include <QCursor>
#include <QGuiApplication>
#include <QPixmap>
#ifdef Q_OS_WIN
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <windows.h>
#endif
#ifdef Q_OS_MACOS
#include <ApplicationServices/ApplicationServices.h>
#endif

namespace kol {
bool requestScreenAccess() {
#ifdef Q_OS_MACOS
    return CGPreflightScreenCaptureAccess() || CGRequestScreenCaptureAccess();
#else
    return true;
#endif
}
void activeDisplay(QObject* owner, DisplayResult done) {
    if (QGuiApplication::screens().size() <= 1)
        return done(QGuiApplication::primaryScreen());
#ifdef Q_OS_LINUX
    // Wayland does not expose global pointer coordinates to a background client.
    if (QGuiApplication::platformName().startsWith("wayland"))
        return activeKWinDisplay(owner, std::move(done));
#else
    Q_UNUSED(owner)
#endif
    done(QGuiApplication::screenAt(QCursor::pos()));
}
#ifdef Q_OS_LINUX
#ifdef KOL_XCOMPOSITE
QImage grabXWindow(quintptr);
#endif
#elif defined(Q_OS_MACOS)
void grabMacWindow(QObject*, quint32, quint32, GrabResult);
#elif defined(Q_OS_WIN)
static QImage grabWinWindow(HWND target, quint32 process) {
    const auto sameOwner = [=] {
        DWORD pid = 0;
        return GetWindowThreadProcessId(target, &pid) && pid == process;
    };
    RECT r{};
    if (!sameOwner() || !IsWindowVisible(target) || IsIconic(target) || IsHungAppWindow(target) ||
        !GetClientRect(target, &r) || r.right <= 0 || r.bottom <= 0 ||
        qint64(r.right) * r.bottom > 48000000)
        return {};
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = r.right;
    info.bmiHeader.biHeight = -r.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    auto dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return {};
    void* bits = nullptr;
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    QImage image;
    if (bitmap && bits) {
        auto old = SelectObject(dc, bitmap);
        if (old && PrintWindow(target, dc, PW_CLIENTONLY | 2) && sameOwner())
            image = QImage(static_cast<uchar*>(bits), r.right, r.bottom, QImage::Format_RGB32).copy();
        if (old)
            SelectObject(dc, old);
    }
    if (bitmap)
        DeleteObject(bitmap);
    DeleteDC(dc);
    return image;
}
#endif
void grabScreen(QObject* owner, QScreen* display, const QByteArray& window, GrabResult done) {
    if (!display)
        return done({}, "Display disconnected");
#ifdef Q_OS_LINUX
    if (QGuiApplication::platformName().startsWith("wayland"))
        return grabKWin(owner, display, window, std::move(done));
#elif defined(Q_OS_MACOS)
    if (!CGPreflightScreenCaptureAccess())
        return done({}, "Allow screen recording in System Settings");
#endif
    if (window.isEmpty()) {
        const auto image = display->grabWindow().toImage();
        return done(image, image.isNull() ? "Display capture unavailable" : QString{});
    }
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // An asynchronous permission check or retry can outlive a native handle.
    const auto process = window.mid(window.indexOf(':') + 1).toUInt();
    const auto id = window.left(window.indexOf(':')).toULongLong();
    if (!process || !window.contains(':'))
        return done({}, "App window unavailable");
#else
    const auto id = window.toULongLong();
#endif
    if (!id)
        return done({}, "App window unavailable");
#ifdef Q_OS_WIN
    auto async = new QFutureWatcher<QImage>(owner);
    QObject::connect(async, &QFutureWatcher<QImage>::finished, owner, [async, done] {
        auto image = async->result();
        async->deleteLater();
        done(image, image.isNull() ? "Window capture unavailable" : QString{});
    });
    async->setFuture(QtConcurrent::run(grabWinWindow, reinterpret_cast<HWND>(quintptr(id)), process));
#elif defined(Q_OS_MACOS)
    grabMacWindow(owner, quint32(id), process, std::move(done));
#elif defined(KOL_XCOMPOSITE)
    auto image = grabXWindow(id);
    done(image, image.isNull() ? "Window capture requires an X11 compositor" : QString{});
#else
    done({}, "App window capture unavailable");
#endif
}
} // namespace kol
