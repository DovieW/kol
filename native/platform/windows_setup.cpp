#include "windows_setup.h"
#include <QByteArray>
#include <QFileInfo>
#include <QList>
#include <QScopeGuard>
#include <QSettings>
#include <optional>
#include <string>
#include <windows.h>
#include <tlhelp32.h>

namespace kol {
namespace {
// Kolboo's Tauri startup plugin uses precisely this per-user Run value.
// Do not touch unrelated shortcuts, services, scheduled tasks or other sessions.
const auto runKey =
    QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
const auto app = QStringLiteral("Kolboo");
const auto executable = QStringLiteral("kolboo.exe");
std::optional<QList<DWORD>> kolbooPids() {
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session))
        return {};
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return {};
    const auto close = qScopeGuard([&] { CloseHandle(snapshot); });
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    QList<DWORD> found;
    if (!Process32FirstW(snapshot, &entry))
        return {};
    do {
        if (executable.compare(QString::fromWCharArray(entry.szExeFile), Qt::CaseInsensitive))
            continue;
        DWORD other = 0;
        if (!ProcessIdToSessionId(entry.th32ProcessID, &other))
            return {};
        if (session == other)
            found.append(entry.th32ProcessID);
    } while (Process32NextW(snapshot, &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES)
        return {};
    return found;
}

QByteArray userSid(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token))
        return {};
    const auto close = qScopeGuard([&] { CloseHandle(token); });
    alignas(TOKEN_USER) unsigned char buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD size = 0;
    if (!GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size))
        return {};
    const auto sid = reinterpret_cast<const TOKEN_USER*>(buffer)->User.Sid;
    return QByteArray(static_cast<const char*>(sid), GetLengthSid(sid));
}

bool terminateKolboo(DWORD pid, DWORD session, const QByteArray& owner, DWORD timeoutMs) {
    const auto process =
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid);
    if (!process)
        return GetLastError() == ERROR_INVALID_PARAMETER; // Already exited.
    const auto close = qScopeGuard([&] { CloseHandle(process); });

    // A snapshot PID can be reused. Verify the target on the handle we terminate.
    DWORD actualSession = 0;
    std::wstring path(32768, L'\0');
    DWORD length = DWORD(path.size());
    if (!ProcessIdToSessionId(pid, &actualSession) || actualSession != session ||
        !QueryFullProcessImageNameW(process, 0, path.data(), &length) ||
        QFileInfo(QString::fromWCharArray(path.data(), int(length))).fileName().compare(
            executable, Qt::CaseInsensitive) ||
        userSid(process) != owner)
        return WaitForSingleObject(process, 0) == WAIT_OBJECT_0;

    if (!TerminateProcess(process, 1))
        return WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
    // Termination is asynchronous. Confirm exit before reading migration files.
    return WaitForSingleObject(process, timeoutMs) == WAIT_OBJECT_0;
}
} // namespace

QString forceStopKolboo(int seconds, bool& wasRunning) {
    const auto pids = kolbooPids();
    wasRunning = pids && !pids->isEmpty();
    if (!pids)
        return "Cannot check whether Kolboo is running. Quit Kolboo and try again.";
    if (!wasRunning)
        return {};
    DWORD session = 0;
    const auto owner = userSid(GetCurrentProcess());
    if (owner.isEmpty() || !ProcessIdToSessionId(GetCurrentProcessId(), &session))
        return "Cannot verify the Windows account and session for Kolboo.";
    for (const auto pid : *pids) {
        if (!terminateKolboo(pid, session, owner, DWORD(seconds ? seconds : 5) * 1000))
            return "Could not force-stop Kolboo. Quit Kolboo and try again.";
    }
    const auto remaining = kolbooPids();
    if (!remaining || !remaining->isEmpty())
        return "Cannot confirm Kolboo stopped. Quit Kolboo and try again.";
    return {};
}

QString disableKolbooLogin() {
    const auto pids = kolbooPids();
    if (!pids || !pids->isEmpty())
        return "Kolboo may have restarted. Quit it and run setup again.";
    QSettings startup(runKey, QSettings::NativeFormat);
    const auto error = "Cannot verify Kolboo's sign-in entry. Check Windows Startup Apps.";
    if (startup.contains(app)) {
        auto path = startup.value(app).toString().trimmed();
        if (path.startsWith('"') && path.endsWith('"'))
            path = path.mid(1, path.size() - 2);
        if (QFileInfo(path).fileName().compare(executable, Qt::CaseInsensitive))
            return "An unrecognized program owns the Kolboo sign-in entry. It was left unchanged.";
        startup.remove(app);
        startup.sync();
    }
    QSettings verify(runKey, QSettings::NativeFormat);
    if (startup.status() != QSettings::NoError || verify.contains(app) ||
        verify.status() != QSettings::NoError)
        return error;
    return {};
}
} // namespace kol
