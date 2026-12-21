#include "shortcuts.h"
#include <QAbstractNativeEventFilter>
#include <QCoreApplication>
#include <QGuiApplication>
#include <windows.h>

namespace kol {
namespace {
UINT virtualKey(Qt::Key key) {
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
        // RegisterHotKey only sends a down event. Check *only* the held
        // action key, and only until release; never monitor unrelated input.
        release_.setInterval(16);
        connect(&release_, &QTimer::timeout, this, [this] {
            for (const auto id : held_.values()) {
                if ((GetAsyncKeyState(keys_.value(id).second) & 0x8000) == 0) {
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
    bool supports(const QKeySequence& sequence) const override {
        return platformShortcutSupported(sequence);
    }
    void bind(const Bindings& bindings) override {
        clear();
        QJsonObject assigned;
        int id = 0x4b10;
        for (auto it = bindings.begin(); it != bindings.end(); ++it) {
            if (grab(++id, it.key(), it.value()[0]))
                assigned[it.key()] = it.value().toString(QKeySequence::NativeText);
        }
        emit assignment(assigned,
                        assigned.size() < bindings.size()
                            ? "Shortcut unavailable or already in use. Choose another combination."
                            : QString{});
    }
    void armEscape(bool armed) override {
        if (armed)
            grab(cancelId, "cancel", QKeyCombination(Qt::Key_Escape));
        else if (keys_.remove(cancelId)) {
            UnregisterHotKey(nullptr, cancelId);
            held_.remove(cancelId);
        }
    }
    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override {
        auto* msg = static_cast<MSG*>(message);
        if (msg->message != WM_HOTKEY)
            return false;
        const auto id = int(msg->wParam);
        if (!keys_.contains(id))
            return false;
        if (held_.contains(id))
            return true;
        const auto action = keys_.value(id).first;
        if (action.startsWith("hold") || action == "cancel" || action.startsWith("pasteLast")) {
            held_.insert(id);
            release_.start();
            emit key(action, true);
        } else {
            emit key(action, true);
            emit key(action, false);
        }
        return true;
    }

  private:
    void clear() {
        release_.stop();
        held_.clear();
        for (const auto id : keys_.keys())
            UnregisterHotKey(nullptr, id);
        keys_.clear();
    }
    bool grab(int id, const QString& action, QKeyCombination chord) {
        const auto code = virtualKey(chord.key());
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
        keys_[id] = {action, code};
        return true;
    }
    static constexpr int cancelId = 0x4b01;
    QMap<int, QPair<QString, UINT>> keys_;
    QSet<int> held_;
    QTimer release_;
};
} // namespace
bool platformShortcutSupported(const QKeySequence& sequence) {
    return sequence.count() == 1 && virtualKey(sequence[0].key()) != 0;
}
std::unique_ptr<ShortcutBackend> platformShortcuts() {
    return std::make_unique<WindowsKeys>();
}
} // namespace kol
