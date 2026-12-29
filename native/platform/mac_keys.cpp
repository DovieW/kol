#include "shortcuts.h"
#include <Carbon/Carbon.h>
#include <QGuiApplication>

namespace kol {
namespace {
int virtualKey(Qt::Key key) {
    static constexpr int functions[] = {kVK_F1,  kVK_F2,  kVK_F3,  kVK_F4,  kVK_F5,  kVK_F6,  kVK_F7,
                                        kVK_F8,  kVK_F9,  kVK_F10, kVK_F11, kVK_F12, kVK_F13, kVK_F14,
                                        kVK_F15, kVK_F16, kVK_F17, kVK_F18, kVK_F19, kVK_F20};
    static constexpr int chars[] = {
        kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E, kVK_ANSI_F, kVK_ANSI_G,
        kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L, kVK_ANSI_M, kVK_ANSI_N,
        kVK_ANSI_O, kVK_ANSI_P, kVK_ANSI_Q, kVK_ANSI_R, kVK_ANSI_S, kVK_ANSI_T, kVK_ANSI_U,
        kVK_ANSI_V, kVK_ANSI_W, kVK_ANSI_X, kVK_ANSI_Y, kVK_ANSI_Z};
    static constexpr int digits[] = {kVK_ANSI_0, kVK_ANSI_1, kVK_ANSI_2, kVK_ANSI_3, kVK_ANSI_4,
                                     kVK_ANSI_5, kVK_ANSI_6, kVK_ANSI_7, kVK_ANSI_8, kVK_ANSI_9};
    if (key >= Qt::Key_F1 && key <= Qt::Key_F20)
        return functions[key - Qt::Key_F1];
    if (key >= Qt::Key_A && key <= Qt::Key_Z)
        return chars[key - Qt::Key_A];
    if (key >= Qt::Key_0 && key <= Qt::Key_9)
        return digits[key - Qt::Key_0];
    if (key == Qt::Key_Left)
        return kVK_LeftArrow;
    if (key == Qt::Key_Right)
        return kVK_RightArrow;
    if (key == Qt::Key_Up)
        return kVK_UpArrow;
    if (key == Qt::Key_Down)
        return kVK_DownArrow;
    if (key == Qt::Key_Tab)
        return kVK_Tab;
    if (key == Qt::Key_Backspace)
        return kVK_Delete;
    if (key == Qt::Key_Delete)
        return kVK_ForwardDelete;
    if (key == Qt::Key_Home)
        return kVK_Home;
    if (key == Qt::Key_End)
        return kVK_End;
    if (key == Qt::Key_PageUp)
        return kVK_PageUp;
    if (key == Qt::Key_PageDown)
        return kVK_PageDown;
    if (key == Qt::Key_Space)
        return kVK_Space;
    if (key == Qt::Key_Return)
        return kVK_Return;
    if (key == Qt::Key_Escape)
        return kVK_Escape;
    return -1;
}
class MacKeys final : public ShortcutBackend {
  public:
    MacKeys() {
        EventTypeSpec events[] = {{kEventClassKeyboard, kEventHotKeyPressed},
                                  {kEventClassKeyboard, kEventHotKeyReleased}};
        InstallApplicationEventHandler(handle, 2, events, this, &handler_);
    }
    ~MacKeys() override {
        clear();
        if (handler_)
            RemoveEventHandler(handler_);
    }
    QString name() const override { return "macOS"; }
    bool modifiersDown() const override {
        return QGuiApplication::queryKeyboardModifiers() != Qt::NoModifier;
    }
    bool stillHeld(const QKeySequence& sequence) const override {
        // Carbon releases the action key. A required modifier may go up first.
        const auto required = sequence[0].keyboardModifiers();
        return (QGuiApplication::queryKeyboardModifiers() & required) == required;
    }
    bool supports(const QKeySequence& sequence) const override {
        return platformShortcutSupported(sequence);
    }
    void bind(const Bindings& keys) override {
        clear();
        QJsonObject assigned;
        UInt32 id = 1;
        for (auto it = keys.begin(); it != keys.end(); ++it) {
            if (grab(++id, it.key(), it.value()[0]))
                assigned[it.key()] = it.value().toString(QKeySequence::NativeText);
        }
        emit assignment(assigned,
                        assigned.size() < keys.size()
                            ? "Shortcut unavailable. Check macOS Keyboard Shortcuts and function keys."
                            : QString{});
    }
    void armEscape(bool active) override {
        if (active)
            grab(1, "escape", QKeyCombination(Qt::Key_Escape));
        else if (hotkeys_.contains(1))
            UnregisterEventHotKey(hotkeys_.take(1).second);
    }

  private:
    static OSStatus handle(EventHandlerCallRef, EventRef event, void* context) {
        EventHotKeyID id{};
        auto* self = static_cast<MacKeys*>(context);
        if (GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, nullptr, sizeof(id),
                              nullptr, &id) != noErr ||
            id.signature != signature || !self->hotkeys_.contains(id.id))
            return eventNotHandledErr;
        emit self->key(self->hotkeys_.value(id.id).first, GetEventKind(event) == kEventHotKeyPressed);
        return noErr;
    }
    bool grab(UInt32 id, const QString& action, QKeyCombination chord) {
        const auto code = virtualKey(chord.key());
        const auto flags = chord.keyboardModifiers();
        UInt32 mods = 0;
        if (flags.testFlag(Qt::ShiftModifier))
            mods |= shiftKey;
        if (flags.testFlag(Qt::AltModifier))
            mods |= optionKey;
        if (flags.testFlag(Qt::ControlModifier))
            mods |= cmdKey;
        if (flags.testFlag(Qt::MetaModifier))
            mods |= controlKey;
        EventHotKeyRef ref = nullptr;
        if (!handler_ || code < 0 ||
            RegisterEventHotKey(code, mods, {signature, id}, GetApplicationEventTarget(), 0, &ref) !=
                noErr)
            return false;
        hotkeys_[id] = {action, ref};
        return true;
    }
    void clear() {
        for (const auto& entry : std::as_const(hotkeys_))
            UnregisterEventHotKey(entry.second);
        hotkeys_.clear();
    }
    static constexpr OSType signature = 0x4b6f6c31;
    EventHandlerRef handler_ = nullptr;
    QMap<UInt32, QPair<QString, EventHotKeyRef>> hotkeys_;
};
} // namespace
bool platformShortcutSupported(const QKeySequence& sequence) {
    return sequence.count() == 1 && virtualKey(sequence[0].key()) >= 0;
}
std::unique_ptr<ShortcutBackend> platformShortcuts() {
    return std::make_unique<MacKeys>();
}
} // namespace kol
