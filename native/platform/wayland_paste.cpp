#include "wayland_paste.h"
#include "core/settings.h"
#include "providers/wallet.h"
#include <QDBusConnection>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QFutureWatcher>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QFileInfo>
#include <QSaveFile>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <unistd.h>

namespace kol {
namespace {
constexpr auto clipboard = "org.freedesktop.portal.Clipboard";
constexpr auto keyboard = "org.freedesktop.portal.RemoteDesktop";
constexpr auto limit = 8 * 1024 * 1024;
constexpr auto plain = "text/plain;charset=utf-8";
template <typename T, typename F> void async(QObject* owner, const QDBusMessage& msg, F callback) {
    auto* watcher =
        new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 1800), owner);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, owner, [watcher, callback] {
        watcher->deleteLater();
        callback(QDBusPendingReply<T>(*watcher));
    });
}
template <typename F, typename G>
void worker(QObject* owner, F run, G done, QThreadPool* pool = QThreadPool::globalInstance()) {
    using T = decltype(run());
    auto* task = new QFutureWatcher<T>(owner);
    QObject::connect(task, &QFutureWatcher<T>::finished, owner, [task, done] {
        task->deleteLater();
        done(task->result());
    });
    task->setFuture(QtConcurrent::run(pool, run));
}
// Serialize only token operations, not clipboard transfers. In particular a
// slow wallet write must never finish after revocation and restore permission.
QThreadPool* grantQueue() {
    static QThreadPool pool;
    pool.setMaxThreadCount(1);
    return &pool;
}
QString approvalPath() {
    return dataRoot() + "/wayland-paste.enabled";
}
bool clearApproval() {
    return !QFileInfo::exists(approvalPath()) || QFile::remove(approvalPath());
}
bool marker() {
    QSaveFile file(approvalPath());
    return !QFileInfo(approvalPath()).isSymLink() && file.open(QIODevice::WriteOnly) &&
           file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) && file.commit();
}
// Portal pipes are untrusted and can be left open. Never wait on the Qt thread.
QPair<bool, QByteArray> exchangeFd(QDBusUnixFileDescriptor handle, bool writeMode, QByteArray data) {
    if (!handle.isValid())
        return {};
    const int fd = handle.fileDescriptor();
    if (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK) < 0)
        return {};
    QElapsedTimer time;
    time.start();
    int sent = 0;
    while (time.elapsed() < 1000) {
        if (writeMode && sent == data.size())
            return {true, {}};
        pollfd poller{fd, short(writeMode ? POLLOUT : POLLIN), 0};
        if (poll(&poller, 1, 200) <= 0)
            continue;
        char buffer[32768];
        const auto n = writeMode ? ::write(fd, data.constData() + sent, data.size() - sent)
                                 : ::read(fd, buffer, sizeof(buffer));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            return {};
        }
        if (writeMode)
            sent += int(n);
        else if (!n)
            return {true, data};
        else if (data.size() + n > limit)
            return {};
        else
            data.append(buffer, n);
    }
    return {};
}
} // namespace
WaylandPaste::WaylandPaste() {
    std::signal(SIGPIPE, SIG_IGN);
    auto bus = QDBusConnection::sessionBus();
    bus.connect(desktopService, desktopPath, clipboard, "SelectionOwnerChanged", this,
                SLOT(owner(QDBusObjectPath, QVariantMap)));
    bus.connect(desktopService, desktopPath, clipboard, "SelectionTransfer", this,
                SLOT(transfer(QDBusObjectPath, QString, uint)));
    connect(&session_, &Portal::closed, this, &WaylandPaste::denied);
    deadline_.setSingleShot(true);
    connect(&deadline_, &QTimer::timeout, this, [this] {
        restore();
        emit offered(false);
    });
}
WaylandPaste::~WaylandPaste() {
    restore();
}
void WaylandPaste::restorePermission() {
    // No wallet lookup (or approval dialog) unless this profile previously
    // opted in and the portal supplied a reusable grant.
    if (ready_ || busy_ || !QFileInfo(approvalPath()).isFile() || QFileInfo(approvalPath()).isSymLink())
        return;
    busy_ = true;
    const auto generation = ++sessionEpoch_;
    worker(
        this, [] { return loadPasteGrant(); },
        [this, generation](const QByteArray& token) {
            if (sessionEpoch_ != generation)
                return;
            busy_ = false;
            if (!token.isEmpty() && clearApproval())
                start(QString::fromLatin1(token));
            else
                emit changed();
        },
        grantQueue());
}
void WaylandPaste::grant() {
    if (!busy_ && !ready_)
        start({});
}
void WaylandPaste::start(const QString& token) {
    busy_ = true;
    error_.clear();
    emit changed();
    const auto generation = ++sessionEpoch_;
    session_.open([this, token, generation](bool ok, QVariantMap) {
        if (!ok) {
            denied();
            return;
        }
        QVariantMap opts{{"types", uint(1)}, {"persist_mode", uint(2)}};
        if (!token.isEmpty())
            opts["restore_token"] = token;
        session_.request("SelectDevices", {}, opts, [this, generation](bool selected, QVariantMap) {
            if (!selected) {
                denied();
                return;
            }
            auto msg = message("RequestClipboard");
            msg << QVariantMap{};
            async<void>(this, msg, [this, generation](auto reply) {
                if (generation != sessionEpoch_)
                    return;
                if (reply.isError()) {
                    denied();
                    return;
                }
                session_.request("Start", {QString("")}, {}, [this](bool started, QVariantMap result) {
                    if (!started || !result.value("clipboard_enabled").toBool() ||
                        !(result.value("devices").toUInt() & 1)) {
                        denied();
                        return;
                    }
                    busy_ = false;
                    ready_ = true;
                    const auto restore = result.value("restore_token").toString().toLatin1();
                    if (!restore.isEmpty())
                        worker(
                            this, [restore] { return savePasteGrant(restore); },
                            [this, generation = sessionEpoch_](bool ok) {
                                if (generation != sessionEpoch_ || !ready_)
                                    return;
                                if (!ok || !marker()) {
                                    error_ = "Paste is available this session only. Unlock the system "
                                             "wallet to remember approval.";
                                    emit changed();
                                }
                            },
                            grantQueue());
                    emit changed();
                });
            });
        });
    });
}
void WaylandPaste::denied() {
    ++sessionEpoch_;
    const bool interrupted = !payload_.isEmpty();
    restore();
    ready_ = busy_ = false;
    session_.close();
    formats_.clear();
    current_.clear();
    ours_ = false;
    error_ = "Wayland paste permission unavailable. Allow keyboard and clipboard access to enable paste.";
    emit changed();
    if (interrupted)
        emit offered(false);
}
void WaylandPaste::suspend() {
    denied();
    error_.clear();
    emit changed();
}
void WaylandPaste::revoke() {
    suspend();
    if (!clearApproval())
        error_ = "Could not remove saved approval. Check local permissions.";
    busy_ = true;
    emit changed();
    worker(
        this, [] { return savePasteGrant({}); },
        [this, generation = sessionEpoch_](bool ok) {
            if (generation != sessionEpoch_)
                return;
            busy_ = false;
            if (!ok)
                error_ = "Remove the saved approval from your system wallet.";
            emit changed();
        },
        grantQueue());
}
QJsonObject WaylandPaste::status() const {
    return {{"backend", "Wayland"}, {"ready", ready_}, {"pending", busy_}, {"error", error_}};
}
QDBusMessage WaylandPaste::message(const QString& method) const {
    auto msg = QDBusMessage::createMethodCall(desktopService, desktopPath, clipboard, method);
    msg << session_.path();
    return msg;
}
void WaylandPaste::owner(QDBusObjectPath path, QVariantMap options) {
    if (!session_.accepts(path))
        return;
    formats_ = options.value("mime_types").toStringList();
    ours_ = options.value("session_is_owner").toBool();
    if (ours_)
        return;
    const auto interrupted = !payload_.isEmpty();
    ++epoch_;
    deadline_.stop();
    current_.clear();
    backup_.clear();
    payload_.clear();
    pending_.clear();
    waiting_ = requested_ = false;
    if (interrupted)
        emit offered(false);
}
void WaylandPaste::offer(const QString& text) {
    if (!ready_ || !payload_.isEmpty() || formats_.size() > 16 || text.isEmpty()) {
        emit offered(false);
        return;
    }
    ++epoch_;
    payload_ = text.toUtf8();
    deadline_.start(2500);
    backup_.clear();
    pending_.clear();
    if (ours_)
        backup_ = current_;
    else {
        for (const auto& format : formats_) {
            // Never ask for password-manager data, file transfers or custom
            // clipboard formats. Leave the user's selection alone instead.
            const auto base = format.section(';', 0, 0).toLower();
            if (base != "text/plain" && base != "text/html" && format != "UTF8_STRING" &&
                format != "STRING" && format != "image/png") {
                restore();
                emit offered(false);
                return;
            }
            if (!pending_.contains(format))
                pending_.append(format);
        }
    }
    readNext();
}
void WaylandPaste::readNext() {
    const auto epoch = epoch_;
    if (!pending_.isEmpty()) {
        auto msg = message("SelectionRead");
        const auto format = pending_.takeFirst();
        msg << format;
        async<QDBusUnixFileDescriptor>(this, msg, [this, epoch, format](auto reply) {
            if (epoch != epoch_)
                return;
            if (reply.isError()) {
                restore();
                emit offered(false);
                return;
            }
            worker(
                this, [fd = reply.value()] { return exchangeFd(fd, false, {}); },
                [this, format, epoch](auto result) {
                    if (epoch != epoch_)
                        return;
                    auto total = result.second.size();
                    for (const auto& value : std::as_const(backup_))
                        total += value.size();
                    if (!result.first || total > limit) {
                        restore();
                        emit offered(false);
                        return;
                    }
                    backup_.insert(format, result.second);
                    readNext();
                });
        });
        return;
    }
    current_ = {{plain, payload_}, {"text/plain", payload_}};
    auto msg = message("SetSelection");
    msg << QVariantMap{{"mime_types", QStringList(current_.keys())}};
    waiting_ = true;
    async<void>(this, msg, [this, epoch](auto reply) {
        if (epoch != epoch_)
            return;
        deadline_.stop();
        waiting_ = false;
        if (reply.isError()) {
            restore();
            emit offered(false);
            return;
        }
        ours_ = true;
        requested_ = true;
        emit offered(true);
    });
}
void WaylandPaste::keep() {
    // Keep serving the current selection until another owner replaces it.
    // Finishing the request must not advertise the backup a second time.
    if (requested_ && ours_) {
        requested_ = false;
        backup_.clear();
        payload_.clear();
    }
}
bool WaylandPaste::restore() {
    bool sent = false;
    ++epoch_;
    deadline_.stop();
    if (needsRestore()) {
        current_ = backup_;
        auto msg = message("SetSelection");
        msg << QVariantMap{{"mime_types", QStringList(current_.keys())}};
        sent = QDBusConnection::sessionBus().send(msg);
    }
    pending_.clear();
    payload_.clear();
    backup_.clear();
    waiting_ = requested_ = false;
    return sent;
}
void WaylandPaste::transfer(QDBusObjectPath path, QString mime, uint serial) {
    if (!session_.accepts(path))
        return;
    const auto generation = sessionEpoch_;
    auto done = [this, generation, serial](bool ok) {
        if (generation != sessionEpoch_)
            return;
        auto msg = message("SelectionWriteDone");
        msg << serial << ok;
        QDBusConnection::sessionBus().send(msg);
    };
    if (!current_.contains(mime)) {
        done(false);
        return;
    }
    auto msg = message("SelectionWrite");
    msg << serial;
    async<QDBusUnixFileDescriptor>(this, msg, [this, done, data = current_[mime]](auto reply) {
        if (reply.isError()) {
            done(false);
            return;
        }
        worker(this, [fd = reply.value(), data] { return exchangeFd(fd, true, data).first; }, done);
    });
}
bool WaylandPaste::send(int code, bool pressed) {
    if (!ready_)
        return false;
    auto msg =
        QDBusMessage::createMethodCall(desktopService, desktopPath, keyboard, "NotifyKeyboardKeycode");
    msg << session_.path() << QVariantMap{} << code << uint(pressed);
    return QDBusConnection::sessionBus().send(msg);
}
bool WaylandPaste::shortcut(bool terminal) {
    if (!ours_ || !requested_ || !send(KEY_LEFTCTRL, true))
        return false;
    bool ok = !terminal || send(KEY_LEFTSHIFT, true);
    if (ok)
        ok = send(KEY_V, true);
    ok = send(KEY_V, false) && ok;
    if (terminal)
        ok = send(KEY_LEFTSHIFT, false) && ok;
    return send(KEY_LEFTCTRL, false) && ok;
}
bool WaylandPaste::enter() {
    return send(KEY_ENTER, true) && send(KEY_ENTER, false);
}
} // namespace kol
