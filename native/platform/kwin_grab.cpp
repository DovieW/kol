#include "screen_grab.h"
#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QGuiApplication>
#include <QSocketNotifier>
#include <QTimer>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

namespace kol {
namespace {
constexpr qsizetype maxBytes = 192 * 1024 * 1024;
class KWinGrab final : public QObject {
    int reader_ = -1;
    QByteArray bytes_;
    QVariantMap info_;
    bool closed_ = false;
    GrabResult done_;
    void finish(const QString& error = {}) {
        if (!done_)
            return;
        auto result = std::exchange(done_, {});
        deleteLater();
        auto image = error.isEmpty() ? decodeKWinFrame(info_, bytes_) : QImage{};
        bytes_.clear();
        result(image, image.isNull() && error.isEmpty() ? QString("Incomplete screenshot") : error);
    }
    void readAvailable(QSocketNotifier* socket) {
        char buffer[65536];
        while (done_) {
            auto n = read(reader_, buffer, sizeof(buffer));
            if (n == -1 && errno == EINTR)
                continue;
            if (n == -1 && errno == EAGAIN)
                return;
            if (n <= 0) {
                socket->setEnabled(false);
                closed_ = true;
                if (n < 0)
                    return finish("Screenshot read failed");
                if (!info_.isEmpty())
                    finish();
                return;
            }
            if (n > maxBytes - bytes_.size())
                return finish("Display is too large");
            bytes_.append(buffer, n);
        }
    }

  public:
    explicit KWinGrab(QObject* parent) : QObject(parent) {}
    ~KWinGrab() override {
        if (reader_ >= 0)
            close(reader_);
    }
    void start(const QString& method, const QString& target, GrabResult done) {
        done_ = std::move(done);
        int pipefd[2];
        if (pipe2(pipefd, O_CLOEXEC) < 0)
            return finish("Cannot open screenshot stream");
        reader_ = pipefd[0];
        QDBusUnixFileDescriptor writer;
        writer.giveFileDescriptor(pipefd[1]);
        if (fcntl(reader_, F_SETFL, O_NONBLOCK) == -1)
            return finish("Cannot read screenshot stream");
        auto socket = new QSocketNotifier(reader_, QSocketNotifier::Read, this);
        connect(socket, &QSocketNotifier::activated, this, [this, socket] { readAvailable(socket); });
        auto msg = QDBusMessage::createMethodCall("org.kde.KWin", "/org/kde/KWin/ScreenShot2",
                                                  "org.kde.KWin.ScreenShot2", method);
        msg << target << QVariantMap{{"native-resolution", true}, {"include-shadow", false}}
            << QVariant::fromValue(writer);
        auto watcher =
            new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5500), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
            QDBusPendingReply<QVariantMap> reply = *watcher;
            watcher->deleteLater();
            if (reply.isError())
                return finish(reply.error().name().contains("Authorized", Qt::CaseInsensitive)
                                  ? "Plasma denied screenshot access"
                                  : "Plasma could not capture this target");
            info_ = reply.value();
            if (closed_ || info_.isEmpty())
                finish();
        });
        QTimer::singleShot(6000, this, [this] { finish("Screenshot timed out"); });
    }
};
} // namespace
QImage decodeKWinFrame(const QVariantMap& info, const QByteArray& data) {
    const int w = info.value("width").toInt(), h = info.value("height").toInt();
    const auto stride = info.value("stride").toInt();
    const auto format = info.value("format").toInt();
    if (info.value("type") != "raw" || w <= 0 || h <= 0 || w > 32768 || h > 32768 || stride <= 0 ||
        qint64(h) * stride != data.size() || data.size() > maxBytes || format <= QImage::Format_Invalid ||
        format >= QImage::NImageFormats)
        return {};
    // Detach from the pipe buffer. encodeScreen flattens transparency before export.
    const QImage raw(reinterpret_cast<const uchar*>(data.constData()), w, h, stride,
                     static_cast<QImage::Format>(format));
    if (raw.isNull() || raw.depth() < 16 || qint64(w) * h * 4 > maxBytes)
        return {};
    return raw.copy();
}
void activeKWinDisplay(QObject* owner, DisplayResult done) {
    const auto msg = QDBusMessage::createMethodCall("org.kde.KWin", "/KWin", "org.kde.KWin",
                                                     "activeOutputName");
    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 1500), owner);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, owner, [watcher, done] {
        const QDBusPendingReply<QString> reply = *watcher;
        watcher->deleteLater();
        if (!reply.isError() && !reply.value().isEmpty()) {
            for (auto* screen : QGuiApplication::screens())
                if (screen->name() == reply.value())
                    return done(screen);
        }
        // An unknown output must never result in capturing an unrelated display.
        done(nullptr);
    });
}
void grabKWin(QObject* owner, QScreen* display, const QByteArray& window, GrabResult done) {
    auto* op = new KWinGrab(owner);
    op->start(window.isEmpty() ? "CaptureScreen" : "CaptureWindow",
              window.isEmpty() ? display->name() : QString::fromUtf8(window), std::move(done));
}
} // namespace kol
