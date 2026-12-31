#include "windows_input.h"
#include <QFileInfo>
#include "windows_clipboard.h"
#include <QElapsedTimer>
#include <QMetaEnum>
#include <QTimer>
#include <windows.h>
#include <objbase.h>
#include <oleacc.h>
#include <uiautomation.h>
#include <wrl/client.h>

namespace kol {
bool kolForeground(qint64 libraryPid, bool reportedActive) {
    DWORD pid = 0;
    const auto window = GetForegroundWindow();
    if (!window || !GetWindowThreadProcessId(window, &pid) || !pid)
        return reportedActive;
    return pid == GetCurrentProcessId() || pid == libraryPid;
}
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
    static constexpr int readTimeoutMs = 1800;

  public:
    explicit WindowsInput(decltype(&SendInput) send) : sendInput_(send) {
        restoreTimer_.setSingleShot(true);
        restoreTimer_.setTimerType(Qt::PreciseTimer);
        connect(&restoreTimer_, &QTimer::timeout, this, &WindowsInput::restoreDeferred);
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
        deferred_.reset();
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
    std::function<bool()> spacingCheck() const override {
        // Focus events also distinguish fields sharing one browser HWND.
        // Avoid synchronous UI Automation reads on the paste/animation path.
        static quint64 focusRevision = 0;
        struct FocusEvents {
            static void CALLBACK changed(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
                ++focusRevision;
            }
            HWINEVENTHOOK hook = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, nullptr,
                                                 changed, 0, 0, WINEVENT_OUTOFCONTEXT);
            ~FocusEvents() { if (hook) UnhookWinEvent(hook); }
        };
        static FocusEvents events;
        const auto target = foreground();
        if (!events.hook || !target.window || !target.control)
            return {};
        GetAsyncKeyState(VK_RETURN);
        return [target, revision = focusRevision] {
            return revision == focusRevision && target == foreground() && !GetAsyncKeyState(VK_RETURN);
        };
    }
    void markFocused() override {
        targetCheck_ = "none";
        field_.Reset();
        target_ = {};
    }
    void mark() override {
        targetCheck_ = "none";
        target_ = foreground();
        field_.Reset();
        if (target_.window && automation_)
            automation_->GetFocusedElement(&field_);
    }
    bool sameTarget() const override {
        targetCheck_ = "window";
        if (!target_.window || target_ != foreground()) return false;
        targetCheck_ = "noField";
        if (!field_) return false;
        ComPtr<IUIAutomationElement> current;
        BOOL equal = FALSE, secret = TRUE;
        targetCheck_ = "lookup";
        if (FAILED(automation_->GetFocusedElement(&current)) || !current) return false;
        targetCheck_ = "compare";
        if (FAILED(automation_->CompareElements(current.Get(), field_.Get(), &equal))) return false;
        targetCheck_ = "field";
        if (!equal) return false;
        targetCheck_ = "passwordFlag";
        if (FAILED(current->get_CurrentIsPassword(&secret))) return false;
        targetCheck_ = secret ? "password" : "none";
        return !secret;
    }
    Failure failure() const override { return failure_; }
    QJsonObject status() const override {
        return {{"targetCheck", targetCheck_}, {"backend", "Windows"}, {"ready", true}, {"clipboardRead", read_}, {"clipboardWaitMs", elapsed_},
                {"clipboardRestorePending", deferred_ && !deferred_->kept()},
                {"clipboardOfferPending", bool(deferred_)}, {"clipboardBusyRetries", busyRetries_},
                {"lastResult", QString::fromLatin1(QMetaEnum::fromType<Failure>().valueToKey(int(failure_)))}};
    }
    bool pasteFocused(const QString& text) override {
        waitForClipboardRead = false;
        deliver(text, false, false);
        return true;
    }
    void paste(const QString& text, bool verify) override { deliver(text, verify, true); }
    void refuse(Failure reason) {
        failure_ = reason;
        // Keep an offered transcript for manual paste when input is blocked.
        // A focus or password check can still roll the offer back.
        if (swap_ && keepTranscriptOnClipboard &&
            (reason == Failure::InputBlocked || reason == Failure::ModifiersHeld))
            swap_->keep();
        cancel();
        const auto message = [reason] {
            switch (reason) {
            case Failure::DestinationChanged: return "Unable to verify a safe destination. Paste skipped.";
            case Failure::KolFocused: return "Kol has focus. Paste paused.";
            case Failure::InputBlocked: return "Paste was blocked by Windows. Check the destination.";
            case Failure::ModifiersHeld: return "Release the shortcut keys and retry paste.";
            case Failure::ClipboardBusy: return "Another app is using the clipboard. Retry paste.";
            case Failure::ClipboardChanged: return "Clipboard changed before the text was read. Choose Copy instead to paste manually.";
            case Failure::ClipboardUnsupported: return "Kol cannot restore this clipboard format. Copy plain text first or choose Copy instead.";
            case Failure::ClipboardProtected: return "Paste paused to preserve a protected clipboard item.";
            case Failure::ClipboardTooLarge: return "The clipboard is too large to preserve. Paste paused.";
            default: return "Could not preserve the clipboard. Paste paused.";
            }
        }();
        emit pasted(false, QString::fromLatin1(message));
    }
    void deliver(const QString& text, bool verify, bool requireTarget) {
        if (deferred_) {
            // A queued paste cannot replace the first offer or save its text
            // as the user's previous clipboard. Recheck focus when it runs.
            if (deferred_->current()) {
                afterRestore_ = [this, text, verify, requireTarget] { deliver(text, verify, requireTarget); };
                return;
            }
            restoreTimer_.stop();
            deferred_.reset();
        }
        failure_ = Failure::NoFailure;
        read_.clear();
        busyRetries_ = 0;
        probeRetries_ = 0;
        elapsed_ = 0;
        wait_.start();
        prepare(text, verify, requireTarget);
    }
    void prepare(const QString& text, bool verify, bool requireTarget) {
        const auto generation = generation_;
        if (kolFocused ? kolFocused() : kolForeground(0, false))
            return refuse(Failure::KolFocused);
        if (requireTarget && !sameTarget())
            return refuse(Failure::DestinationChanged);
        auto before = verify ? selection(field_.Get()) : ComPtr<IUIAutomationTextRange>{};
        auto offer = std::make_unique<ClipboardSwap>();
        const auto reason = modifiersClear()
            ? offer->offer(text, !requireTarget || waitForClipboardRead, !requireTarget)
            : Failure::ModifiersHeld;
        // Wait for key-up or a temporary clipboard lock *before* changing the
        // clipboard. Once any keystroke is sent, never replay the shortcut.
        const bool busy = reason == Failure::ClipboardBusy;
        if ((reason == Failure::ModifiersHeld && wait_.elapsed() < 500) ||
            (busy && (busyRetries_ < 2 || wait_.elapsed() < 500))) {
            if (busy)
                ++busyRetries_;
            QTimer::singleShot(20, this, [this, generation, text, verify, requireTarget] {
                if (generation == generation_)
                    prepare(text, verify, requireTarget);
            });
            return;
        }
        if (reason != Failure::NoFailure)
            return refuse(reason);
        if (generation != generation_)
            return;
        swap_ = std::move(offer);
        emit milestone("clipboard");
        const auto dispatch = [this, generation, requireTarget, text, before, verify] {
            if (!sendShortcut(requireTarget))
                return;
            if (!requireTarget || waitForClipboardRead)
                return awaitReader(generation, requireTarget);
            awaitTimedPaste(generation, text, before, verify);
        };
        if (!checkClipboardAvailability)
            return dispatch();
        // Publishing wakes clipboard listeners. Give them a turn before
        // checking access, independently of post-paste read confirmation.
        wait_.restart();
        QTimer::singleShot(35, this, [this, generation, dispatch] { sendWhenAvailable(generation, dispatch); });
    }
    void awaitTimedPaste(quint64 generation, const QString& text, const ComPtr<IUIAutomationTextRange>& before,
                         bool verify) {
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
            if (verify && confirmed)
                emit milestone("verified");
            finish(confirmed, 0);
        });
    }
    void sendWhenAvailable(quint64 generation, const std::function<void()>& dispatch) {
        if (generation != generation_ || !swap_)
            return;
        if (!swap_->current())
            return refuse(Failure::ClipboardChanged);
        // GetOpenClipboardWindow cannot detect OpenClipboard(nullptr).
        // Probe without reading or replacing the delayed text.
        if (!swap_->available()) {
            // Even if a slow event loop consumed the time budget, retry twice.
            if (probeRetries_ < 2 || wait_.elapsed() < 500) {
                ++probeRetries_;
                ++busyRetries_;
                QTimer::singleShot(15, this, [this, generation, dispatch] { sendWhenAvailable(generation, dispatch); });
                return;
            }
            // Wait until the other process releases the clipboard before
            // closing the delayed-rendering owner, even for a retained offer.
            if (keepTranscriptOnClipboard)
                swap_->keep();
            deferredDispatched_ = false;
            deferredId_.clear();
            deferred_ = std::move(swap_);
            restoreRetries_ = 0;
            restoreTimer_.start(20);
            return refuse(Failure::ClipboardBusy);
        }
        dispatch();
    }
    void awaitReader(quint64 generation, bool requireTarget) {
        wait_.restart();
        // Only auto-send waits for a reader before completing delivery.
        QTimer::singleShot(220, this, [this, generation, requireTarget] {
            if (generation != generation_ || !swap_)
                return;
            if (swap_->replaced()) {
                emit milestone("clipboardReplaced");
                cancel();
                emit pasted(true, {});
                return;
            }
            waitForRead(generation, requireTarget);
        });
    }
    bool sendShortcut(bool requireTarget) {
        if (!swap_->current()) {
            refuse(Failure::ClipboardChanged);
            return false;
        }
        if (kolFocused ? kolFocused() : kolForeground(0, false)) {
            refuse(Failure::KolFocused);
            return false;
        }
        if (!modifiersClear()) {
            refuse(Failure::ModifiersHeld);
            return false;
        }
        if (requireTarget && !sameTarget()) {
            refuse(Failure::DestinationChanged);
            return false;
        }
        if (!requireTarget || waitForClipboardRead) {
            DWORD pid = 0;
            if (const auto window = GetForegroundWindow())
                GetWindowThreadProcessId(window, &pid);
            swap_->expectRead(pid);
        }
        INPUT combo[] = {stroke(VK_CONTROL, true), stroke('V', true), stroke('V', false),
                         stroke(VK_CONTROL, false)};
        if (sendInput_(4, combo, sizeof(INPUT)) != 4) {
            sendInput_(2, combo + 2, sizeof(INPUT));
            refuse(Failure::InputBlocked);
            return false;
        }
        if (keepTranscriptOnClipboard)
            swap_->keep();
        emit milestone("dispatch");
        return true;
    }
    void waitForRead(quint64 generation, bool guardedSend) {
        if (generation != generation_ || !swap_)
            return;
        elapsed_ = wait_.elapsed();
        if (guardedSend && (!swap_->current() || !swap_->requestedByTarget())) {
            if (swap_->current() && !swap_->rendered() && elapsed_ < 1500) {
                QTimer::singleShot(20, this, [this, generation] { waitForRead(generation, true); });
                return;
            }
            // Once another process renders the offer, Windows won't tell us
            // who reads it next. Leave the text available and never replay V.
            read_ = !swap_->current() ? "changed" : swap_->rendered() ? "unknown" : "unread";
            failure_ = Failure::ClipboardUnread;
            swap_->keep();
            cancel();
            emit pasted(false, {});
            return;
        }
        if (swap_->requestedByTarget()) {
            read_ = "target";
            emit milestone("targetRead");
        } else if (swap_->current()) {
            read_ = swap_->rendered() ? "unknown" : "pending";
            deferredDispatched_ = true;
            deferredId_ = deliveryId;
            deferredClock_.start();
            emit milestone("deferred");
            deferred_ = std::move(swap_);
            restoreRetries_ = 0;
            restoreTimer_.start(qMax(0, readTimeoutMs - int(elapsed_)));
            cancel();
            emit pasted(true, {});
            return;
        }
        finish(true, 0);
    }
    void restoreDeferred() {
        bool restored = false;
        if (deferredDispatched_ && !deferred_->kept() && deferred_->current() && !deferred_->requestedByTarget()) {
            deferred_->keep();
            emit milestone("clipboardKept");
        }
        const bool waitForOwner = deferred_->kept() && deferred_->current() &&
                                  !deferred_->rendered() && !deferred_->available();
        const auto result = waitForOwner ? Failure::ClipboardBusy : deferred_->restore(&restored);
        if (result == Failure::ClipboardBusy && restoreRetries_++ < 20) {
            restoreTimer_.start(20);
            return;
        }
        if (result != Failure::NoFailure)
            failure_ = deferred_->kept() ? Failure::ClipboardBusy : Failure::ClipboardRestore;
        deferred_.reset();
        if (restored && !deferredId_.isEmpty())
            emit deferredRestored(deferredId_, deferredClock_.nsecsElapsed() / 1e6);
        deferredId_.clear();
        if (auto next = std::exchange(afterRestore_, {}))
            next();
    }
    void finish(bool confirmed, int retries) {
        if (!retries && !swap_->kept())
            emit milestone("restore");
        bool restored = false;
        const auto result = swap_->restore(&restored);
        if (result == Failure::ClipboardBusy && retries < 20) {
            QTimer::singleShot(20, this, [this, generation = generation_, confirmed, retries] {
                if (generation == generation_)
                    finish(confirmed, retries + 1);
            });
            return;
        }
        if (result != Failure::NoFailure)
            failure_ = Failure::ClipboardRestore;
        const bool unchanged = swap_->kept() ? swap_->current() : restored;
        if (read_ == "target" && waitForClipboardRead && !unchanged && result == Failure::NoFailure) {
            read_ = "changed";
            failure_ = Failure::ClipboardUnread;
            confirmed = false;
        }
        if (restored)
            emit milestone("restored");
        cancel();
        emit pasted(confirmed, {});
    }
    bool enter() override {
        if (!modifiersClear()) {
            failure_ = Failure::ModifiersHeld;
            return false;
        }
        if (!sameTarget()) {
            failure_ = Failure::DestinationChanged;
            return false;
        }
        failure_ = Failure::NoFailure;
        INPUT send[] = {stroke(VK_RETURN, true), stroke(VK_RETURN, false)};
        emit milestone("enter");
        if (sendInput_(2, send, sizeof(INPUT)) == 2) {
            emit milestone("entered");
            return true;
        }
        failure_ = Failure::InputBlocked;
        sendInput_(1, send + 1, sizeof(INPUT));
        return false;
    }
    void cancel() override {
        ++generation_;
        afterRestore_ = {};
        swap_.reset();
    }

  private:
    decltype(&SendInput) sendInput_;
    Failure failure_ = Failure::Unknown;
    QElapsedTimer wait_, deferredClock_;
    QString deferredId_;
    bool deferredDispatched_ = false;
    qint64 elapsed_ = 0;
    int busyRetries_ = 0, probeRetries_ = 0;
    QString read_;
    std::unique_ptr<ClipboardSwap> swap_;
    std::unique_ptr<ClipboardSwap> deferred_;
    QTimer restoreTimer_;
    int restoreRetries_ = 0;
    std::function<void()> afterRestore_;
    mutable QString targetCheck_ = "none";
    Target target_;
    bool initialized_ = false;
    quint64 generation_ = 0;
    ComPtr<IUIAutomation> automation_;
    ComPtr<IUIAutomationElement> field_;
};
} // namespace
std::unique_ptr<DesktopInput> windowsInput(decltype(&SendInput) send) {
    return std::make_unique<WindowsInput>(send);
}
std::unique_ptr<DesktopInput> platformInput() {
    return windowsInput(&SendInput);
}
} // namespace kol
