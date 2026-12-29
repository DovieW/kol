#include "shortcuts.h"
#include <QSocketNotifier>
#include <X11/XKBlib.h>
#include <X11/Xproto.h>
#include <X11/keysym.h>

namespace kol {
namespace {
// XGrabKey errors are asynchronous. Only intercept a grab on our dedicated
// connection; leave unrelated errors to Qt's handler.
Display* binding = nullptr;
XErrorHandler previous = nullptr;
bool rejected = false;
int onError(Display* display, XErrorEvent* event) {
    if (display == binding && event->request_code == X_GrabKey) {
        rejected = true;
        return 0;
    }
    return previous ? previous(display, event) : 0;
}
constexpr unsigned locks[] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask};
using Combo = QPair<unsigned, unsigned>;
class XKeys final : public ShortcutBackend {
  public:
    XKeys() : display_(XOpenDisplay(nullptr)) {
        if (!display_)
            return;
        Bool supported;
        XkbSetDetectableAutoRepeat(display_, True, &supported);
        auto* notifier = new QSocketNotifier(ConnectionNumber(display_), QSocketNotifier::Read, this);
        connect(notifier, &QSocketNotifier::activated, this, [this] { drain(); });
    }
    ~XKeys() override {
        if (display_)
            XCloseDisplay(display_);
    }
    QString name() const override { return "X11"; }
    bool supports(const QKeySequence& sequence) const override {
        const auto key = portalTrigger(sequence).section('+', -1).toLatin1();
        const auto symbol = XStringToKeysym(key.constData());
        return display_ && symbol != NoSymbol && XKeysymToKeycode(display_, symbol) != 0;
    }
    bool keyboardGrabbed() const override { return !held_.isEmpty(); }
    bool modifiersDown() const override {
        return modifiers() & (ControlMask | ShiftMask | Mod1Mask | Mod4Mask);
    }
    bool stillHeld(const QKeySequence& sequence) const override {
        // The passive grab can outlive a modifier released before the key.
        const auto required = modifierMask(sequence);
        return !required || (modifiers() & required) == required;
    }
    void bind(const Bindings& bindings) override {
        if (!display_) {
            emit assignment({}, "Cannot connect to X11.");
            return;
        }
        XUngrabKey(display_, AnyKey, AnyModifier, DefaultRootWindow(display_));
        XSync(display_, False);
        keys_.clear();
        held_.clear();
        QJsonObject assigned;
        for (auto it = bindings.begin(); it != bindings.end(); ++it) {
            if (grab(it.key(), it.value()))
                assigned[it.key()] = it.value().toString(QKeySequence::NativeText);
        }
        emit assignment(assigned,
                        assigned.size() < bindings.size()
                            ? "Shortcut unavailable or already in use. Choose another combination."
                            : QString{});
    }
    void armEscape(bool armed) override {
        if (!display_)
            return;
        if (armed) {
            grab("escape", QKeySequence(Qt::Key_Escape));
            return;
        }
        const auto code = XKeysymToKeycode(display_, XK_Escape);
        keys_.remove({code, 0});
        // An active passive grab survives XUngrabKey until the physical release.
        // Keep tracking it so a fast transcript cannot paste into the grab.
        for (auto mask : locks)
            XUngrabKey(display_, code, mask, DefaultRootWindow(display_));
        XFlush(display_);
    }

  private:
    unsigned modifiers() const {
        Window root, child;
        int x, y, wx, wy;
        unsigned state = 0;
        if (!display_ || !XQueryPointer(display_, DefaultRootWindow(display_), &root, &child, &x, &y,
                                       &wx, &wy, &state))
            return 0;
        return state;
    }
    static unsigned modifierMask(const QKeySequence& value) {
        const auto parts = portalTrigger(value).split('+');
        unsigned state = 0;
        if (parts.contains("CTRL"))
            state |= ControlMask;
        if (parts.contains("ALT"))
            state |= Mod1Mask;
        if (parts.contains("SHIFT"))
            state |= ShiftMask;
        if (parts.contains("LOGO"))
            state |= Mod4Mask;
        return state;
    }
    bool grab(const QString& action, const QKeySequence& value) {
        const auto key = portalTrigger(value).section('+', -1).toLatin1();
        const auto symbol = XStringToKeysym(key.constData());
        const auto code = XKeysymToKeycode(display_, symbol);
        if (symbol == NoSymbol || code == 0)
            return false;
        const auto state = modifierMask(value);
        binding = display_;
        rejected = false;
        previous = XSetErrorHandler(onError);
        for (auto lock : locks)
            XGrabKey(display_, code, state | lock, DefaultRootWindow(display_), False, GrabModeAsync,
                     GrabModeAsync);
        XSync(display_, False);
        XSetErrorHandler(previous);
        binding = nullptr;
        if (rejected) {
            for (auto lock : locks)
                XUngrabKey(display_, code, state | lock, DefaultRootWindow(display_));
            XFlush(display_);
            return false;
        }
        keys_.insert({code, state}, action);
        QMetaObject::invokeMethod(this, [this] { drain(); }, Qt::QueuedConnection);
        return true;
    }
    void drain() {
        while (XPending(display_)) {
            XEvent event;
            XNextEvent(display_, &event);
            if (event.type != KeyPress && event.type != KeyRelease)
                continue;
            const auto code = event.xkey.keycode;
            const auto state = event.xkey.state & (ControlMask | Mod1Mask | Mod4Mask | ShiftMask);
            if (event.type == KeyPress) {
                const auto action = keys_.value({code, state});
                if (!action.isEmpty() && !held_.contains(code)) {
                    held_[code] = action;
                    emit key(action, true);
                }
            } else if (held_.contains(code))
                emit key(held_.take(code), false);
        }
    }
    Display* display_;
    QMap<Combo, QString> keys_;
    QMap<unsigned, QString> held_;
};
} // namespace
bool platformShortcutSupported(const QKeySequence& sequence) {
    const auto key = portalTrigger(sequence).section('+', -1).toLatin1();
    return !key.isEmpty() && XStringToKeysym(key.constData()) != NoSymbol;
}
std::unique_ptr<ShortcutBackend> xShortcuts() {
    return std::make_unique<XKeys>();
}
} // namespace kol
