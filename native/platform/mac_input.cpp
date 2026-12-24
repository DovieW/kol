#include "insertion.h"
#include <ApplicationServices/ApplicationServices.h>
#include <QDesktopServices>
#include <QFileInfo>
#include <QUrl>
#include <QTimer>
#include <libproc.h>
#include <type_traits>
#include <unistd.h>

namespace kol {
namespace {
template <typename T> void release(T& ref) {
    if (ref)
        CFRelease(ref);
    ref = nullptr;
}
CFTypeRef attribute(AXUIElementRef field, CFStringRef key) {
    CFTypeRef value = nullptr;
    if (field)
        AXUIElementCopyAttributeValue(field, key, &value);
    return value;
}
AXUIElementRef focused(AXUIElementRef system) {
    auto obj = attribute(system, kAXFocusedUIElementAttribute);
    if (obj && CFGetTypeID(obj) == AXUIElementGetTypeID())
        return (AXUIElementRef)obj;
    release(obj);
    return nullptr;
}
CFRange range(AXUIElementRef field) {
    CFRange result{-1, -1};
    auto selected = attribute(field, kAXSelectedTextRangeAttribute);
    if (selected && CFGetTypeID(selected) == AXValueGetTypeID())
        AXValueGetValue(static_cast<AXValueRef>(const_cast<void*>(selected)), kAXValueTypeCFRange,
                        &result);
    release(selected);
    return result;
}
class MacInput final : public DesktopInput {
  public:
    MacInput() : system_(AXUIElementCreateSystemWide()) { AXUIElementSetMessagingTimeout(system_, 0.3f); }
    ~MacInput() override {
        release(target_);
        release(system_);
    }
    void grant() override {
        // Only reached on an explicit click. Trust may have changed since the window checked.
        if (!AXIsProcessTrusted())
            QDesktopServices::openUrl(QUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility"));
        emit changed();
    }
    QJsonObject status() const override {
        return {{"backend", "macOS"}, {"ready", bool(AXIsProcessTrusted())}};
    }
    QString application() const override {
        const auto ids = applicationIds();
        return ids.isEmpty() ? QString{} : ids.last();
    }
    QStringList applicationIds() const override {
        char path[PROC_PIDPATHINFO_MAXSIZE];
        pid_t pid = 0;
        auto field = focused(system_);
        if (field)
            AXUIElementGetPid(field, &pid);
        release(field);
        if (pid <= 0 || proc_pidpath(pid, path, sizeof(path)) <= 0)
            return {};
        const auto file = QString::fromUtf8(path);
        QStringList ids{QFileInfo(file).fileName()};
        const auto index = file.lastIndexOf(".app/Contents/");
        if (index >= 0) {
            const auto app = file.left(index + 4).toUtf8();
            auto url = CFURLCreateFromFileSystemRepresentation(
                nullptr, reinterpret_cast<const UInt8*>(app.constData()), app.size(), true);
            if (url) {
                if (auto bundle = CFBundleCreate(nullptr, url)) {
                    if (auto id = CFBundleGetIdentifier(bundle))
                        ids.prepend(QString::fromCFString(id));
                    CFRelease(bundle);
                }
                CFRelease(url);
            }
        }
        return ids;
    }
    QByteArray windowId() const override {
        // Retain the frontmost normal window number, not its title or any contents.
        auto field = focused(system_);
        pid_t pid = 0;
        if (field)
            AXUIElementGetPid(field, &pid);
        release(field);
        if (pid <= 0 || pid == getpid())
            return {};
        const auto list = CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
        if (!list)
            return {};
        QByteArray id;
        for (CFIndex i = 0; i < CFArrayGetCount(list); ++i) {
            const auto row = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, i));
            int layer = -1, window = 0, owner = 0;
            auto get = [row](CFStringRef key, int& out) {
                auto n = static_cast<CFNumberRef>(CFDictionaryGetValue(row, key));
                return n && CFNumberGetValue(n, kCFNumberIntType, &out);
            };
            if (get(kCGWindowLayer, layer) && !layer && get(kCGWindowOwnerPID, owner) && owner == pid &&
                get(kCGWindowNumber, window) && window > 0) {
                id = QByteArray::number(window) + ':' + QByteArray::number(pid);
                break;
            }
        }
        CFRelease(list);
        return id;
    }
    std::function<bool()> focusCheck() const override {
        std::shared_ptr<std::remove_pointer_t<AXUIElementRef>> field(focused(system_),
                                                                     [](AXUIElementRef item) {
                                                                         if (item)
                                                                             CFRelease(item);
                                                                     });
        return [this, field] {
            auto current = focused(system_);
            bool same = current && field && CFEqual(current, field.get());
            release(current);
            return same;
        };
    }
    void mark() override {
        release(target_);
        if (!AXIsProcessTrusted())
            return;
        target_ = focused(system_);
        if (target_ && (AXUIElementGetPid(target_, &pid_) != kAXErrorSuccess || pid_ == getpid()))
            release(target_);
    }
    bool sameTarget() const override {
        if (!target_)
            return false;
        auto active = focused(system_);
        const bool same = active && CFEqual(active, target_);
        release(active);
        auto role = attribute(target_, kAXSubroleAttribute);
        const bool password = role && CFEqual(role, kAXSecureTextFieldSubrole);
        release(role);
        return same && !password;
    }
    void paste(const QString& text, bool verify) override {
        if (!sameTarget()) {
            emit pasted(false, "Focus changed. Nothing was pasted.");
            return;
        }
        const auto start = range(target_);
        Boolean writable = false;
        bool ok = false;
        if (AXUIElementIsAttributeSettable(target_, kAXSelectedTextAttribute, &writable) ==
                kAXErrorSuccess &&
            writable) {
            auto string = text.toCFString();
            ok = AXUIElementSetAttributeValue(target_, kAXSelectedTextAttribute, string) ==
                 kAXErrorSuccess;
            CFRelease(string);
        } else if (!text.contains('\n') && !text.contains('\r')) {
            // Some applications expose focus but not selected-text replacement.
            // A Unicode event is sent only to the original process.
            ok = true;
            for (qsizetype i = 0; i < text.size() && ok;) {
                auto count = qMin<qsizetype>(16, text.size() - i);
                if (text[i + count - 1].isHighSurrogate() && count > 1)
                    --count;
                ok = sameTarget() && stroke(0, text.mid(i, count));
                i += count;
            }
        }
        if (!ok) {
            emit pasted(
                false,
                "Insertion unavailable. Check macOS Accessibility permission and the destination.");
            return;
        }
        emit milestone("dispatch");
        const auto generation = ++generation_;
        QTimer::singleShot(180, this, [this, start, generation, verify, text] {
            if (generation_ != generation)
                return;
            bool confirmed = !verify;
            if (verify && start.location >= 0 && sameTarget() &&
                range(target_).location == start.location + text.size()) {
                auto inserted = CFRangeMake(start.location, text.size());
                auto param = AXValueCreate(kAXValueTypeCFRange, &inserted);
                CFTypeRef data = nullptr;
                if (AXUIElementCopyParameterizedAttributeValue(target_,
                                                               kAXStringForRangeParameterizedAttribute,
                                                               param, &data) == kAXErrorSuccess &&
                    data && CFGetTypeID(data) == CFStringGetTypeID())
                    confirmed = QString::fromCFString(static_cast<CFStringRef>(data)) == text;
                release(data);
                release(param);
            }
            if (verify && confirmed)
                emit milestone("verified");
            emit pasted(confirmed, {});
        });
    }
    void cancel() override { ++generation_; }
    bool enter() override {
        const auto modifiers = kCGEventFlagMaskCommand | kCGEventFlagMaskShift |
                               kCGEventFlagMaskAlternate | kCGEventFlagMaskControl;
        return sameTarget() &&
               !(CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState) & modifiers) &&
               stroke(36, {});
    }

  private:
    bool stroke(CGKeyCode code, const QString& text) {
        auto down = CGEventCreateKeyboardEvent(nullptr, code, true);
        auto up = CGEventCreateKeyboardEvent(nullptr, code, false);
        const bool ok = down && up;
        if (ok) {
            if (!text.isEmpty())
                CGEventKeyboardSetUnicodeString(down, text.size(), text.utf16());
            CGEventPostToPid(pid_, down);
            CGEventPostToPid(pid_, up);
        }
        release(down);
        release(up);
        return ok;
    }
    AXUIElementRef system_;
    AXUIElementRef target_ = nullptr;
    pid_t pid_ = 0;
    quint64 generation_ = 0;
};
} // namespace
std::unique_ptr<DesktopInput> platformInput() {
    return std::make_unique<MacInput>();
}
} // namespace kol
