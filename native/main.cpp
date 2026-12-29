#include "core/import.h"
#include "core/organization.h"
#include "core/kolboo_store.h"
#include "desktop/desktop.h"
#include "desktop/control.h"
#ifndef KOL_GUI
#include "desktop/setup.h"
#endif
#include "ipc/browser.h"
#include "providers/mods.h"
#include <QApplication>
#include <QMessageBox>
#include <QMediaFormat>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QThread>
#include <QSysInfo>
#include <iostream>
#ifdef Q_OS_WIN
#include "platform/windows_dpi.h"
#else
#include <unistd.h>
#include <sys/stat.h>
#endif

namespace {
using namespace kol;
constexpr auto help = R"(Kol — dictation and transcription

  General CLI access is off by default. Enable it in Settings > Features
  when permitted by your organization. Setup, help and version checks remain available.

  kol                              Open the separately installed terminal workbench
  kol desktop [--tray]             Open the native app or start in the tray
  kol dictate                      Start or stop a toggled dictation
  kol recording start|quick|stop|send|cancel|status|test|cool
  kol recording copy-last          Copy the last saved text to the clipboard
  kol recording retry|skip|use-original|omit-image|copy ID
  kol history list [SEARCH] [--offset N] [--limit 1-100]
                                 Default 50. Increase offset for older matches.
  kol history show ID | history retry ID [--current]
  kol import [DIR] --settings|--shortcuts|--words|--history|--audio
                                 Preview any combination. Add --apply to copy.
                                 Limit history with --dictations or --meetings.
                                 --audio --move previews a transfer. Confirm
                                 with --apply --confirm PREVIEW_TOKEN.
  kol import --restore [--apply]   Return moved audio and keep both histories
  kol diagnostics                  Export content-free events to stdout
  kol setup --help                 Preview or apply a managed desktop setup
  kol providers status             Check Desktop Mods access for dictation
  kol organization status|refresh  Check or refresh work defaults in the running app
  kol schema                       Describe commands, effects and settings as JSON
  kol settings list | get [KEY] | explain [KEY] [--app NAME] [--site URL]
  kol settings patch --stdin [--preview | --apply] [--if-revision REV]
  kol settings reset KEY... | inherit KEY... [--apply]
  kol stats [TAB] [--days N | --from YYYY-MM-DD --to YYYY-MM-DD] [--model ID]
  kol library list [--source SOURCE] | read ID --source SOURCE --content
  kol doctor --json                Inspect desktop health without transcript content
  kol GROUP --help                 Show parameters and effects for a group
  kol agent --help                 List settings, lifecycle and library operations
  kol browser install              Register Chrome / Chromium site rules

The dictation commands accept --json. Retry may incur a new provider charge.
File commands require the separately installed transcribe workbench:
  kol run INPUT [settings]         Local media, URL or playlist
  kol resume RUN | restart RUN | compare LEFT RIGHT
  kol export RUN --format txt|json --output PATH [--replace]
  kol settings | migrate [PATH...] | doctor | workbench --help
)";
QJsonObject schema() {
    return {
        {"version", 1},
        {"product", "kol"},
        {"windowPreferences", true},
        {"cliPreference", true},
        {"build", KOL_VERSION},
#ifdef KOL_REVISION
        {"revision", KOL_REVISION},
#endif
        {"desktop", QJsonArray{"desktop",
                               "dictate",
                               "recording start",
                               "recording quick",
                               "recording cool",
                               "recording stop",
                               "recording send",
                               "recording cancel",
                               "recording status",
                               "recording copy-last",
                               "recording test",
                               "recording retry",
                               "recording skip",
                               "recording copy",
                               "recording use-original",
                               "recording omit-image",
                               "history list",
                               "history show",
                               "history retry",
                               "diagnostics",
                               "setup",
                               "providers status",
                               "organization status",
                               "organization refresh",
                               "import",
                               "browser install"}},
        {"workbench",
         QJsonArray{"run", "resume", "restart", "compare", "export", "settings", "migrate", "doctor"}},
        {"control", controlSchema()},
        {"models", dictationModels()},
        {"response",
         QJsonObject{{"ok", "boolean"}, {"data", "result on success"}, {"error", "string on failure"}}}};
}
int report(const QJsonObject& result, bool json) {
    const bool success = result["ok"].toBool();
    if (json)
        std::cout << frame(result).constData();
    else if (!success)
        std::cerr << "kol: " << result["error"].toString().toUtf8().constData() << '\n';
    else if (result["data"].isObject() || result["data"].isArray())
        std::cout << QJsonDocument::fromVariant(result["data"].toVariant()).toJson().constData();
    return success ? 0 : 1;
}
int forward(QStringList args) {
    const auto path = workbenchPath();
    if (path.isEmpty())
        return report(
            problem("Install the optional workbench to use file commands."),
            false);
#ifdef Q_OS_WIN
    QProcess process;
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.setInputChannelMode(QProcess::ForwardedInputChannel);
    process.start(path, args);
    if (process.waitForStarted() && process.waitForFinished(-1) &&
        process.exitStatus() == QProcess::NormalExit)
        return process.exitCode();
#else
    args.prepend(path);
    QList<QByteArray> bytes;
    for (const auto& arg : args)
        bytes.append(arg.toLocal8Bit());
    QList<char*> raw;
    for (auto& word : bytes)
        raw.append(word.data());
    raw.append(nullptr);
    execv(raw.first(), raw.data());
#endif
    return report(problem("Cannot start the terminal workbench."), false);
}
int graphical(QApplication& app, const QString& root, bool trayOnly) {
    if (!privateDirectory(root))
        return report(problem("Kol requires a writable private data directory (0700)."), false);
    app.setQuitOnLastWindowClosed(false);
    app.setDesktopFileName("app.kol.dictation");
    QLockFile lock(root + "/session.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        bool connected = false;
        const auto result = call(root, {{"action", trayOnly ? "status" : "show"}}, connected);
        if (result["ok"].toBool())
            return 0;
        return report(problem("Another instance is busy or still starting."), false);
    }
    Desktop resident(root);
    const auto error = resident.start(trayOnly);
    if (!error.isEmpty())
        return report(problem(error), false);
    return app.exec();
}
QString desktopProgram() {
#ifdef Q_OS_WIN
    return sibling("kol-desktop");
#elif defined(Q_OS_MACOS)
    // Keep the microphone and accessibility identity tied to the .app.
    if (QCoreApplication::applicationDirPath().endsWith("/Contents/MacOS"))
        return sibling("Kol");
    return sibling("Kol.app/Contents/MacOS/Kol");
#else
    return QCoreApplication::applicationFilePath();
#endif
}
QJsonObject dispatch(const QString& root, const QString& command, const QJsonObject& params = {}) {
    bool connected = false;
    const QJsonObject request{{"action", command}, {"params", params}};
    auto result = call(root, request, connected, command == "organization.refresh" ? 11000 : 3000);
    if (connected)
        return result;
    const auto action = params["command"].toString();
    if (command == "status")
        return ok(QJsonObject{{"state", "Offline"}, {"windowOpen", false}, {"busy", false}, {"recording", false},
                              {"canStart", false}, {"jobs", QJsonArray{}}, {"capacity", 0}});
    if (command == "diagnostics")
        return ok(Events(root).diagnostics());
    if (command == "history.page" || command == "history.get") {
        if (!QFileInfo::exists(root + "/dictations.sqlite3"))
            return command == "history.page" ? ok(QJsonArray{}) : problem("Dictation not found.");
        History library(root);
        Settings settings(root);
        if (const auto error = settings.load(); !error.isEmpty())
            return problem(error);
        if (!library.openReadOnly(settings.values(), QDateTime::currentMSecsSinceEpoch()))
            return problem("Cannot read private history.");
        if (command == "history.page")
            return ok(library.page(params["search"].toString(), params["offset"].toInt(),
                                   params["limit"].toInt(50)));
        auto row = library.get(params["id"].toString());
        if (row.isEmpty() || row["archived"].toBool())
            return problem("Dictation not found.");
        row.remove("request");
        return ok(row);
    }
    if (command != "show" && command != "history.retry" && command != "history.retryCurrent" && action != "start" && action != "test" && action != "quick" && action != "toggle")
        return result;
    if (!launchDesktop(desktopProgram(), {"desktop", "--tray"}))
        return problem("Cannot start Kol desktop.");
    // Only retry the connection, not an action that might already have run.
    for (int retry = 0; retry < 40 && !connected; ++retry) {
        QThread::msleep(qMin(250, 20 + retry * 10));
        result = call(root, request, connected);
    }
    return result;
}
int terminal(QStringList args) {
    const auto command = args.value(0);
    // Preserve installer/launcher and extension protocols independently of
    // the user-facing CLI. Never dispatch a content command before checking
    // the saved policy, including when the resident isn't running.
    const bool browser = command.startsWith("chrome-extension://") || args == QStringList{"browser", "install"};
    const bool inspect = command == "schema" || command == "help" || command == "--help" ||
                         command == "-h" || command == "version" || command == "--version";
    const bool status = command == "recording" && args.value(1) == "status";
    if (!inspect && command != "setup" && !status) {
        Settings settings(dataRoot());
        if (const auto err = settings.load(); !err.isEmpty()) return report(problem(err), true);
        const auto& prefs = settings.effective();
        setModsEnabled(prefs["featureMods"].toBool());
        if (browser) {
            if (!prefs["featureBrowser"].toBool() ||
                (command != "chrome-extension://heohbljjdnlklnheaohejlgkakcbfdhe/" && !prefs["featureRules"].toBool()) ||
                (command == "chrome-extension://heohbljjdnlklnheaohejlgkakcbfdhe/" &&
                 !prefs["featureMeetings"].toBool())) return 1;
        } else if (!prefs["featureCli"].toBool()) {
            return report(problem("Command line access is disabled. Check Settings → Features."),
                          args.contains("--json"));
        }
        if (command == "providers" && !prefs["featureMods"].toBool())
            return report(problem("Desktop Mods is disabled."), args.contains("--json"));
    }
    // The AppImage path is stable across mounts. Dispatch its meeting host
    // separately from the site-rule extension.
    if (command == "chrome-extension://heohbljjdnlklnheaohejlgkakcbfdhe/")
        return forward(args);
    if (command.startsWith("chrome-extension://"))
        return browserHost();
    if (args == QStringList{"browser", "install"}) {
        const auto error = installBrowser();
        if (!error.isEmpty()) {
            std::cerr << error.toStdString() << '\n';
            return 1;
        }
        std::cout << "Registered Kol. Open the Kol extension and reconnect.\n";
        return 0;
    }
    if (command == "library" && args.size() == 2 && validId(QString(args[1]).remove('-'))) {
        const auto scope = qEnvironmentVariable("KOL_OPEN_COLLECTION");
        qunsetenv("KOL_OPEN_COLLECTION");
        if (!scope.isEmpty() && (!validId(scope.left(32)) || !validId(scope.mid(32))))
            return report(problem("Invalid collection."), true);
        const auto page = "library:" + args[1] + (scope.isEmpty() ? QString{} : ":" + scope);
        return report(dispatch(dataRoot(), "show", {{"page", page}}), true);
    }
    if (command == "schema") {
        std::cout << frame(schema()).constData();
        return 0;
    }
    if (command == "help" || command == "--help" || command == "-h") {
        std::cout << help;
        return 0;
    }
    if (command == "version" || command == "--version") {
        std::cout << "kol " << KOL_VERSION << '\n';
        return 0;
    }
#ifndef KOL_GUI
    if (const auto result=runControl(args,dataRoot())) return report(*result,true);
    if (command == "setup") {
        args.removeFirst();
        const bool json = args.removeAll("--json") > 0;
        if (args == QStringList{"--help"} || args == QStringList{"-h"}) {
            std::cout << setupHelp;
            return 0;
        }
        return report(runSetup(dataRoot(), desktopProgram(), args), json);
    }
#endif
    if (!QStringList{"recording", "dictate", "history", "diagnostics", "providers", "import", "organization"}.contains(
            command)) {
        // The legacy command accepts arbitrary sources. Managed users must
        // use the typed, policy-checked library and file UI instead.
        Settings prefs(dataRoot());
        if (!prefs.load().isEmpty() || !managedFeatures(prefs.values()).isEmpty())
            return report(problem("Unrestricted workbench commands are disabled."), args.contains("--json"));
        if (command == "workbench")
            args.removeFirst();
        return forward(args);
    }
    const auto root = dataRoot();
    const auto json = args.removeAll("--json") > 0;
    args.removeFirst();
    const auto sub = args.value(0);
    if (command == "organization") {
        if (args.size() != 1 || (sub != "status" && sub != "refresh"))
            return report(problem("Use kol organization status or refresh."), json);
        return report(dispatch(root, "organization." + sub), json);
    }
    if (command == "import") {
        const bool apply = args.removeAll("--apply") > 0;
        QJsonObject options;
        for (const auto& item : QStringList{"settings", "shortcuts", "words", "audio", "history"}) {
            if (args.removeAll("--" + item))
                options[item] = true;
        }
        const bool restore=args.removeAll("--restore")>0;
        const bool move=args.removeAll("--move")>0;
        const bool dictations=args.removeAll("--dictations")>0;
        const bool meetings=args.removeAll("--meetings")>0;
        if (dictations && meetings) return report(problem("Choose one history type."),json);
        if (dictations || meetings) options["mode"]=dictations?"dictation":"meeting";
        QString confirm;
        if(move) {
            if (!options["audio"].toBool()) return report(problem("--move requires --audio."),json);
            options["transfer"]="move";
            const int index=args.indexOf("--confirm");
            if(apply && index>=0) {
                args.removeAt(index);
                if (index<args.size()) confirm=args.takeAt(index);
            }
        }
        if (restore && (!args.isEmpty() || !options.isEmpty()))
            return report(problem("Use --restore on its own with optional --apply."),json);
        if (args.size() > 1 || args.value(0).startsWith('-'))
            return report(problem("Invalid import option. See kol --help."), json);
        if (!args.isEmpty())
            options["folder"] = QFileInfo(args[0]).absoluteFilePath();
        QLockFile lock(root + "/session.lock");
        lock.setStaleLockTime(0);
        if (apply && (!privateDirectory(root) || !lock.tryLock()))
            return report(problem("Use the import panel in the running app, or quit the tray app before "
                                  "applying from the terminal."),
                          json);
        Settings prefs(root);
        if (auto problemText = prefs.load(); !problemText.isEmpty())
            return report(problem(problemText), json);
        if (restore) {
            History library(root);
            if (apply ? !library.open() : !library.openReadOnly())
                return report(problem("Cannot open the library."),json);
            KolbooStore store(library);
            if (!apply) return report(ok(store.moved()),json);
            QJsonObject outcome;
            const auto issue=store.restore(outcome,{});
            return report(issue.isEmpty()?ok(outcome):problem(issue),json);
        }
        const auto result = importKolboo(root, prefs.values(), options, apply,confirm);
        if (!result.error.isEmpty())
            return report(problem(result.error), json);
        if (apply && !result.patch.isEmpty()) {
            if (auto issue = prefs.update(result.patch); !issue.isEmpty())
                return report(problem("History copied. Could not apply preferences: " + issue), json);
        }
        auto summary = result.summary;
        if (!move) summary.remove("token");
        return report(ok(summary), json);
    }
    if (command == "providers" && args == QStringList{"status"}) {
        QEventLoop loop;
        ModsRequest check;
        QJsonObject response;
        check.start({{"op", "status"}}, [&](ModsResult result) {
            response = result.error.isEmpty() ? ok(result.data) : problem(result.error);
            loop.quit();
        });
        if (response.isEmpty())
            loop.exec();
        return report(response, json);
    }
    if (command == "diagnostics" && args.isEmpty())
        return report(dispatch(root, "diagnostics"), json);
    if (command == "dictate" && args.isEmpty())
        return report(dispatch(root, "record", {{"command", "toggle"}}), json);
    if (command == "recording" && args.size() == 1) {
        if (sub == "status")
            return report(dispatch(root, "status"), json);
        if (QStringList{"start", "quick", "stop", "send", "cancel", "test", "cool", "copy-last"}.contains(sub))
            return report(dispatch(root, "record", {{"command", sub}}), json);
    }
    if (command == "recording" && args.size() == 2 && validId(args[1])) {
        if (QStringList{"retry", "skip", "use-original", "omit-image", "copy"}.contains(sub)) {
            const auto action = sub == "use-original" ? QStringLiteral("raw")
                                : sub == "omit-image" ? QStringLiteral("omit")
                                                      : sub;
            return report(dispatch(root, "queue.resolve", {{"action", action}, {"id", args[1]}}), json);
        }
    }
    if (command == "history") {
        if (args.isEmpty() || sub == "list") {
            QJsonObject params;
            for (int i = 1; i < args.size(); ++i) {
                const auto arg = args[i];
                if (arg == "--limit" || arg == "--offset") {
                    bool valid = false;
                    const int n = args.value(++i).toInt(&valid);
                    const auto name = arg.mid(2);
                    if (!valid || params.contains(name) || n < 0 ||
                        (name == "limit" && (n == 0 || n > 100)))
                        return report(problem("Use a nonnegative offset and a limit from 1 to 100."),
                                      json);
                    params[name] = n;
                } else if (arg.startsWith("--") || params.contains("search")) {
                    return report(problem("Use history list [SEARCH] [--offset N] [--limit N]."), json);
                } else {
                    params["search"] = arg;
                }
            }
            return report(dispatch(root, "history.page", params), json);
        }
        if (args.size() == 3 && sub == "retry" && validId(args[1]) && args[2] == "--current")
            return report(dispatch(root, "history.retryCurrent", {{"id", args[1]}}), json);
        if (args.size() == 2 && (sub == "show" || sub == "retry") && validId(args[1]))
            return report(
                dispatch(root, sub == "show" ? "history.get" : "history.retry", {{"id", args[1]}}), json);
    }
    return report(problem("Invalid command. See kol --help."), json);
}
} // namespace
int main(int argc, char** argv) {
#ifndef Q_OS_WIN
    umask(0077);
#endif
    QCoreApplication::setApplicationName("Kol");
    QCoreApplication::setApplicationVersion(KOL_VERSION);
    bool gui = argc > 1 && QByteArray(argv[1]) == "desktop";
#ifdef KOL_GUI
    gui = true;
#elif defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (gui) {
        QCoreApplication app(argc, argv);
        if (!kol::launchDesktop(desktopProgram(), app.arguments().mid(1)))
            return report(problem("Cannot start Kol desktop. Check the installation."), false);
        return 0;
    }
#endif
    if (gui) {
#ifdef Q_OS_LINUX
        // On Ubuntu 26.04 with Qt 6.10.2 the native PipeWire monitor can
        // abort during login while the device graph is still changing.
        // Use the Pulse socket when available. Both expose the same physical
        // source IDs, so saved microphones and priority remain valid.
        if (!qEnvironmentVariableIsSet("QT_AUDIO_BACKEND") &&
            QByteArrayView(qVersion()) == "6.10.2" && QSysInfo::productType() == "ubuntu" &&
            QSysInfo::productVersion() == "26.04") {
            const auto runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
            if (runtime.startsWith('/') && QFileInfo::exists(runtime + "/pulse/native"))
                qputenv("QT_AUDIO_BACKEND", "pulseaudio");
        }
#endif
#if defined(Q_OS_LINUX) || QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        // QMediaDevices and QAudioSource are built into Qt Multimedia.
        // Keep FFmpeg and video plugins out of the long-lived tray. The
        // separate playback window drops this override in stripCredentials.
        if (qEnvironmentVariableIsEmpty("QT_MEDIA_BACKEND"))
            qputenv("QT_MEDIA_BACKEND", "fallback");
#endif
#ifdef Q_OS_WIN
        // Select the context before Qt first queries the monitors or creates a native window.
        const kol::PerMonitorScope dpi;
#endif
        QApplication app(argc, argv);
        const auto args = app.arguments();
#ifdef Q_OS_WIN
        if (args.contains("--git-bash")) {
            const auto bash = kol::gitBashPath();
            if (bash.isEmpty()) {
                QMessageBox::warning(nullptr, "Kol", kol::missingGit);
                return 1;
            }
            auto forwarded = args.mid(1);
            forwarded.removeAll("--git-bash");
            return kol::launchDesktop(desktopProgram(), forwarded, nullptr, bash) ? 0 : 1;
        }
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        // Qt 6.12 tries other plugins when the requested media backend is
        // unavailable. Initialize the tray's audio-only integration before
        // starting workers. A format query opens no device. Restore normal
        // plugin discovery immediately for TLS, SQLite and other services.
        if (qgetenv("QT_MEDIA_BACKEND") == "fallback") {
            const auto paths = QCoreApplication::libraryPaths();
            QCoreApplication::setLibraryPaths({});
            (void)QMediaFormat().supportedAudioCodecs(QMediaFormat::Decode);
            QCoreApplication::setLibraryPaths(paths);
        }
#endif
        return graphical(app, kol::dataRoot(), args.contains("--tray"));
    }
    QCoreApplication app(argc, argv);
    return terminal(app.arguments().mid(1));
}
