// Only inspect the client area of the spawned, synthetic Kol library. Don't
// activate, resize or invalidate the window. All three could hide a missed paint.
#include <cstdio>
#include <cstdlib>
#include <windows.h>

namespace {
struct Client {
    DWORD pid;
    HWND window = nullptr;
};

BOOL CALLBACK findClient(HWND window, LPARAM data) {
    auto& client = *reinterpret_cast<Client*>(data);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    wchar_t title[32]{};
    if (pid == client.pid && IsWindowVisible(window) && !IsIconic(window) &&
        GetWindowTextW(window, title, 32) && lstrcmpW(title, L"Kol") == 0) {
        client.window = window;
        return FALSE;
    }
    return TRUE;
}

bool painted(HWND window) {
    RECT area{};
    if (!GetClientRect(window, &area) || area.right < 300 || area.bottom < 200)
        return false;
    auto dc = GetDC(window);
    if (!dc)
        return false;
    // The software Qt Quick backend paints opaque surfaces. Sample inside
    // the window, looking for both text and backgrounds in either theme.
    int low = 765, high = 0;
    for (int y = 12; y < area.bottom; y += 29) {
        for (int x = 14; x < area.right; x += 31) {
            auto color = GetPixel(dc, x, y);
            if (color == CLR_INVALID)
                continue;
            const int sum = GetRValue(color) + GetGValue(color) + GetBValue(color);
            if (sum < low)
                low = sum;
            if (sum > high)
                high = sum;
        }
    }
    ReleaseDC(window, dc);
    return high - low > 120;
}
} // namespace

int main(int argc, char** argv) {
    Client client{argc == 2 ? std::strtoul(argv[1], nullptr, 10) : 0};
    if (!client.pid)
        return 2;
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto start = GetTickCount64();
    do {
        EnumWindows(findClient, reinterpret_cast<LPARAM>(&client));
        if (client.window && painted(client.window)) {
            const auto context = GetWindowDpiAwarenessContext(client.window);
            const auto dpi = GetDpiForWindow(client.window);
            if (!AreDpiAwarenessContextsEqual(context, DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
                std::fprintf(stderr, "Installed library inherited compatibility scaling (%u DPI)\n", dpi);
                return 1;
            }
            std::printf("Installed Kol library painted on first open (PerMonitorV2, %u DPI)\n", dpi);
            return 0;
        }
        Sleep(100);
    } while (GetTickCount64() - start < 5000);
    std::fputs(client.window ? "Installed library stayed blank\n" : "No visible Kol library\n", stderr);
    return 1;
}
