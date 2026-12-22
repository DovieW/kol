#pragma once
#include "insertion.h"
#include <QScopeGuard>
#include <windows.h>
#include <ole2.h>
#include <cstring>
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
    HWND owner_ = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    DWORD sequence_ = 0;
    bool active_ = false;
    std::vector<Format> formats_;

    Failure save() {
        formats_.clear();
        std::vector<UINT> ids;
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
                // These are OLE bookkeeping for an owner, not transferable data.
                if (!lstrcmpiW(name, L"DataObject") || !lstrcmpiW(name, L"Ole Private Data"))
                    continue;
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
        if (formats_.empty() && CountClipboardFormats() > 0)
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
    ClipboardSwap() = default;
    ClipboardSwap(const ClipboardSwap&) = delete;
    ClipboardSwap& operator=(const ClipboardSwap&) = delete;
    ~ClipboardSwap() {
        restore();
        if (owner_)
            DestroyWindow(owner_);
    }
    Failure offer(const QString& text) {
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
        if (const auto reason = save(); reason != Failure::NoFailure)
            return reason;
        if (!EmptyClipboard())
            return Failure::ClipboardWrite;
        if (!unicode.publish()) {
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
    bool current() const {
        return active_ && GetClipboardOwner() == owner_ && GetClipboardSequenceNumber() == sequence_;
    }
    Failure restore() {
        if (!active_)
            return Failure::NoFailure;
        if (!OpenClipboard(owner_))
            return Failure::ClipboardBusy;
        const auto close = qScopeGuard([] { CloseClipboard(); });
        const bool replace = current();
        active_ = false;
        if (replace && (!EmptyClipboard() || !publishSaved()))
            return Failure::ClipboardRestore;
        return Failure::NoFailure;
    }
};
} // namespace kol
