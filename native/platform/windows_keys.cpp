#include "shortcuts.h"
#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QGuiApplication>
#include <windows.h>

namespace kol {
namespace {
UINT sideCode(const QString& name) {
    static const QMap<QString, UINT> codes{
        {"Left Alt", VK_LMENU}, {"Right Alt", VK_RMENU}, {"Left Ctrl", VK_LCONTROL},
        {"Right Ctrl", VK_RCONTROL}, {"Left Shift", VK_LSHIFT}, {"Right Shift", VK_RSHIFT},
        {"Left Win", VK_LWIN}, {"Right Win", VK_RWIN}};
    return codes.value(name);
}
UINT virtualKey(QKeyCombination chord) {
    const auto key = chord.key();
    if (chord.keyboardModifiers().testFlag(Qt::KeypadModifier)) {
        if (key >= Qt::Key_0 && key <= Qt::Key_9)
            return VK_NUMPAD0 + key - Qt::Key_0;
        switch (key) {
        case Qt::Key_Period: return VK_DECIMAL;
        case Qt::Key_Plus: return VK_ADD;
        case Qt::Key_Minus: return VK_SUBTRACT;
        case Qt::Key_Asterisk: return VK_MULTIPLY;
        case Qt::Key_Slash: return VK_DIVIDE;
        default: return 0;
        }
    }
    switch (key) {
    case Qt::Key_Menu: return VK_APPS;
    case Qt::Key_Print: return VK_SNAPSHOT;
    case Qt::Key_Pause: return VK_PAUSE;
    case Qt::Key_CapsLock: return VK_CAPITAL;
    case Qt::Key_NumLock: return VK_NUMLOCK;
    case Qt::Key_ScrollLock: return VK_SCROLL;
    case Qt::Key_VolumeMute: return VK_VOLUME_MUTE;
    case Qt::Key_VolumeUp: return VK_VOLUME_UP;
    case Qt::Key_VolumeDown: return VK_VOLUME_DOWN;
    case Qt::Key_MediaPrevious: return VK_MEDIA_PREV_TRACK;
    case Qt::Key_MediaNext: return VK_MEDIA_NEXT_TRACK;
    case Qt::Key_MediaStop: return VK_MEDIA_STOP;
    case Qt::Key_MediaTogglePlayPause: return VK_MEDIA_PLAY_PAUSE;
    default: break;
    }
    if (key >= Qt::Key_Exclam && key <= Qt::Key_AsciiTilde &&
        !(key >= Qt::Key_A && key <= Qt::Key_Z) && !(key >= Qt::Key_0 && key <= Qt::Key_9)) {
        const auto mapped = VkKeyScanW(WCHAR(key));
        return mapped >= 0 && !HIBYTE(mapped) ? LOBYTE(mapped) : 0;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
        return VK_F1 + key - Qt::Key_F1;
    if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9))
        return UINT(key);
    if (key == Qt::Key_Left)
        return VK_LEFT;
    if (key == Qt::Key_Right)
        return VK_RIGHT;
    if (key == Qt::Key_Up)
        return VK_UP;
    if (key == Qt::Key_Down)
        return VK_DOWN;
    if (key == Qt::Key_Tab)
        return VK_TAB;
    if (key == Qt::Key_Backspace)
        return VK_BACK;
    if (key == Qt::Key_Delete)
        return VK_DELETE;
    if (key == Qt::Key_Home)
        return VK_HOME;
    if (key == Qt::Key_End)
        return VK_END;
    if (key == Qt::Key_PageUp)
        return VK_PRIOR;
    if (key == Qt::Key_PageDown)
        return VK_NEXT;
    if (key == Qt::Key_Insert)
        return VK_INSERT;
    if (key == Qt::Key_Space)
        return VK_SPACE;
    if (key == Qt::Key_Return)
        return VK_RETURN;
    if (key == Qt::Key_Escape)
        return VK_ESCAPE;
    return 0;
}
class WindowsKeys final : public ShortcutBackend, public QAbstractNativeEventFilter {
  public:
    WindowsKeys() {
        QCoreApplication::instance()->installNativeEventFilter(this);
        // RegisterHotKey cannot distinguish modifier sides. Only sample keys
        // explicitly chosen for direct use. No keyboard hook or text capture.
        direct_.setInterval(16);
        connect(&direct_, &QTimer::timeout, this, [this] {
            for (const auto code : directKeys_.keys()) {
                const bool down = (GetAsyncKeyState(code) & 0x8000) != 0;
                if (down == directDown_.contains(code))
                    continue;
                if (down)
                    directDown_.insert(code);
                else
                    directDown_.remove(code);
                emit key(directKeys_.value(code), down);
            }
        });
        // RegisterHotKey only sends key-down. A hold duration can be set on
        // any binding, so track each activated chord until its release.
        release_.setInterval(16);
        connect(&release_, &QTimer::timeout, this, [this] {
            for (const auto id : held_.values()) {
                if (!heldChord(keys_.value(id).second)) {
                    held_.remove(id);
                    emit key(keys_.value(id).first, false);
                }
            }
            if (held_.isEmpty())
                release_.stop();
        });
    }
    ~WindowsKeys() override {
        QCoreApplication::instance()->removeNativeEventFilter(this);
        clear();
    }
    QString name() const override { return "Windows"; }
    bool modifiersDown() const override {
        return QGuiApplication::queryKeyboardModifiers() != Qt::NoModifier;
    }
    bool stillHeld(const QKeySequence& sequence) const override {
        if (const auto code = sideCode(modifierSide(sequence)))
            return (GetAsyncKeyState(code) & 0x8000) != 0;
        return sequence.count() == 1 && heldChord(sequence[0]);
    }
    bool supports(const QKeySequence& sequence) const override {
        return platformShortcutSupported(sequence);
    }
    void bind(const Bindings& bindings) override {
        clear();
        QJsonObject assigned;
        int id = 0x4b10;
        for (auto it = bindings.begin(); it != bindings.end(); ++it) {
            const auto side = modifierSide(it.value());
            if (const auto code = sideCode(side)) {
                directKeys_.insert(code, it.key());
                if (GetAsyncKeyState(code) & 0x8000)
                    directDown_.insert(code);
                assigned[it.key()] = side;
                direct_.start();
            } else if (grab(++id, it.key(), it.value()[0]))
                assigned[it.key()] = it.value().toString(QKeySequence::NativeText);
        }
        emit assignment(assigned,
                        assigned.size() < bindings.size()
                            ? "Shortcut unavailable or already in use. Choose another combination."
                            : QString{});
    }
    void armEscape(bool armed) override {
        if (armed)
            grab(escapeId, "escape", QKeyCombination(Qt::Key_Escape));
        else if (keys_.remove(escapeId)) {
            UnregisterHotKey(nullptr, escapeId);
            held_.remove(escapeId);
        }
    }
    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override {
        auto* msg = static_cast<MSG*>(message);
        if (msg->message != WM_HOTKEY)
            return false;
        const auto id = int(msg->wParam);
        if (!keys_.contains(id))
            return false;
        const auto action = keys_.value(id).first;
        // MOD_NOREPEAT means another activation is a fresh press even if
        // both events arrived within one polling interval.
        if (held_.remove(id))
            emit key(action, false);
        held_.insert(id);
        release_.start();
        emit key(action, true);
        return true;
    }

  private:
    static bool heldChord(QKeyCombination chord) {
        const auto down = [](UINT key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
        const auto mods = chord.keyboardModifiers();
        return down(virtualKey(chord)) && (!mods.testFlag(Qt::ControlModifier) || down(VK_CONTROL)) &&
               (!mods.testFlag(Qt::AltModifier) || down(VK_MENU)) &&
               (!mods.testFlag(Qt::ShiftModifier) || down(VK_SHIFT)) &&
               (!mods.testFlag(Qt::MetaModifier) || down(VK_LWIN) || down(VK_RWIN));
    }
    void clear() {
        direct_.stop();
        directKeys_.clear();
        directDown_.clear();
        release_.stop();
        held_.clear();
        for (const auto id : keys_.keys())
            UnregisterHotKey(nullptr, id);
        keys_.clear();
    }
    bool grab(int id, const QString& action, QKeyCombination chord) {
        const auto code = virtualKey(chord);
        const auto flags = chord.keyboardModifiers();
        UINT mods = MOD_NOREPEAT;
        if (flags.testFlag(Qt::ShiftModifier))
            mods |= MOD_SHIFT;
        if (flags.testFlag(Qt::AltModifier))
            mods |= MOD_ALT;
        if (flags.testFlag(Qt::ControlModifier))
            mods |= MOD_CONTROL;
        if (flags.testFlag(Qt::MetaModifier))
            mods |= MOD_WIN;
        if (!code || !RegisterHotKey(nullptr, id, mods, code))
            return false;
        keys_[id] = {action, chord};
        return true;
    }
    static constexpr int escapeId = 0x4b01;
    QMap<int, QPair<QString, QKeyCombination>> keys_;
    QSet<int> held_;
    QTimer release_, direct_;
    QMap<UINT, QString> directKeys_;
    QSet<UINT> directDown_;
};
} // namespace
bool platformShortcutSupported(const QKeySequence& sequence) {
    return sequence.count() == 1 && (sideCode(modifierSide(sequence)) || virtualKey(sequence[0]));
}
std::unique_ptr<ShortcutBackend> platformShortcuts() {
    return std::make_unique<WindowsKeys>();
}
} // namespace kol
