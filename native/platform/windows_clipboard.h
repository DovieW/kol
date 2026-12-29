#pragma once
#include "insertion.h"
#include <QScopeGuard>
#include <windows.h>
#include <ole2.h>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

namespace kol {
// Keep the lock from the first read through the replacement. Enumerating Qt
// MIME aliases loses native formats and can turn a bitmap into a null QByteArray.
// A delayed-rendering owner may also change the sequence number on the first read.
class ClipboardSwap final {
    using Failure = DesktopInput::Failure;
    struct Format {
        UINT id;
        HANDLE data;
        Format(UINT format, HANDLE value) : id(format), data(value) {}
        Format(Format&& other) noexcept : id(other.id), data(std::exchange(other.data, nullptr)) {}
        ~Format() {
            if (!data)
                return;
            if (id == CF_ENHMETAFILE)
                DeleteEnhMetaFile(static_cast<HENHMETAFILE>(data));
            else if (id == CF_PALETTE)
                DeleteObject(data);
            else
                GlobalFree(data);
        }
        bool publish() {
            if (!SetClipboardData(id, data))
                return false;
            data = nullptr; // ownership passed to the system
            return true;
        }
    };
    HWND owner_ = nullptr;
    DWORD sequence_ = 0;
    bool active_ = false, replaced_ = false, kept_ = false;
    std::vector<Format> formats_;
    // Ordinary Ctrl+V is asynchronous. Windows asks this message-only owner
    // for CF_UNICODETEXT on the first read. A clipboard manager can also
    // request it, so only a read by the destination shortens the grace period.
    std::optional<Format> pending_;
    DWORD destination_ = 0;
    bool rendered_ = false, requestedByTarget_ = false;

    static LRESULT CALLBACK receive(HWND window, UINT message, WPARAM key, LPARAM data) {
        if (message == WM_NCCREATE)
            SetWindowLongPtrW(window, GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(data)->lpCreateParams));
        auto* self = reinterpret_cast<ClipboardSwap*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self)
            return DefWindowProcW(window, message, key, data);
        if (message == WM_RENDERFORMAT && key == CF_UNICODETEXT && self->pending_) {
            // The reader holds the clipboard open for this message.
            DWORD pid = 0;
            if (const HWND reader = GetOpenClipboardWindow())
                GetWindowThreadProcessId(reader, &pid);
            if (self->pending_->publish()) {
                self->rendered_ = true;
                self->requestedByTarget_ = pid && pid == self->destination_;
                self->pending_.reset();
            }
            return 0;
        }
        if (message == WM_RENDERALLFORMATS && self->pending_ && OpenClipboard(window)) {
            if (GetClipboardOwner() == window)
                self->pending_->publish();
            CloseClipboard();
            return 0;
        }
        if (message == WM_DESTROYCLIPBOARD) {
            self->active_ = false;
            self->pending_.reset();
        }
        return DefWindowProcW(window, message, key, data);
    }

    Failure save() {
        formats_.clear();
        std::vector<UINT> ids;
        int ownerFormats = 0;
        for (UINT id = 0;;) {
            SetLastError(ERROR_SUCCESS);
            id = EnumClipboardFormats(id);
            if (!id) {
                if (GetLastError() != ERROR_SUCCESS)
                    return Failure::ClipboardRead;
                break;
            }
            if (ids.size() >= 256)
                return Failure::ClipboardTooLarge;
            if (id == CF_OWNERDISPLAY || (id >= CF_PRIVATEFIRST && id <= CF_GDIOBJLAST) ||
                (id >= CF_DSPTEXT && id <= CF_DSPENHMETAFILE))
                return Failure::ClipboardUnsupported;
            if (id >= 0xc000) {
                wchar_t name[256]{};
                if (!GetClipboardFormatNameW(id, name, 256))
                    return Failure::ClipboardRead;
                if (lstrcmpiW(name, L"ExcludeClipboardContentFromMonitorProcessing") == 0)
                    return Failure::ClipboardProtected;
                // Clearing via OLE can leave just these owner records. There is
                // no payload to duplicate or restore on that empty clipboard.
                if (!lstrcmpiW(name, L"DataObject") || !lstrcmpiW(name, L"Ole Private Data")) {
                    ++ownerFormats;
                    continue;
                }
                if (!lstrcmpiW(name, L"FileContents"))
                    return Failure::ClipboardUnsupported; // virtual files need their original owner
            }
            ids.push_back(id);
        }
        size_t remaining = 256 * 1024 * 1024;
        bool bitmap = false, metafile = false;
        for (auto id : ids) {
            // Windows synthesizes the other representations on request. Store
            // a single device-independent copy, even for a full 4K screenshot.
            if (id == CF_BITMAP || id == CF_DIB || id == CF_DIBV5) {
                if (std::exchange(bitmap, true))
                    continue;
                if (id == CF_BITMAP)
                    id = CF_DIB;
            }
            if (id == CF_METAFILEPICT || id == CF_ENHMETAFILE) {
                if (std::exchange(metafile, true))
                    continue;
                id = CF_ENHMETAFILE;
            }
            const auto data = GetClipboardData(id);
            if (!data)
                return Failure::ClipboardRead;
            if (id == CF_ENHMETAFILE) {
                formats_.emplace_back(id, CopyEnhMetaFileW(static_cast<HENHMETAFILE>(data), nullptr));
            } else {
                if (id != CF_PALETTE) {
                    const auto size = GlobalSize(data);
                    if (size > remaining)
                        return Failure::ClipboardTooLarge;
                    remaining -= size;
                }
                formats_.emplace_back(id, OleDuplicateData(data, static_cast<CLIPFORMAT>(id), GMEM_MOVEABLE));
            }
            if (!formats_.back().data)
                return Failure::ClipboardRead;
        }
        if (formats_.empty() && CountClipboardFormats() > ownerFormats)
            return Failure::ClipboardUnsupported;
        return Failure::NoFailure;
    }
    bool publishSaved() {
        bool restored = true;
        for (auto& format : formats_)
            if (!format.publish())
                restored = false;
        formats_.clear();
        return restored;
    }

  public:
    ClipboardSwap() {
        static const ATOM atom = [] {
            WNDCLASSW wc{};
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpfnWndProc = receive;
            wc.lpszClassName = L"Kol.ClipboardSwap";
            return RegisterClassW(&wc);
        }();
        if (atom)
            owner_ = CreateWindowExW(0, L"Kol.ClipboardSwap", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                     GetModuleHandleW(nullptr), this);
    }
    ClipboardSwap(const ClipboardSwap&) = delete;
    ClipboardSwap& operator=(const ClipboardSwap&) = delete;
    ~ClipboardSwap() {
        restore();
        if (owner_)
            DestroyWindow(owner_);
    }
    Failure offer(const QString& text, bool delayed, bool allowReplacement) {
        if (!owner_ || active_)
            return Failure::ClipboardWrite;
        const auto bytes = size_t(text.size() + 1) * sizeof(wchar_t);
        Format unicode(CF_UNICODETEXT, GlobalAlloc(GMEM_MOVEABLE, bytes));
        auto* dest = unicode.data ? GlobalLock(unicode.data) : nullptr;
        if (!dest)
            return Failure::ClipboardWrite;
        std::memcpy(dest, text.utf16(), bytes);
        GlobalUnlock(unicode.data);
        if (!OpenClipboard(owner_))
            return Failure::ClipboardBusy;
        auto close = qScopeGuard([] { CloseClipboard(); });
        // Ordinary paste can replace an owner-only item. Never override a
        // protected marker, even when another format would fail save() first.
        const auto reason = save();
        if (reason == Failure::ClipboardUnsupported && allowReplacement) {
            const auto excluded = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
            if (!excluded || IsClipboardFormatAvailable(excluded))
                return Failure::ClipboardProtected;
            formats_.clear();
            replaced_ = true;
            delayed = false;
        } else if (reason != Failure::NoFailure) {
            return reason;
        }
        if (!EmptyClipboard())
            return Failure::ClipboardWrite;
        if (delayed) {
            pending_.emplace(std::move(unicode));
            SetClipboardData(CF_UNICODETEXT, nullptr);
        }
        if (delayed ? !IsClipboardFormatAvailable(CF_UNICODETEXT) : !unicode.publish()) {
            pending_.reset();
            publishSaved();
            return Failure::ClipboardWrite;
        }
        // Windows can add synthesized text formats and advance the sequence
        // number as it closes the clipboard. Take the stamp after that work.
        CloseClipboard();
        close.dismiss();
        sequence_ = GetClipboardSequenceNumber();
        active_ = true;
        return Failure::NoFailure;
    }
    void expectRead(DWORD pid) { destination_ = pid; }
    bool available() const {
        // Use the offer's private HWND even when a competing reader has no HWND.
        if (!OpenClipboard(owner_))
            return false;
        CloseClipboard();
        return true;
    }
    bool replaced() const { return replaced_; }
    bool rendered() const { return rendered_; }
    bool requestedByTarget() const { return requestedByTarget_; }
    bool current() const {
        // Rendering advances the sequence number. This private HWND is unique
        // to one offer and loses ownership on a subsequent user copy.
        return active_ && GetClipboardOwner() == owner_ &&
               (rendered_ || GetClipboardSequenceNumber() == sequence_);
    }
    // Keep ownership checks alive while a slow reader or queued paste waits.
    // WM_RENDERALLFORMATS publishes any outstanding text when the owner closes.
    void keep() {
        kept_ = true;
        formats_.clear();
    }
    bool kept() const { return kept_; }
    Failure restore(bool* restored = nullptr) {
        if (!active_ || replaced_ || kept_)
            return Failure::NoFailure;
        if (!OpenClipboard(owner_))
            return Failure::ClipboardBusy;
        const auto close = qScopeGuard([] { CloseClipboard(); });
        const bool replace = current();
        active_ = false;
        if (replace && (!EmptyClipboard() || !publishSaved()))
            return Failure::ClipboardRestore;
        if (restored)
            *restored = replace;
        return Failure::NoFailure;
    }
};
} // namespace kol
