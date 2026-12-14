#include "insertion.h"
#include "focus.h"
#include "wayland_paste.h"
#include <QClipboard>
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
                if (!sameTarget() || !wayland_->shortcut(terminal_)) {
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
    void enable(bool active) override {
        if (enabled_ == active)
            return;
        enabled_ = active;
        if (active) {
            focus_ = std::make_unique<Focus>();
            focus_->listen();
            if (wayland_)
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
        if (wayland_)
            return wayland_->status();
        return {{"backend", "X11"}, {"ready", display_ != nullptr}};
    }
    void mark() override {
        if (focus_)
            focus_->mark();
        target_ = window();
        marked_ = focusEpoch_;
    }
    bool sameTarget() const override {
        if (!enabled_ || !focus_ || !focus_->unchanged() || focusEpoch_ != marked_ ||
            QGuiApplication::focusWindow())
            return false;
        if (!target_.isEmpty())
            return target_ == window();
        return focus_->valid();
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
            else if (focus_->direct(text))
                verifyLater();
            else
                done(false, blocked);
        } else if (display_) {
            if (!saveClipboard()) {
                done(false, protectedClipboard);
                return;
            }
            if (!sameTarget() || !xPaste()) {
                done(false, blocked);
                return;
            }
            verifyLater();
        } else
            done(false, blocked);
    }
    void cancel() override {
        pending_ = false;
        ++epoch_;
        text_.clear();
        if (wayland_)
            wayland_->restore();
        if (old_) {
            auto* clip = QGuiApplication::clipboard();
            if (offer_ && clip->ownsClipboard() && clip->mimeData() == offer_) {
                if (old_->formats().isEmpty())
                    clip->clear();
                else
                    clip->setMimeData(old_.release());
            }
            old_.reset();
            offer_.clear();
        }
    }
    bool enter() override {
        if (!sameTarget())
            return false;
        if (wayland_)
            return wayland_->enter();
        if (!display_ || !noModifiers())
            return false;
        const bool sent = fake(XK_Return, true) && fake(XK_Return, false);
        XFlush(display_);
        return sent;
    }

  private:
    void verifyLater() {
        const auto epoch = epoch_;
        QTimer::singleShot(260, this, [this, epoch] {
            if (epoch != epoch_ || !pending_)
                return;
            const auto verified = verify_ && sameTarget() && focus_->confirmed(text_);
            done(verified, {});
        });
    }
    void done(bool ok, const QString& message) {
        cancel();
        emit pasted(ok, message);
    }
    QByteArray window() const {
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
        QString id;
#ifdef KOL_KWAYLAND
        if (windows_ && windows_->activeWindow())
            id = windows_->activeWindow()->appId();
#endif
        if (display_ && !target_.isEmpty()) {
            Window current = target_.toULongLong();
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
    bool xPaste() {
        if (!noModifiers() || !fake(XK_Control_L, true))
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
    bool enabled_ = false, verify_ = false, pending_ = false, terminal_ = false;
    std::unique_ptr<Focus> focus_;
    QByteArray target_;
    QString text_;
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
