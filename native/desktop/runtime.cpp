#include "runtime.h"
#include "core/settings.h"
#include "providers/failure.h"
#include "platform/insertion.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaEnum>
#include <QRegularExpression>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <QWinEventNotifier>
#endif

namespace kol {
QString sibling(const QString& name) {
    auto path = QCoreApplication::applicationDirPath() + "/" + name;
#ifdef Q_OS_WIN
    path += ".exe";
#endif
    return path;
}
QString workbenchPath() {
    // Never search PATH or the working directory for an optional executable.
#ifdef Q_OS_MACOS
    const QString path = "/Library/Application Support/Kol/Workbench/transcribe";
#elif defined(Q_OS_WIN)
    const auto path = sibling("workbench/transcribe");
#else
    const auto path = sibling("transcribe");
#endif
    const QFileInfo file(path);
    return file.isFile() && file.isExecutable() && !file.isSymLink() ? path : QString{};
}
QString gitBashPath() {
#ifdef Q_OS_WIN
    QStringList roots;
    for (const auto* hive : {"HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE"}) {
        QSettings git(QString(hive) + "/SOFTWARE/GitForWindows", QSettings::NativeFormat);
        const auto dir = git.value("InstallPath").toString();
        if (!dir.isEmpty())
            roots << dir;
    }
    roots << qEnvironmentVariable("ProgramFiles") + "/Git"
          << qEnvironmentVariable("LOCALAPPDATA") + "/Programs/Git";
    const auto git = QStandardPaths::findExecutable("git.exe");
    if (!git.isEmpty())
        roots << QFileInfo(git).absolutePath() + "/..";
    for (const auto& root : roots) {
        const QFileInfo launcher(root + "/git-bash.exe");
        if (launcher.isFile() && launcher.isAbsolute() && QFileInfo(root + "/usr/bin/bash.exe").isFile())
            return launcher.canonicalFilePath();
    }
#endif
    return {};
}
namespace {
void prepareLaunch(QProcess& child, const QString& program, const QStringList& arguments,
                   const QString& bash) {
    child.setProgram(bash.isEmpty() ? program : bash);
    // Pass paths as positional arguments, never as shell code. The Git for
    // Windows launcher sets up the same environment as the sign-in entry.
    child.setArguments(bash.isEmpty() ? arguments :
        QStringList{"--hide", "--no-needs-console", "--command=usr\\bin\\bash.exe", "--login",
                    "-c", "exec \"$@\"", "kol", QDir::fromNativeSeparators(program)} + arguments);
#ifdef Q_OS_WIN
    // Redirection alone still inherits the CLI's pipe handles on Windows.
    // PowerShell would then wait for the tray to exit to finish reading JSON.
    child.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->inheritHandles = false;
        args->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
        args->flags |= CREATE_NO_WINDOW;
    });
#else
    child.setStandardInputFile(QProcess::nullDevice());
    child.setStandardOutputFile(QProcess::nullDevice());
    child.setStandardErrorFile(QProcess::nullDevice());
#endif
}
} // namespace
bool launchDesktop(const QString& program, const QStringList& arguments, qint64* pid,
                   const QString& bash, const QString& launchId) {
    QProcess child;
    prepareLaunch(child, program, arguments, bash);
    if (!launchId.isEmpty()) {
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("KOL_SETUP_LAUNCH", launchId);
        child.setProcessEnvironment(env);
    }
    return child.startDetached(pid);
}
void stripCredentials(QProcess& child) {
    auto env = QProcessEnvironment::systemEnvironment();
    if (env.value("QT_MEDIA_BACKEND") == "fallback")
        env.remove("QT_MEDIA_BACKEND");
    for (const auto& key : env.keys())
        if ((key.startsWith("KOL_WORK_") || key.startsWith("KOL_CUSTOM_")) && key.endsWith("_KEY"))
            env.remove(key);
    for (const auto* key : {"OPENAI_API_KEY", "GROQ_API_KEY", "FIREWORKS_API_KEY", "AZURE_SPEECH_KEY",
                            "AZURE_SPEECH_ENDPOINT"})
        env.remove(key);
    child.setProcessEnvironment(env);
}
#ifdef Q_OS_WIN
namespace {
const QString runKey = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
QString loginCommand(bool showWindow) {
    return "\"" + QDir::toNativeSeparators(sibling("kol-desktop")) + "\" desktop" + (showWindow ? "" : " --tray");
}
const QString gitArgs = QStringLiteral(R"( --hide --no-needs-console --command=usr\bin\bash.exe --login -c "exec \"$@\"" kol )");
bool ourGitCommand(const QString& entry) {
    const auto split = entry.indexOf('"', 1);
    return entry.startsWith('"') && split > 1 &&
           entry.left(split).endsWith("\\git-bash.exe", Qt::CaseInsensitive) &&
           (!entry.mid(split + 1).compare(gitArgs + loginCommand(false), Qt::CaseInsensitive) ||
            !entry.mid(split + 1).compare(gitArgs + loginCommand(true), Qt::CaseInsensitive));
}
} // namespace

QString migrateGitLogin() {
    QSettings startup(runKey, QSettings::NativeFormat);
    if (startup.value("Kol").toString().compare(loginCommand(false) + " --git-bash", Qt::CaseInsensitive))
        return {}; // Do not add a missing sign-in entry or replace an unrelated one.
    return loginItem(true, "gitbash", false);
}

void launchUpdateCheck(const QString& method, const QString& script, QObject* owner,
                       std::function<void(QString)> report, const QString& option) {
    const bool viaGit = method == "gitbash";
    const auto bash = viaGit ? gitBashPath() : QString{};
    if (viaGit && bash.isEmpty())
        return report(missingGit);
    const auto problem = viaGit ?
        QStringLiteral("Update deferred. Check your connection, Git Bash and Windows PowerShell permissions.") :
        QStringLiteral("Update deferred. Check your connection and Windows PowerShell permissions.");
    wchar_t system[MAX_PATH];
    const auto length = GetSystemDirectoryW(system, MAX_PATH);
    if (!length || length >= MAX_PATH || !QFileInfo(script).isFile())
        return report(problem);
    QProcess child;
    // Run the installed file under normal policy. Do not evaluate fetched code.
    const auto powershell = QString::fromWCharArray(system) + "/WindowsPowerShell/v1.0/powershell.exe";
    QStringList args{"-NoLogo", "-NoProfile", "-NonInteractive", "-File",
                     QDir::toNativeSeparators(script), "-AutoUpdatePid",
                     QString::number(QCoreApplication::applicationPid())};
    if (option=="rollback") args << "-Rollback";
    if (option=="preview") args << "-Preview";
    prepareLaunch(child,powershell,args,bash);
    stripCredentials(child);
    child.setWorkingDirectory(QDir::tempPath());
    qint64 pid = 0;
    if (!child.startDetached(&pid))
        return report(problem);
    // Observing a detached helper via its process handle never kills it when
    // the running tray accepts an update and exits.
    HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!process)
        return report(problem);
    auto* watcher = new QWinEventNotifier(process, owner);
    QObject::connect(watcher, &QObject::destroyed, [process] { CloseHandle(process); });
    QObject::connect(watcher, &QWinEventNotifier::activated, watcher, [=](HANDLE handle) {
        watcher->setEnabled(false);
        watcher->deleteLater();
        DWORD exitCode = 0;
        if (!GetExitCodeProcess(handle, &exitCode) || exitCode != 0)
            return report(problem);
        report({});
    });
}
#endif
QString loginItem(bool enable, const QString& method, bool showWindow) {
    Q_UNUSED(method)
    const auto error = "Could not change Start at Login.";
#ifdef Q_OS_WIN
    QSettings startup(runKey, QSettings::NativeFormat);
    const auto direct = loginCommand(showWindow);
    const auto old = startup.value("Kol").toString();
    if (!old.isEmpty() && old.compare(loginCommand(true), Qt::CaseInsensitive) &&
        old.compare(loginCommand(false), Qt::CaseInsensitive) &&
        old.compare(loginCommand(false) + " --git-bash", Qt::CaseInsensitive) && !ourGitCommand(old))
        return "Another program owns the Kol sign-in entry. Check Windows startup settings.";
    if (enable) {
        QString command = direct;
        if (method == "gitbash") {
            const auto launcher = gitBashPath();
            if (launcher.isEmpty())
                return missingGit;
            command = "\"" + QDir::toNativeSeparators(launcher) + "\"" + gitArgs + direct;
        }
        if (command.size() > 260)
            return "The sign-in command is too long. Use a shorter installation path.";
        startup.setValue("Kol", command);
    } else {
        startup.remove("Kol");
    }
    startup.sync();
    if (startup.status() != QSettings::NoError)
        return error;
#else
    const auto executable = QCoreApplication::applicationFilePath();
#ifdef Q_OS_MACOS
    const auto dir = QDir::homePath() + "/Library/LaunchAgents";
    const auto path = dir + "/app.kol.dictation.plist";
    const auto body = QString(R"(<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>Label</key><string>app.kol.dictation</string>
<key>ProgramArguments</key><array><string>%1</string><string>desktop</string>%2</array>
<key>RunAtLoad</key><true/></dict></plist>)")
                          .arg(executable.toHtmlEscaped(), showWindow ? "" : "<string>--tray</string>");
#else
    const auto dir =
        QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/autostart";
    const auto path = dir + "/app.kol.dictation.desktop";
    auto binary = qEnvironmentVariable("APPIMAGE", executable);
    if (binary.contains('\n') || binary.contains('"') || binary.contains('\r') || binary.contains('$') ||
        binary.contains('\\') || binary.contains(QChar(96)))
        return error;
    binary.replace("%", "%%");
    const auto body =
        QString(
            "[Desktop Entry]\nType=Application\nName=Kol\nExec=\"%1\" desktop%2\nTerminal=false\n")
            .arg(binary, showWindow ? "" : " --tray");
#endif
    if (QFileInfo(path).isSymLink())
        return error;
    if (!enable) {
        if (QFileInfo::exists(path) && !QFile::remove(path))
            return error;
        return {};
    }
    QSaveFile file(path);
    const auto data = body.toUtf8();
    if (!QDir().mkpath(dir) || !file.open(QIODevice::WriteOnly) || file.write(data) != data.size() ||
        !file.commit())
        return error;
#endif
    return {};
}
Events::Events(const QString& root) : path_(root + "/events.log"), session_(newId().left(8)) {
}
// Only the resident holding session.lock owns this marker. A missing clean
// exit can also mean a reboot or power loss, so never label it a proven crash.
void Events::beginSession(const QString& provider) {
    marker_ = QFileInfo(path_).dir().filePath("resident.session");
    QFile last(marker_);
    if (QFileInfo(last).isSymLink()) { marker_.clear(); return; }
    if (!provider.isEmpty() && last.open(QIODevice::ReadOnly)) {
        const auto fields = last.read(256).split('\n');
        if (fields.size() == 3 && fields[1] == provider.toUtf8()) {
            if (fields[2] == "starting") append(Code::StartupFailed, 0);
            if (fields[2] == "ready") append(Code::UnexpectedExit);
        }
        last.close();
    }
    provider_ = provider;
    if (provider.isEmpty()) { endSession(); return; }
    QSaveFile file(marker_);
    const auto data = QByteArray::number(QCoreApplication::applicationPid()) + '\n' + provider.toUtf8() + "\nstarting";
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) file.commit();
}
void Events::sessionReady() {
    if (marker_.isEmpty()) return;
    QSaveFile file(marker_);
    const auto data = QByteArray::number(QCoreApplication::applicationPid()) + '\n' + provider_.toUtf8() + "\nready";
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) file.commit();
}
void Events::endSession() {
    if (!marker_.isEmpty()) QFile::remove(marker_);
    marker_.clear();
}
// The same allowlist applies to live events and rotated files read back from disk.
static QString safeContext(const QString& context) {
    static const QRegularExpression format(QStringLiteral(
        "^(?:(?:(?:Ctrl|Alt|Shift|Meta)[+]){0,4}(?:F[1-9]|F[12][0-9]|F3[0-5]|[A-Z0-9]|Right|Left|Up|Down|Space|Return|Enter|Tab|Insert|Delete|End|Home|Backspace)|custom|overlay|app)"
        "/(?:send|ruleStop|reverseRule|stop|hold|toggle|pasteLast|other)/(?:paste|send|ruleSend|copy)"
        "/(?:focusOn|focusOff)/(?:first|retry)/(?:prepare|clipboard|dispatch|enter|entered)"
        "/(?:none|window|noField|lookup|compare|field|passwordFlag|password|context)$"));
    if (context.isEmpty()) return {};
    if (context.size() <= 100 && format.match(context).hasMatch()) return context;
    // Uncommon bindings (punctuation or a non-Latin key) retain the action.
    const auto generic = QStringLiteral("custom/") + context.section('/', 1);
    return generic.size() <= 100 && format.match(generic).hasMatch() ? generic : QString{};
}
static QJsonObject errorEvent(Events::Code code, qint64 metric, qint64 time, const QString& context) {
    using Code = Events::Code;
    const char* reason = nullptr;
    switch (code) {
    case Code::CleanupFailed:
    case Code::TranscriptionFailed:
        reason = QMetaEnum::fromType<ProviderFailure>().valueToKey(int(metric));
        if (!reason) reason = "Other";
        break;
    case Code::PasteRefused:
    case Code::PasteBlocked:
    case Code::EnterUnconfirmed:
    case Code::CopyFailed:
        reason = QMetaEnum::fromType<DesktopInput::Failure>().valueToKey(int(metric));
        break;
    case Code::ScreenshotFailed:
    case Code::ShortcutFailed:
    case Code::CaptureFailed:
    case Code::ClipboardRestoreFailed:
    case Code::StartupFailed:
        reason = metric == 1 ? "Library" : metric == 2 ? "Session" : "Interrupted";
        break;
    case Code::UnexpectedExit:
    case Code::WindowCrashed:
    case Code::WindowFailed:
    case Code::Problem:
        break;
    default:
        return {};
    }
    QJsonObject event{{"timestamp", time}, {"event", QString::fromLatin1(QMetaEnum::fromType<Code>().valueToKey(int(code)))},
            {"reason", QString::fromLatin1(reason ? reason : "Unknown")}};
    event["version"] = KOL_VERSION;
    event["revision"] = QStringLiteral(KOL_REVISION).left(12);
    if (!context.isEmpty()) event["context"] = context;
    return event;
}
void Events::append(std::initializer_list<std::pair<Code, qint64>> metrics, const QString& context) {
    QFile file(path_);
    if (QFileInfo(path_).isSymLink())
        return;
    if (file.size() > 64 * 1024) {
        if (QFileInfo::exists(path_ + ".1") && !QFile::remove(path_ + ".1"))
            return;
        if (!QFile::rename(path_, path_ + ".1"))
            return;
    }
    if (!file.open(QIODevice::Append, QFile::ReadOwner | QFile::WriteOwner))
        return;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto prefix =
        QByteArray::number(now) + ' ' + session_.toLatin1() + ' ';
    const auto detail = safeContext(context);
    const auto suffix = ' ' + (detail.isEmpty() ? QByteArray("-") : detail.toLatin1()) +
                        " " KOL_VERSION " " + QByteArray(KOL_REVISION).left(12);
    QByteArray record;
    record.reserve(qsizetype(metrics.size()) * 40);
    for (const auto& [code, metric] : metrics)
        record += prefix + QByteArray::number(int(code)) + ' ' + QByteArray::number(metric) + suffix + '\n';
    file.write(record);
    if (onError) {
        for (const auto& [code, metric] : metrics) {
            const auto event = errorEvent(code, metric, now, detail);
            if (!event.isEmpty()) onError(event);
        }
    }
}
QJsonObject Events::diagnostics(bool errorsOnly) const {
    QJsonArray events;
    const auto codes = QMetaEnum::fromType<Code>();
    for (const auto& path : {path_ + ".1", path_}) {
        QFile file(path);
        if (QFileInfo(path).isSymLink() || file.size() > 70 * 1024 || !file.open(QIODevice::ReadOnly))
            continue;
        while (!file.atEnd()) {
            const auto line = file.readLine(256).trimmed().split(' ');
            if ((line.size() != 4 && line.size() != 5 && line.size() != 7) || line[1].size() != 8)
                continue;
            const auto kind = line[2].toInt();
            const auto code = codes.valueToKey(kind);
            bool valid = false;
            const int sessionHash = int(line[1].toUInt(&valid, 16));
            if (!valid || !code)
                continue;
            QJsonObject entry{{"timestamp", line[0].toLongLong()},
                              {"session", sessionHash},
                              {"event", QString::fromLatin1(code)},
                              {"metric", line[3].toLongLong()}};
            const auto detail = safeContext(QString::fromLatin1(line.value(4)));
            if (!detail.isEmpty()) entry["context"] = detail;
            const auto error = errorEvent(Code(kind), line[3].toLongLong(), line[0].toLongLong(), detail);
            if (errorsOnly) {
                if (error.isEmpty()) continue;
                entry = error;
                if (events.size() == 20) events.removeFirst();
            } else if (!error.isEmpty()) {
                entry["reason"] = error["reason"];
            }
            // Unversioned records may predate several upgrades. Never assign the
            // version of the program exporting the report to an older failure.
            static const QRegularExpression version(R"(^[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}$)");
            static const QRegularExpression revision(R"(^(local|[0-9a-f]{7,40})$)");
            auto v = QString::fromLatin1(line.value(5));
            auto rev = QString::fromLatin1(line.value(6));
            entry["version"] = version.match(v).hasMatch() ? v : QStringLiteral("unknown");
            entry["revision"] = revision.match(rev).hasMatch() ? rev : QStringLiteral("unknown");
            events.append(entry);
        }
    }
    return {{"version", KOL_VERSION},
            {"platform", QSysInfo::kernelType()},
            {"arch", QSysInfo::currentCpuArchitecture()},
            {"qt", qVersion()},
            {"events", events}};
}
} // namespace kol
