#include "insertion.h"
#include <QFileInfo>
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QPointer>
#include <QTimer>
#include <windows.h>
#include <objbase.h>
#include <oleacc.h>
#include <uiautomation.h>
#include <wrl/client.h>

namespace kol {
namespace {
using Microsoft::WRL::ComPtr;
struct Target {
    HWND window = nullptr;
    HWND control = nullptr;
    DWORD pid = 0;
    bool operator==(const Target&) const = default;
};
Target foreground() {
    Target result;
    result.window = GetForegroundWindow();
    if (!result.window)
        return {};
    const auto tid = GetWindowThreadProcessId(result.window, &result.pid);
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (!tid || result.pid == GetCurrentProcessId() || !GetGUIThreadInfo(tid, &info))
        return {};
    result.control = info.hwndFocus;
    return result;
}
INPUT stroke(WORD key, bool down) {
    INPUT event{};
    event.type = INPUT_KEYBOARD;
    event.ki.wVk = key;
    event.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    return event;
}
bool modifiersClear() {
    for (auto key : {VK_CONTROL, VK_SHIFT, VK_MENU, VK_LWIN, VK_RWIN})
        if (GetAsyncKeyState(key) & 0x8000)
            return false;
    return true;
}
ComPtr<IUIAutomationTextRange> selection(IUIAutomationElement* field) {
    ComPtr<IUIAutomationTextPattern> text;
    ComPtr<IUIAutomationTextRangeArray> ranges;
    ComPtr<IUIAutomationTextRange> range;
    int n = 0;
    if (field && SUCCEEDED(field->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&text))) && text &&
        SUCCEEDED(text->GetSelection(&ranges)) && ranges && SUCCEEDED(ranges->get_Length(&n)) && n == 1)
        ranges->GetElement(0, &range);
    return range;
}
class WindowsInput final : public DesktopInput {
  public:
    WindowsInput() {
        initialized_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation_));
        ComPtr<IUIAutomation2> control;
        if (automation_ && SUCCEEDED(automation_.As(&control))) {
            control->put_ConnectionTimeout(350);
            control->put_TransactionTimeout(350);
        }
    }
    ~WindowsInput() override {
        cancel();
        field_.Reset();
        automation_.Reset();
        if (initialized_)
            CoUninitialize();
    }
    QString application() const override {
        const auto ids = applicationIds();
        return ids.isEmpty() ? QString{} : ids.last();
    }
    QStringList applicationIds() const override {
        auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, foreground().pid);
        if (!process)
            return {};
        wchar_t name[32768];
        DWORD size = 32768;
        bool ok = QueryFullProcessImageNameW(process, 0, name, &size);
        CloseHandle(process);
        if (!ok)
            return {};
        const auto path = QString::fromWCharArray(name, int(size));
        return {path, QFileInfo(path).fileName()};
    }
    QByteArray windowId() const override {
        const auto target = foreground();
        if (!target.window || !target.pid)
            return {};
        return QByteArray::number(qulonglong(reinterpret_cast<quintptr>(target.window))) + ':' +
               QByteArray::number(quint32(target.pid));
    }
    std::function<bool()> focusCheck() const override {
        const auto target = foreground();
        ComPtr<IUIAutomationElement> field;
        if (automation_)
            automation_->GetFocusedElement(&field);
        return [this, target, field] {
            ComPtr<IUIAutomationElement> current;
            BOOL equal = FALSE;
            return target.window && target == foreground() && field && automation_ &&
                   SUCCEEDED(automation_->GetFocusedElement(&current)) && current &&
                   SUCCEEDED(automation_->CompareElements(current.Get(), field.Get(), &equal)) && equal;
        };
    }
    void mark() override {
        target_ = foreground();
        field_.Reset();
        if (target_.window && automation_)
            automation_->GetFocusedElement(&field_);
    }
    bool sameTarget() const override {
        if (!target_.window || target_ != foreground())
            return false;
        if (!field_)
            return false;
        ComPtr<IUIAutomationElement> current;
        BOOL equal = FALSE, secret = TRUE;
        return SUCCEEDED(automation_->GetFocusedElement(&current)) && current &&
               SUCCEEDED(automation_->CompareElements(current.Get(), field_.Get(), &equal)) && equal &&
               SUCCEEDED(current->get_CurrentIsPassword(&secret)) && !secret;
    }
    QJsonObject status() const override { return {{"backend", "Windows"}, {"ready", true}}; }
    bool pasteFocused(const QString& text) override {
        deliver(text, false, false);
        return true;
    }
    void paste(const QString& text, bool verify) override { deliver(text, verify, true); }
    void deliver(const QString& text, bool verify, bool requireTarget) {
        auto* clip = QGuiApplication::clipboard();
        auto saved = std::make_unique<QMimeData>();
        qsizetype size = 0;
        if (requireTarget && !sameTarget()) {
            emit pasted(false, "Unable to verify a safe destination. Paste skipped.");
            return;
        }
        if (const auto* mime = clip->mimeData()) {
            const auto formats = mime->formats();
            if (formats.size() > 16 || mime->hasUrls()) {
                emit pasted(false, "Could not safely preserve the clipboard.");
                return;
            }
            const auto counter = GetClipboardSequenceNumber();
            for (const auto& name : formats) {
                const auto data = mime->data(name);
                size += data.size();
                if (data.isNull() || size > 8 * 1024 * 1024 ||
                    name.contains("ExcludeClipboardContentFromMonitorProcessing")) {
                    emit pasted(false, "Could not safely preserve the clipboard.");
                    return;
                }
                saved->setData(name, data);
            }
            if (GetClipboardSequenceNumber() != counter) {
                emit pasted(false, "Clipboard changed. Paste skipped.");
                return;
            }
        }
        auto before = verify ? selection(field_.Get()) : ComPtr<IUIAutomationTextRange>{};
        saved_ = std::move(saved);
        offer_ = new QMimeData;
        offer_->setText(text);
        clip->setMimeData(offer_);
        sequence_ = GetClipboardSequenceNumber();
        if (!offer_ || !clip->ownsClipboard() || !modifiersClear() || (requireTarget && !sameTarget())) {
            cancel();
            emit pasted(false, "Focus, clipboard or modifiers changed. Paste skipped.");
            return;
        }
        INPUT combo[] = {stroke(VK_CONTROL, true), stroke('V', true), stroke('V', false),
                         stroke(VK_CONTROL, false)};
        if (SendInput(4, combo, sizeof(INPUT)) != 4) {
            SendInput(2, combo + 2, sizeof(INPUT));
            cancel();
            emit pasted(false, "Paste was blocked by Windows. Check the destination.");
            return;
        }
        const auto generation = ++generation_;
        QTimer::singleShot(220, this, [this, generation, text, before, verify] {
            if (generation != generation_)
                return;
            bool confirmed = !verify;
            if (before && sameTarget()) {
                auto after = selection(field_.Get());
                int moved = 0;
                if (after &&
                    SUCCEEDED(after->CompareEndpoints(TextPatternRangeEndpoint_Start, before.Get(),
                                                      TextPatternRangeEndpoint_Start, &moved)) &&
                    moved > 0) {
                    int changed = 0;
                    const auto count = int(text.toUcs4().size());
                    BSTR value = nullptr;
                    if (SUCCEEDED(after->MoveEndpointByUnit(TextPatternRangeEndpoint_Start,
                                                            TextUnit_Character, -count, &changed)) &&
                        changed == -count && SUCCEEDED(after->GetText(int(text.size() + 1), &value)) &&
                        value)
                        confirmed = QString::fromWCharArray(value, SysStringLen(value)) == text;
                    SysFreeString(value);
                }
            }
            cancel();
            emit pasted(confirmed, {});
        });
    }
    bool enter() override {
        if (!modifiersClear() || !sameTarget())
            return false;
        INPUT send[] = {stroke(VK_RETURN, true), stroke(VK_RETURN, false)};
        if (SendInput(2, send, sizeof(INPUT)) == 2)
            return true;
        SendInput(1, send + 1, sizeof(INPUT));
        return false;
    }
    void cancel() override {
        ++generation_;
        if (!saved_)
            return;
        auto* clipboard = QGuiApplication::clipboard();
        if (offer_ && clipboard->ownsClipboard() && GetClipboardSequenceNumber() == sequence_) {
            if (saved_->formats().isEmpty())
                clipboard->clear();
            else
                clipboard->setMimeData(saved_.release());
        }
        saved_.reset();
        offer_.clear();
    }

  private:
    Target target_;
    bool initialized_ = false;
    quint64 generation_ = 0;
    DWORD sequence_ = 0;
    ComPtr<IUIAutomation> automation_;
    ComPtr<IUIAutomationElement> field_;
    std::unique_ptr<QMimeData> saved_;
    QPointer<QMimeData> offer_;
};
} // namespace
std::unique_ptr<DesktopInput> platformInput() {
    return std::make_unique<WindowsInput>();
}
} // namespace kol
