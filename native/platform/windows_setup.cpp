#include "windows_setup.h"
#include "core/import.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSettings>
#include <QThread>
#include <cstdio>
#include <optional>
#include <windows.h>

#include <restartmanager.h>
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

bool idleRecord(DWORD pid, FILETIME creation) {
    // The legacy CLI creates a separate pipeline. Its "idle" state says
    // nothing about the running tray. Read only that tray's bounded heartbeat.
    QFile file(kolbooFolder() + "/diagnostics/state.json");
    const QFileInfo info(file);
    if (!info.isFile() || info.isSymLink() || !file.open(QIODevice::ReadOnly) || file.size() > 8192)
        return false;
    const auto state = QJsonDocument::fromJson(file.read(8192)).object();
    const auto ms = state["updated_ms"].toInteger();
    const auto age = QDateTime::currentMSecsSinceEpoch() - ms;
    const auto ticks = (quint64(creation.dwHighDateTime) << 32) | creation.dwLowDateTime;
    const auto started = qint64(ticks / 10000) - 11644473600000LL;
    return state["pid"].toInteger() == pid && state["phase"] == "idle" &&
           state["clean_shutdown"] == false && state["started_ms"].toInteger() >= started - 1000 &&
           state["started_ms"].toInteger() <= ms && age >= 0 && age <= 75000;
}
bool requestClose(DWORD pid, bool& attempted) {
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!process)
        return false;
    const auto close = qScopeGuard([&] { CloseHandle(process); });
    RM_UNIQUE_PROCESS instance{};
    instance.dwProcessId = pid;
    FILETIME exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &instance.ProcessStartTime, &exited, &kernel, &user) ||
        !idleRecord(pid, instance.ProcessStartTime))
        return false;
    DWORD session = 0;
    WCHAR key[CCH_RM_SESSION_KEY + 1]{};
    if (RmStartSession(&session, 0, key) != ERROR_SUCCESS)
        return false;
    const auto end = qScopeGuard([&] { RmEndSession(session); });
    // Request an ordinary Windows app shutdown of exactly this process.
    // No force flag, no process-name kill, no shutdown of dependent apps.
    if (RmRegisterResources(session, 0, nullptr, 1, &instance, 0, nullptr) != ERROR_SUCCESS ||
        !idleRecord(pid, instance.ProcessStartTime))
        return false;
    attempted = true;
    if (RmShutdown(session, 0, nullptr) != ERROR_SUCCESS)
        return false;
    return WaitForSingleObject(process, 3000) == WAIT_OBJECT_0;
}
} // namespace

QString closeIdleKolboo(int seconds, bool& wasRunning) {
    wasRunning = false;
    QElapsedTimer waiting;
    waiting.start();
    bool asked = false, attempted = false;
    do {
        const auto pids = kolbooPids();
        if (!pids)
            return "Cannot check whether Kolboo is running. Quit Kolboo and try again.";
        if (pids->isEmpty())
            return {};
        wasRunning = true;
        // Recheck a busy tray as it finishes recording. Ask Windows to close
        // an idle tray only once, even if the app declines that request.
        if (!attempted && pids->size() == 1 && requestClose(pids->first(), attempted))
            continue;
        if (waiting.elapsed() >= seconds * 1000)
            break;
        if (!asked) {
            std::fputs("Waiting for Kolboo. Finish any recording, then choose Quit from its tray icon. "
                       "Setup will continue automatically.\n",
                       stderr);
            asked = true;
        }
        QThread::msleep(500);
    } while (true);
    return "Kolboo is still running. Finish any recording, choose Quit in its tray menu and retry.";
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
