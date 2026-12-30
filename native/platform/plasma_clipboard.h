#pragma once
#include <QDBusConnection>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QProcess>
#include <QTimer>
#include <functional>

namespace kol {
// One operation, ending before any keyboard input is dispatched.
class PlasmaClipboard final : public QObject {
  public:
    enum Result { Ready, Changed, WriteFailed, ReadFailed };
    using Callback = std::function<void(Result)>;
    PlasmaClipboard(QObject* parent, QString text, bool verify, Callback callback,
                    QString copy = "/usr/bin/wl-copy", QString paste = "/usr/bin/wl-paste")
        : QObject(parent), text(std::move(text)), verify(verify), callback(std::move(callback)),
          copy(std::move(copy)), paste(std::move(paste)) {}

    std::function<void()> onWritten;
    void start() {
        auto set = request("setClipboardContents");
        set << text;
        auto* put = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(set, 1000), this);
        connect(put, &QDBusPendingCallWatcher::finished, this, [this, put] {
            if (!callback) return;
            if (!put->isError()) return written(false);
            // A timeout may mean the write already happened. Never replay an
            // ambiguous write over a newer clipboard item.
            switch (put->error().type()) {
            case QDBusError::UnknownObject:
            case QDBusError::UnknownMethod:
            case QDBusError::UnknownInterface:
            case QDBusError::ServiceUnknown:
                return helper(true);
            default:
                return finish(WriteFailed);
            }
        });
    }
    void cancel() {
        callback = {};
        if (process && process->state() != QProcess::NotRunning) process->kill();
        deleteLater();
    }

  private:
    static QDBusMessage request(const QString& method) {
        return QDBusMessage::createMethodCall("org.kde.klipper", "/klipper",
                                              "org.kde.klipper.klipper", method);
    }
    void written(bool direct) {
        if (onWritten) onWritten();
        if (!callback) return;
        if (!verify && !direct) return finish(Ready);
        QTimer::singleShot(70, this, [this, direct] {
            if (!callback) return;
            if (direct) return helper(false);
            auto* get = new QDBusPendingCallWatcher(
                QDBusConnection::sessionBus().asyncCall(request("getClipboardContents"), 1000), this);
            connect(get, &QDBusPendingCallWatcher::finished, this, [this, get] {
                if (!callback) return;
                const QDBusPendingReply<QString> reply = *get;
                // If Klipper vanished after writing, only read via Wayland.
                if (reply.isError()) return helper(false);
                finish(reply.value() == text ? Ready : Changed);
            });
        });
    }
    void helper(bool write) {
        auto* p = process = new QProcess(this);
        const auto failure = write ? WriteFailed : ReadFailed;
        p->setStandardErrorFile(QProcess::nullDevice());
        connect(p, &QProcess::errorOccurred, this, [this, failure](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) finish(failure);
        });
        connect(p, &QProcess::finished, this, [this, p, write, failure](int code, QProcess::ExitStatus status) {
            if (!callback) return;
            if (code || status != QProcess::NormalExit) return finish(failure);
            if (write) return written(true);
            finish(p->readAllStandardOutput() == text.toUtf8() ? Ready : Changed);
        });
        if (!write) {
            connect(p, &QProcess::readyReadStandardOutput, this, [this, p, size = text.toUtf8().size()] {
                if (p->bytesAvailable() > size) {
                    p->kill();
                    finish(Changed);
                }
            });
        }
        QTimer::singleShot(1200, p, [p] {
            if (p->state() != QProcess::NotRunning) p->kill();
        });
        if (write) {
            p->start(copy, {"--type", "text/plain;charset=utf-8"});
            p->write(text.toUtf8());
        } else {
            p->start(paste, {"--no-newline", "--type", "text"});
        }
        p->closeWriteChannel();
    }
    void finish(Result result) {
        auto notify = std::move(callback);
        callback = {};
        deleteLater();
        if (notify) notify(result);
    }
    QString text;
    bool verify;
    Callback callback;
    QString copy, paste;
    QProcess* process = nullptr;
};
} // namespace kol
