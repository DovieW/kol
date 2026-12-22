#pragma once
#include <qt_windows.h>

namespace kol {
// Windows takes a top-level window's context from the creating thread.
// A shell or hotkey callback can temporarily be running in another context
// even when both executables have a PerMonitorV2 application manifest.
class PerMonitorScope final {
    DPI_AWARENESS_CONTEXT previous_ = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  public:
    PerMonitorScope() = default;
    PerMonitorScope(const PerMonitorScope&) = delete;
    PerMonitorScope& operator=(const PerMonitorScope&) = delete;
    ~PerMonitorScope() {
        if (previous_)
            SetThreadDpiAwarenessContext(previous_);
    }
};
} // namespace kol
