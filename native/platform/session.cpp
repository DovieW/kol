#include "session.h"
#include "audio/capture.h"

#ifdef Q_OS_WIN
#include <QPointer>
#include <QWindow>
#include <windows.h>
#include <wtsapi32.h>
#else
#include <QDBusConnection>
#endif

namespace kol {
#ifdef Q_OS_WIN
class SessionWindow final : public QWindow {
  public:
    explicit SessionWindow(Capture* audio) : audio_(audio) {
        create();
        WTSRegisterSessionNotification(reinterpret_cast<HWND>(winId()), NOTIFY_FOR_THIS_SESSION);
        connect(audio, &QObject::destroyed, this, &QObject::deleteLater);
    }
    ~SessionWindow() override {
        if (handle())
            WTSUnRegisterSessionNotification(reinterpret_cast<HWND>(winId()));
    }

  protected:
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override {
        auto* event = static_cast<MSG*>(message);
        if (audio_ && ((event->message == WM_WTSSESSION_CHANGE &&
                        (event->wParam == WTS_SESSION_LOCK || event->wParam == WTS_REMOTE_DISCONNECT ||
                         event->wParam == WTS_CONSOLE_DISCONNECT)) ||
                       (event->message == WM_POWERBROADCAST && event->wParam == PBT_APMSUSPEND)))
            audio_->sessionAway();
        return QWindow::nativeEvent(type, message, result);
    }

  private:
    QPointer<Capture> audio_;
};

void watchSession(Capture* audio) {
    new SessionWindow(audio);
}
#else
class SessionWatch final : public QObject {
    Q_OBJECT
  public:
    explicit SessionWatch(Capture* audio) : QObject(audio), audio_(audio) {
        auto session = QDBusConnection::sessionBus();
        for (const auto* service : {"org.freedesktop.ScreenSaver", "org.gnome.ScreenSaver"})
            session.connect({}, {}, service, "ActiveChanged", this, SLOT(change(bool)));
        QDBusConnection::systemBus().connect("org.freedesktop.login1", "/org/freedesktop/login1",
                                             "org.freedesktop.login1.Manager", "PrepareForSleep", this,
                                             SLOT(change(bool)));
    }
  private slots:
    void change(bool active) {
        if (active)
            audio_->sessionAway();
    }

  private:
    Capture* audio_;
};

void watchSession(Capture* audio) {
    new SessionWatch(audio);
}
#endif
} // namespace kol

#ifndef Q_OS_WIN
#include "session.moc"
#endif
