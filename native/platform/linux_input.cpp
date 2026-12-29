#include "insertion.h"
#include "focus.h"
#include <QCoreApplication>
#include "plasma_focus.h"
#include "wayland_paste.h"
#include <QClipboard>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QProcess>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QPointer>
#include <QWindow>
#ifdef KOL_KWAYLAND
#include <KWayland/Client/connection_thread.h>
#include <KWayland/Client/registry.h>
#include <KWayland/Client/plasmawindowmanagement.h>
#endif
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>

namespace kol {
namespace {
const QString blocked = "Paste unavailable. Check the destination and paste permissions.";
const QString protectedClipboard =
    "The clipboard changed or can’t be restored safely. Paste was skipped.";
class LinuxInput final : public DesktopInput {
  public:
    LinuxInput() {
        if (QGuiApplication::platformName() == "xcb") {
            display_ = XOpenDisplay(nullptr);
        } else if (QGuiApplication::platformName().startsWith("wayland")) {
            wayland_ = std::make_unique<WaylandPaste>();
            connect(wayland_.get(), &WaylandPaste::changed, this, &LinuxInput::changed);
            connect(wayland_.get(), &WaylandPaste::offered, this, [this](bool ok) {
                if (!pending_)
                    return;
                if (!ok) {
                    done(false, protectedClipboard);
                    return;
                }
                emit milestone("clipboard");
                if (!sameTarget()) {
                    done(false, blocked);
                    return;
                }
                const bool dispatched = wayland_->shortcut(terminal_);
                if (keepTranscriptOnClipboard)
                    wayland_->keep();
                if (!dispatched) {
                    done(false, blocked);
                    return;
                }
                verifyLater();
            });
#ifdef KOL_KWAYLAND
            using namespace KWayland::Client;
            if (auto* connection = ConnectionThread::fromApplication(this)) {
                auto* registry = new Registry(this);
                connect(registry, &Registry::plasmaWindowManagementAnnounced, this,
                        [this, registry](quint32 name, quint32 version) {
                            windows_ = registry->createPlasmaWindowManagement(name, version, this);
                            connect(windows_, &PlasmaWindowManagement::activeWindowChanged, this,
                                    [this] { ++focusEpoch_; });
                        });
                registry->create(connection);
                registry->setup();
            }
#endif
        }
    }
    ~LinuxInput() override {
        cancel();
        if (display_)
            XCloseDisplay(display_);
    }
    void simpleMode(bool enabled) override {
        if (!enabled) plasma_.reset();
        else if (wayland_ && !plasma_ && qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("KDE"))
            plasma_ = std::make_unique<PlasmaFocus>();
    }
    void enable(bool active, bool restore) override {
        if (enabled_ == active && (!active || restore_ == restore))
            return;
        restore_ = restore;
        enabled_ = active;
        if (active) {
            focus_ = std::make_unique<Focus>();
            focus_->listen();
            if (wayland_ && restore)
                wayland_->restorePermission();
        } else {
            cancel();
            focus_.reset();
            if (wayland_)
                wayland_->suspend();
        }
    }
    void grant() override {
        if (!wayland_)
            return;
        // Explicit approval during setup must not race a wallet lookup for
        // an old restore token. Start focus tracking at the same time.
        restore_ = true;
        if (!enabled_) {
            enabled_ = true;
            focus_ = std::make_unique<Focus>();
            focus_->listen();
        }
        wayland_->grant();
    }
    void revoke() override {
        if (wayland_)
            wayland_->revoke();
    }
    QJsonObject status() const override {
        if (wayland_) {
            auto state = wayland_->status();
            state["plasma"] = qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("KDE");
            state["windowKnown"] = !window().isEmpty();
            state["terminal"] = terminalWindow();
            state["lastResult"] = delivery_;
            return state;
        }
        return {{"backend", "X11"}, {"ready", display_ != nullptr}};
    }
    QByteArray windowId() const override { return window(); }
    std::function<bool()> focusCheck() const override {
        const auto id = window();
        const auto epoch = focusEpoch_;
        const auto generation = plasma_ ? plasma_->generation : 0;
        const auto serial = focus_ ? focus_->serial() : 0;
        return [this, id, epoch, generation, serial] {
            return window() == id && focusEpoch_ == epoch &&
                   (!plasma_ || plasma_->generation == generation) && focus_ &&
                   (terminalWindow() || focus_->serial() == serial);
        };
    }
    void mark() override {
        protectFocus_ = true;
        if (focus_)
            focus_->mark();
        target_ = window();
        marked_ = focusEpoch_;
        plasmaMark_ = plasma_ ? plasma_->generation : 0;
    }
    bool sameTarget() const override {
        if (plasma_) {
            if (plasmaMark_ != plasma_->generation || target_.isEmpty() || target_ != window())
                return false;
            if (terminalWindow())
                return enabled_ && !QGuiApplication::focusWindow();
            // Web editors can blur and refocus the same accessible object on paste.
            if (delivery_ == "shortcut sent" && focus_ && focus_->sameEditor())
                return enabled_ && !QGuiApplication::focusWindow();
        }
        if (!enabled_ || !focus_ || !focus_->unchanged() || focusEpoch_ != marked_ ||
            QGuiApplication::focusWindow())
            return false;
        if (!target_.isEmpty())
            return target_ == window();
        return focus_->valid();
    }
    bool simplePaste(const QString& text, bool copyOnly, bool protectFocus) override {
        if (!wayland_ || !qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("KDE"))
            return false;
        delivery_ = "unavailable";
        protectFocus_ = protectFocus;
        if (!enabled_ || !focus_ || focus_->password()) {
            emit pasted(false, blocked);
            return true;
        }
        // Klipper owns the clipboard even while the tray has no keyboard focus.
        // Keep the text out of process arguments. Only explicit Stop and send can request Enter.
        const auto epoch = ++epoch_;
        pending_ = true;
        const bool attempt = !copyOnly && (!protectFocus || (sameTarget() && !target_.isEmpty()));
        delivery_ = copyOnly ? "copy requested" : attempt ? "writing clipboard" :
                    target_ != window() ? "window changed" :
                    plasma_ && plasma_->generation != plasmaMark_ ? "activation changed" : "focus changed";
        auto request = [](const QString& method) {
            return QDBusMessage::createMethodCall("org.kde.klipper", "/klipper",
                                                  "org.kde.klipper.klipper", method);
        };
        auto set = request("setClipboardContents");
        set << text;
        auto* put = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(set, 1000), this);
        connect(put, &QDBusPendingCallWatcher::finished, this,
                [this, epoch, text, attempt, protectFocus, request](QDBusPendingCallWatcher* w) {
            w->deleteLater();
            if (epoch != epoch_ || !pending_) return;
            if (w->isError()) return done(false, "Could not copy the dictation. Check Klipper.");
            emit milestone("clipboard");
            if (!attempt)
                return done(false, delivery_ == "copy requested" ? QString{}
                                                                 : "Dictation copied to the clipboard.");
            QTimer::singleShot(70, this, [this, epoch, text, protectFocus, request] {
                if (epoch != epoch_ || !pending_) return;
                auto* get = new QDBusPendingCallWatcher(
                    QDBusConnection::sessionBus().asyncCall(request("getClipboardContents"), 1000), this);
                connect(get, &QDBusPendingCallWatcher::finished, this,
                        [this, epoch, text, protectFocus](QDBusPendingCallWatcher* w) {
                    w->deleteLater();
                    if (epoch != epoch_ || !pending_) return;
                    const QDBusPendingReply<QString> reply = *w;
                    delivery_ = reply.isError() ? "clipboard read failed" : "clipboard changed";
                    if (reply.isError() || reply.value() != text)
                        return done(false, "Clipboard changed. Paste skipped.");
                    delivery_ = "target unavailable";
                    if (focus_->password() || (protectFocus && !sameTarget()) || !QFileInfo::exists("/usr/bin/ydotool"))
                        return done(false, "Dictation copied. Paste manually.");
                    QStringList keys{"key", "29:1"};
                    const bool terminal = terminalWindow() || (application().isEmpty() && focus_->terminal());
                    if (terminal) keys << "42:1";
                    keys << "47:1" << "47:0";
                    if (terminal) keys << "42:0";
                    keys << "29:0";
                    auto* proc = new QProcess(this);
                    delivery_ = "starting keyboard helper";
                    auto finish = [this, epoch, proc](bool ok) {
                        proc->deleteLater();
                        if (epoch == epoch_ && pending_) {
                            delivery_ = ok ? "shortcut sent" : "keyboard helper failed";
                            if (!ok)
                                return done(false, "Dictation copied. Paste manually.");
                            emit milestone("dispatch");
                            // Give the terminal time to process bracketed paste.
                            QTimer::singleShot(220, this, [this, epoch] { finishShortcut(epoch, true); });
                        }
                    };
                    connect(proc, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
                        finish(!code && status == QProcess::NormalExit);
                    });
                    connect(proc, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
                        if (error == QProcess::FailedToStart) finish(false);
                    });
                    proc->start("/usr/bin/ydotool", keys);
                });
            });
        });
        return true;
    }
    void paste(const QString& text, bool verify) override {
        if (!sameTarget() || focus_->password()) {
            emit pasted(false, blocked);
            return;
        }
        pending_ = true;
        text_ = text;
        verify_ = verify;
        terminal_ = focus_->terminal() || terminalWindow();
        if (verify || (wayland_ && !wayland_->ready()))
            focus_->prepare();
        if (!sameTarget()) {
            done(false, blocked);
            return;
        }
        if (wayland_) {
            if (wayland_->ready())
                wayland_->offer(text);
            else {
                // Without a portal grant, direct insertion can still work.
                // An unfocused Wayland client has best-effort clipboard access.
                if (keepTranscriptOnClipboard) {
                    QGuiApplication::clipboard()->setText(text);
                    emit milestone("clipboard");
                }
                if (focus_->direct(text))
                    verifyLater();
                else
                    done(false, blocked);
            }
        } else if (display_) {
            if (!saveClipboard()) {
                done(false, protectedClipboard);
                return;
            }
            emit milestone("clipboard");
            pasteWhenReleased(epoch_, 0);
        } else
            done(false, blocked);
    }
    void cancel() override {
        pending_ = false;
        ++epoch_;
        text_.clear();
        if (wayland_) {
            if (wayland_->needsRestore())
                emit milestone("restore");
            if (wayland_->restore())
                emit milestone("restoreSent");
        }
        if (old_) {
            auto* clip = QGuiApplication::clipboard();
            if (offer_ && clip->ownsClipboard() && clip->mimeData() == offer_) {
                emit milestone("restore");
                if (old_->formats().isEmpty())
                    clip->clear();
                else
                    clip->setMimeData(old_.release());
                emit milestone("restored");
            }
            old_.reset();
            offer_.clear();
        }
    }
    bool enter() override {
        if ((!plasma_ || protectFocus_) && !sameTarget())
            return false;
        if (plasma_) {
            if (!focus_ || focus_->password() ||
                (delivery_ != "shortcut sent" && delivery_ != "enter failed"))
                return false;
            QProcess key;
            key.start("/usr/bin/ydotool", {"key", "28:1", "28:0"});
            const bool ok = key.waitForFinished(500) && key.exitStatus() == QProcess::NormalExit &&
                            key.exitCode() == 0;
            delivery_ = ok ? "enter sent" : "enter failed";
            return ok;
        }
        if (wayland_)
            return wayland_->enter();
        if (!display_ || keyboardBusy())
            return false;
        const bool sent = fake(XK_Return, true) && fake(XK_Return, false);
        XFlush(display_);
        return sent;
    }

  private:
    void finishShortcut(quint64 epoch, bool allowSettle) {
        if (epoch != epoch_ || !pending_)
            return;
        if (!protectFocus_)
            return done(delivery_ == "shortcut sent", {});
        if (!plasma_ || target_ != window() || plasmaMark_ != plasma_->generation)
            delivery_ = "window changed after paste";
        else if (!sameTarget()) {
            if (allowSettle) {
                QTimer::singleShot(180, this, [this, epoch] { finishShortcut(epoch, false); });
                return;
            }
            delivery_ = "editor changed after paste";
        }
        done(delivery_ == "shortcut sent", {});
    }
    void verifyLater() {
        emit milestone("dispatch");
        const auto epoch = epoch_;
        QTimer::singleShot(260, this, [this, epoch] {
            if (epoch != epoch_ || !pending_)
                return;
            const auto verified = !verify_ || (sameTarget() && focus_->confirmed(text_));
            if (verify_ && verified)
                emit milestone("verified");
            done(verified, {});
        });
    }
    void done(bool ok, const QString& message) {
        cancel();
        emit pasted(ok, message);
    }
    QByteArray window() const {
        if (plasma_) return plasma_->id;
        if (display_) {
            Window w;
            int mode;
            if (XGetInputFocus(display_, &w, &mode) && w != None && w != PointerRoot)
                return QByteArray::number(qulonglong(w));
        }
#ifdef KOL_KWAYLAND
        if (windows_ && windows_->activeWindow())
            return windows_->activeWindow()->uuid();
#endif
        return {};
    }
    QString application() const override {
        if (plasma_) return plasma_->app;
        QString id;
#ifdef KOL_KWAYLAND
        if (windows_ && windows_->activeWindow())
            id = windows_->activeWindow()->appId();
#endif
        if (display_ && !window().isEmpty()) {
            Window current = window().toULongLong();
            for (int depth = 0; current && depth < 24; ++depth) {
                XClassHint hint{};
                if (XGetClassHint(display_, current, &hint)) {
                    if (hint.res_class)
                        id = QString::fromLocal8Bit(hint.res_class);
                    XFree(hint.res_name);
                    XFree(hint.res_class);
                    if (!id.isEmpty())
                        break;
                }
                Window root, parent, *children = nullptr;
                unsigned count;
                if (!XQueryTree(display_, current, &root, &parent, &children, &count))
                    break;
                XFree(children);
                if (parent == root)
                    break;
                current = parent;
            }
        }
        return id;
    }
    bool terminalWindow() const {
        const auto id = application().toLower().section('.', -1);
        return QStringList{"konsole", "kitty",   "alacritty", "gnome-terminal", "gnome-terminal-server",
                           "wezterm", "ghostty", "tilix",     "ptyxis",         "xfce4-terminal"}
            .contains(id);
    }
    bool noModifiers() const {
        Window root, child;
        int x, y, wx, wy;
        unsigned state;
        return XQueryPointer(display_, DefaultRootWindow(display_), &root, &child, &x, &y, &wx, &wy,
                             &state) &&
               !(state & (ControlMask | ShiftMask | Mod1Mask | Mod4Mask));
    }
    bool fake(KeySym symbol, bool pressed) const {
        const auto code = XKeysymToKeycode(display_, symbol);
        return code && XTestFakeKeyEvent(display_, code, pressed, CurrentTime);
    }
    bool keyboardBusy() const {
        return (keyboardGrabbed && keyboardGrabbed()) || !noModifiers();
    }
    void pasteWhenReleased(quint64 epoch, int checks) {
        if (epoch != epoch_ || !pending_)
            return;
        // X11 routes all keyboard events to a passive grab until key-up.
        // A fast transcription can finish while the stop shortcut is held.
        if (keyboardBusy() && checks < 100) {
            QTimer::singleShot(15, this, [this, epoch, checks] { pasteWhenReleased(epoch, checks + 1); });
            return;
        }
        if (!checks)
            return dispatchPaste(false);
        // Let the accessibility bus report the end of the grab. Some editors
        // briefly lose focus even though the field and window stay the same.
        QTimer::singleShot(45, this, [this, epoch] {
            if (epoch == epoch_ && pending_)
                dispatchPaste(true);
        });
    }
    void dispatchPaste(bool waited) {
        if (waited && focus_ && !focus_->unchanged() && focus_->sameEditor() &&
            !target_.isEmpty() && target_ == window()) {
            focus_->mark();
            if (verify_)
                focus_->prepare();
        }
        auto* clip = QGuiApplication::clipboard();
        if ((kolFocused && kolFocused()) || !sameTarget() || focus_->password() ||
            !offer_ || !clip->ownsClipboard() || clip->mimeData() != offer_) {
            done(false, blocked);
            return;
        }
        if (keepTranscriptOnClipboard) {
            old_.reset();
            offer_.clear(); // QClipboard owns the published data.
        }
        if (!xPaste()) {
            done(false, blocked);
            return;
        }
        verifyLater();
    }
    bool xPaste() {
        if (keyboardBusy() || !fake(XK_Control_L, true))
            return false;
        bool ok = !terminal_ || fake(XK_Shift_L, true);
        if (ok)
            ok = fake(XK_v, true);
        ok = fake(XK_v, false) && ok;
        if (terminal_)
            ok = fake(XK_Shift_L, false) && ok;
        ok = fake(XK_Control_L, false) && ok;
        XFlush(display_);
        return ok;
    }
    bool saveClipboard() {
        auto* clipboard = QGuiApplication::clipboard();
        auto backup = std::make_unique<QMimeData>();
        qsizetype size = 0;
        if (const auto* previous = clipboard->mimeData()) {
            const auto formats = previous->formats();
            if (formats.size() > 16)
                return false;
            for (const auto& mime : formats) {
                const auto base = mime.section(';', 0, 0).toLower();
                if (base != "text/plain" && base != "text/html" && mime != "image/png")
                    return false;
                const auto bytes = previous->data(mime);
                size += bytes.size();
                if (size > 8 * 1024 * 1024 || bytes.isNull())
                    return false;
                backup->setData(mime, bytes);
            }
        }
        old_ = std::move(backup);
        offer_ = new QMimeData;
        offer_->setText(text_);
        clipboard->setMimeData(offer_);
        return clipboard->ownsClipboard() && clipboard->mimeData() == offer_;
    }
    bool enabled_ = false, restore_ = false, verify_ = false, pending_ = false, terminal_ = false;
    bool protectFocus_ = true;
    std::unique_ptr<Focus> focus_;
    std::unique_ptr<PlasmaFocus> plasma_;
    quint64 plasmaMark_ = 0;
    QByteArray target_;
    QString text_, delivery_;
    quint64 epoch_ = 0, marked_ = 0, focusEpoch_ = 0;
    Display* display_ = nullptr;
    std::unique_ptr<WaylandPaste> wayland_;
    std::unique_ptr<QMimeData> old_;
    QPointer<QMimeData> offer_;
#ifdef KOL_KWAYLAND
    QPointer<KWayland::Client::PlasmaWindowManagement> windows_;
#endif
};
} // namespace
std::unique_ptr<DesktopInput> platformInput() {
    return std::make_unique<LinuxInput>();
}
} // namespace kol
