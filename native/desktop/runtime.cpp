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
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace kol {
QString sibling(const QString& name) {
    auto path = QCoreApplication::applicationDirPath() + "/" + name;
#ifdef Q_OS_WIN
    path += ".exe";
#endif
    return path;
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
        QFileInfo bash(root + "/usr/bin/bash.exe");
        if (bash.isFile() && bash.isAbsolute())
            return bash.canonicalFilePath();
    }
#endif
    return {};
}
bool launchDesktop(const QString& program, const QStringList& arguments, qint64* pid,
                   const QString& bash, const QString& launchId) {
    QProcess child;
    child.setProgram(bash.isEmpty() ? program : bash);
    // Pass the executable and each argument separately. The shell program
    // is constant even when the installation path contains shell punctuation.
    child.setArguments(bash.isEmpty() ? arguments :
        QStringList{"--login", "-c", "exec \"$@\"", "kol", program} + arguments);
    if (!launchId.isEmpty()) {
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("KOL_SETUP_LAUNCH", launchId);
        child.setProcessEnvironment(env);
    }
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
    return child.startDetached(pid);
}
void stripCredentials(QProcess& child) {
    auto env = QProcessEnvironment::systemEnvironment();
    if (env.value("QT_MEDIA_BACKEND") == "fallback")
        env.remove("QT_MEDIA_BACKEND");
    for (const auto* key : {"OPENAI_API_KEY", "GROQ_API_KEY", "FIREWORKS_API_KEY", "AZURE_SPEECH_KEY",
                            "AZURE_SPEECH_ENDPOINT"})
        env.remove(key);
    child.setProcessEnvironment(env);
}
#ifdef Q_OS_WIN
void launchUpdateCheck() {
    wchar_t system[MAX_PATH];
    const auto length = GetSystemDirectoryW(system, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return;
    QProcess child;
    stripCredentials(child);
    child.setProgram(QString::fromWCharArray(system) + "/WindowsPowerShell/v1.0/powershell.exe");
    // Read only the bootstrap bundled with this installation. Never fetch a script.
    auto env = child.processEnvironment();
    env.insert("KOL_UPDATE_SCRIPT", QCoreApplication::applicationDirPath() + "/install.ps1");
    child.setProcessEnvironment(env);
    child.setArguments({"-NoLogo", "-NoProfile", "-NonInteractive", "-Command",
                        "& ([scriptblock]::Create((Get-Content -LiteralPath $env:KOL_UPDATE_SCRIPT -Raw))) "
                        "-AutoUpdatePid " + QString::number(QCoreApplication::applicationPid())});
    child.setWorkingDirectory(QDir::tempPath());
    child.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->inheritHandles = false;
        args->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
        args->flags |= CREATE_NO_WINDOW;
    });
    child.startDetached();
}
#endif
QString loginItem(bool enable, const QString& method) {
    Q_UNUSED(method)
    const auto error = "Could not change Start at Login.";
#ifdef Q_OS_WIN
    // The setup CLI and the tray must register the same windowed executable.
    const auto executable = sibling("kol-desktop");
    QSettings startup("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      QSettings::NativeFormat);
    const auto direct = "\"" + QDir::toNativeSeparators(executable) + "\" desktop --tray";
    const auto viaGit = direct + " --git-bash";
    const auto old = startup.value("Kol").toString();
    if (!old.isEmpty() && old.compare(direct, Qt::CaseInsensitive) &&
        old.compare(viaGit, Qt::CaseInsensitive))
        return "Another program owns the Kol sign-in entry. Check Windows startup settings.";
    if (enable)
        startup.setValue("Kol", method == "gitbash" ? viaGit : direct);
    else
        startup.remove("Kol");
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
<key>ProgramArguments</key><array><string>%1</string><string>desktop</string><string>--tray</string></array>
<key>RunAtLoad</key><true/></dict></plist>)")
                          .arg(executable.toHtmlEscaped());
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
            "[Desktop Entry]\nType=Application\nName=Kol\nExec=\"%1\" desktop --tray\nTerminal=false\n")
            .arg(binary);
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
void Events::append(std::initializer_list<std::pair<Code, qint64>> metrics) {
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
    const auto prefix =
        QByteArray::number(QDateTime::currentMSecsSinceEpoch()) + ' ' + session_.toLatin1() + ' ';
    QByteArray record;
    record.reserve(qsizetype(metrics.size()) * 40);
    for (const auto& [code, metric] : metrics)
        record += prefix + QByteArray::number(int(code)) + ' ' + QByteArray::number(metric) + '\n';
    file.write(record);
}
QJsonObject Events::diagnostics() const {
    QJsonArray events;
    const auto codes = QMetaEnum::fromType<Code>();
    for (const auto& path : {path_ + ".1", path_}) {
        QFile file(path);
        if (QFileInfo(path).isSymLink() || file.size() > 70 * 1024 || !file.open(QIODevice::ReadOnly))
            continue;
        while (!file.atEnd()) {
            const auto line = file.readLine(128).trimmed().split(' ');
            if (line.size() != 4 || line[1].size() != 8)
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
            if (kind == int(Code::TranscriptionFailed)) {
                const auto reason = QMetaEnum::fromType<ProviderFailure>().valueToKey(line[3].toInt());
                entry["reason"] = reason ? QString::fromLatin1(reason) : QStringLiteral("Other");
            }
            if (kind == int(Code::PasteRefused) || kind == int(Code::PasteBlocked) ||
                kind == int(Code::EnterUnconfirmed) || kind == int(Code::CopyFailed)) {
                const auto reason = QMetaEnum::fromType<DesktopInput::Failure>().valueToKey(line[3].toInt());
                entry["reason"] = reason ? QString::fromLatin1(reason) : QStringLiteral("Unknown");
            }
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
