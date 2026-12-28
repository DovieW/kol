#include "setup.h"
#include "core/settings.h"
#include "core/setup.h"
#include "desktop/runtime.h"
#include "core/organization.h"
#include "core/management.h"
#include "providers/network_proxy.h"
#include "ipc/channel.h"
#include "providers/wallet.h"
#ifdef Q_OS_WIN
#include "platform/windows_setup.h"
#endif
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QLockFile>
#include <QScopeGuard>
#include <QThread>
#include <QSettings>
#include <algorithm>
#include <cstdio>

namespace kol {
namespace {
QJsonObject stopForSetup(const QString& root, qint64 updatePid = 0) {
    bool connected = false;
    QJsonObject command{{"action", "setup.stop"}};
    if (updatePid)
        command["params"] = QJsonObject{{"updatePid", updatePid}};
    const auto response = call(root, command, connected);
    if (!connected) {
        if (updatePid)
            return problem("Kol closed before the automatic update.");
        if (!QFileInfo::exists(root + "/session.lock"))
            return ok(QJsonObject{{"running", false}});
        QLockFile check(root + "/session.lock");
        check.setStaleLockTime(0);
        if (check.tryLock())
            return ok(QJsonObject{{"running", false}});
        return problem("Kol has not finished starting or stopping. Try again when it is idle.");
    }
    if (!response["ok"].toBool())
        return response["error"] == "Unknown command."
                   ? problem("Quit this older version of Kol from its tray icon before upgrading.")
                   : response;
    QElapsedTimer timeout;
    timeout.start();
    while (QFileInfo::exists(root + "/session.lock")) {
        if (timeout.elapsed() > 15000)
            return problem("Kol is still open. Save your work and quit Kol from the tray.");
        QThread::msleep(80);
    }
    auto data = response["data"].toObject();
    data["running"] = true;
    return ok(data);
}

QString launch(const QString& root, const QString& desktop, bool show, QJsonObject& report) {
    qint64 pid = 0;
    const bool viaGit = report["startupMethod"] == "gitbash";
    const auto bash = viaGit ? gitBashPath() : QString{};
    if (viaGit && bash.isEmpty())
        return missingGit;
    const auto launchId = viaGit ? newId() : QString{};
    if (!launchDesktop(desktop, show ? QStringList{"desktop"} : QStringList{"desktop", "--tray"},
                       &pid, bash, launchId))
        return "Cannot start the installed Kol desktop.";
    QElapsedTimer timeout;
    timeout.start();
    bool waitingForWindow = false, retriedWindow = false;
    do {
        bool connected = false;
        const auto reply = call(root, {{"action", "setup.status"}}, connected, 1200);
        if (reply["ok"].toBool()) {
            const auto state = reply["data"].toObject();
            if (state["version"] != KOL_VERSION ||
                (viaGit ? state["launchId"] != launchId : state["pid"].toInteger() != pid))
                return "Another copy of Kol started. Quit it and run setup again.";
            if (show && !state["windowOpen"].toBool()) {
                // A cold Windows launch can outlast the original setup timeout.
                // Ask the verified resident to reopen a failed window once.
                // Desktop::show ignores the request while the UI is loading.
                waitingForWindow = true;
                if (!retriedWindow && timeout.elapsed() >= 10000) {
                    retriedWindow = true;
                    call(root, {{"action", "show"}}, connected, 1200);
                }
                QThread::msleep(200);
                continue;
            }
            if (report.contains("onboarded") && report["onboarded"] != state["onboarded"])
                return "The desktop loaded different settings. Check the installation.";
            report["pid"] = state["pid"];
            report["restarted"] = true;
            report["shortcutError"] = state["shortcutError"];
            return {};
        }
        QThread::msleep(100);
    } while (timeout.elapsed() < 45000);
    if (waitingForWindow)
        return "Kol responded, but the main window did not confirm opening within 45 seconds after a retry.";
    return viaGit ? "Git Bash launched, but Kol did not respond to the startup check within 45 seconds."
                  : "Kol did not respond to the startup check within 45 seconds.";
}

QString readKey(QByteArray& key) {
    // stdin is a pipe on Windows. Read through the CRT without seeking or
    // querying file size. Some PowerShell profiles emit a UTF-8 preamble.
    key.reserve(2052);
    for (int c; key.size() < 2052 && (c = std::fgetc(stdin)) != EOF && c != '\n';)
        key.append(char(c));
    if (std::ferror(stdin))
        return "Could not read the gateway key from standard input.";
    if (key.startsWith("\xef\xbb\xbf"))
        key.remove(0, 3);
    if (key.endsWith('\r'))
        key.chop(1);
    if (key.isEmpty())
        return "No gateway key received on standard input.";
    if (key.size() > 2048 ||
        std::any_of(key.begin(), key.end(), [](char c) { return c < '!' || c > '~'; }))
        return "Supply a valid gateway key on standard input.";
    return {};
}

QString commit(const QString& root, Settings& prefs, SetupPlan& plan, const SetupOptions& options,
               const QByteArray& key) {
    if (auto error = planSetup(root, prefs.values(), options, plan); !error.isEmpty())
        return error;
    const auto id = plan.gatewayId;
    const auto pending = prefs.values()["pendingEnrollment"].toObject();
    const auto oldSlot = stagedWorkKeyId(pending);
    const auto newSlot = stagedWorkKeyId(plan.settings["pendingEnrollment"].toObject());
    const auto walletId = options.pending ? newSlot : id;
    Credential previous, staged;
    auto scrub = qScopeGuard([&] { previous.key.fill(0); staged.key.fill(0); });
    // A setup rerun may complete enrollment without asking for the supplied key again.
    if (!options.pending && !oldSlot.isEmpty() && pending["url"] == options.configUrl && key.isEmpty()) {
        staged = readCredential(oldSlot, false);
        if (!staged.ready())
            return "The pending work key is unavailable. Unlock the wallet or supply the key again.";
    }
    const auto& supplied = staged.ready() ? staged.key : key;
    if (!id.isEmpty() && (!options.pending || !supplied.isEmpty())) {
        if (qEnvironmentVariableIsSet(environmentKey(id).toLatin1().constData()) &&
            !qEnvironmentVariableIsEmpty(environmentKey(id).toLatin1().constData()))
            return "An environment variable overrides this gateway key. Unset it before setup.";
        previous = readCredential(walletId, false);
        if (!previous.error.isEmpty())
            return previous.error;
        if (supplied.isEmpty() && !previous.ready())
            return "This gateway needs a key. Use --key-stdin.";
    }
#ifdef Q_OS_WIN
    if (options.disableKolboo) {
        bool wasRunning = false;
        if (auto error = forceStopKolboo(options.waitSeconds, wasRunning); !error.isEmpty())
            return error;
        // Refresh the import plan now that Kolboo cannot change its files.
        if (wasRunning)
            if (auto error = planSetup(root, prefs.values(), options, plan); !error.isEmpty())
                return error;
    }
#endif
    const bool writing = !supplied.isEmpty() && previous.key != supplied;
    const auto undo = [&](const QString& message) {
        if (writing) {
            const auto issue = previous.ready() ? saveCredential(walletId, previous.key) : removeCredential(walletId);
            if (!issue.isEmpty())
                return message + " Check the gateway key in the system wallet.";
        }
        return message;
    };
    if (writing) {
        if (auto error = saveCredential(walletId, supplied); !error.isEmpty())
            return error;
        auto saved = readCredential(walletId, false);
        const bool matches = saved.ready() && saved.key == supplied;
        saved.key.fill(0);
        if (!matches)
            return undo("Cannot verify the gateway key in the system wallet.");
    }
    if (auto error = copySetupHistory(root, prefs.values(), plan); !error.isEmpty())
        return undo(error);
    if (plan.settings != prefs.values()) {
        if (auto error = prefs.update(plan.settings); !error.isEmpty())
            return undo(error);
    }
    if (!oldSlot.isEmpty() && oldSlot != newSlot && !removeCredential(oldSlot).isEmpty())
        plan.summary["walletWarning"] = "Remove the unused pending work key from the system wallet.";
    if (options.configUrl.startsWith("https://") && (options.pending || workProvider(prefs.values())["id"] == id)) {
        const auto provider=managedProvider(prefs.values());
        if (options.sharing=="on" || options.sharing=="off") {
            if (const auto e=setSharing(root,provider,options.sharing=="on"); !e.isEmpty())
                return e;
        } else if (plan.summary["newEnrollment"].toBool())
            initializeReporting(root, id);
        plan.summary["sharing"]=sharingStats(root,provider);
    }
    if (!options.updateChannel.isEmpty()) {
        QSettings file(root+"/updates.ini",QSettings::IniFormat);
        file.setValue("channel",options.updateChannel);
        plan.summary["updateChannel"] = options.updateChannel;
    }
    plan.summary["keySaved"] = writing;
    return {};
}
} // namespace

QJsonObject runSetup(const QString& root, const QString& desktop, const QStringList& args) {
    if (args.size() == 2 && args.first() == "--stop-for-update") {
        const auto pid = args.last().toLongLong();
        if (pid <= 0)
            return problem("Invalid Kol process ID.");
        return stopForSetup(root, pid);
    }
    if (args == QStringList{"--stop"})
        return stopForSetup(root);
    SetupOptions o;
    if (auto error = parseSetup(args, o); !error.isEmpty())
        return problem(error);
    if (o.apply && o.disableKolboo && !o.restart)
        return problem("Use --restart to verify Kol before disabling Kolboo.");
#ifndef Q_OS_WIN
    if (o.disableKolboo || o.startup != "keep" || o.startupMethod != "keep" || o.showAtLogin != "keep")
        return problem("Automated login switching is only available on Windows.");
#endif
    QByteArray key;
    auto scrub = qScopeGuard([&] { key.fill(0); });
    if (o.keyStdin)
        if (auto error = readKey(key); !error.isEmpty())
            return problem(error);
    Settings settings(root);
    SetupPlan plan;
    QString configWarning;
    if (!o.configUrl.isEmpty()) {
        // Resolve and validate before asking an existing instance to quit.
        // This process never passes provider credentials to the config service.
        if (auto error = settings.load(); !error.isEmpty())
            return problem(error);
        auto proxy = settings.values()["networkProxy"].toObject();
        if (o.proxy == "system" || o.proxy == "direct")
            proxy = {{"mode", o.proxy}};
        else if (o.proxy != "auto" && o.proxy != "keep")
            proxy = {{"mode", "manual"}, {"url", o.proxy},
                     {"bypass", o.bypass.isEmpty() ? "localhost,127.0.0.1,::1" : o.bypass}};
        configureNetworkProxy(proxy);
        QEventLoop loop;
        QString issue;
        fetchOrganization(&loop, o.configUrl,
                          [&](const QString& error, const QJsonObject& document, QByteArray supplied) {
                              issue = error;
                              o.organizationConfig = document;
                              o.managedKey = !supplied.isEmpty();
                              if (o.managedKey && o.apply && !o.keyStdin)
                                  key = std::move(supplied);
                              loop.quit();
                          });
        if (issue.isEmpty() && o.organizationConfig.isEmpty())
            loop.exec();
        if (issue.isEmpty()) {
            if (o.managedKey && o.keyStdin)
                return problem("Your organization supplies the gateway key. Omit --key-stdin.");
            QJsonObject patch;
            issue=organizationPatch(settings.values(), o.configUrl, o.organizationConfig, true,patch,o.managedKey);
            if (issue.isEmpty() && o.optionalConfig && o.cleanup == "on" &&
                workProvider(patch)["text"].toString().isEmpty())
                issue = "Waiting for a cleanup model from your organization.";
            if (issue.isEmpty() && o.optionalConfig && key.isEmpty()) {
                const auto pending = settings.values()["pendingEnrollment"].toObject();
                const auto staged = pending["url"] == o.configUrl ? stagedWorkKeyId(pending) : QString{};
                auto existing = staged.isEmpty() ? readCredential(workProviderId(o.configUrl))
                                                 : readCredential(staged, false);
                if (!existing.ready())
                    issue="Waiting for a work key. Provide a key or ask your administrator.";
                existing.key.fill(0);
            }
            // Never persist a credential returned alongside an invalid configuration.
            if (!issue.isEmpty() && o.managedKey) {
                key.fill(0);
                key.clear();
                o.managedKey=false;
            }
        }
        if (!issue.isEmpty()) {
            if (!o.optionalConfig)
                return problem(issue);
            // Save enrollment intent only. A supplied key stays in the OS wallet.
            configWarning = issue;
            o.pending = true;
        }
    }
    if (!o.apply) {
        if (auto error = settings.load(); !error.isEmpty())
            return problem(error);
        if (auto error = planSetup(root, settings.values(), o, plan); !error.isEmpty())
            return problem(error);
        plan.summary["applied"] = false;
        plan.summary["disableKolboo"] = o.disableKolboo;
        return ok(plan.summary);
    }
    if (!privateDirectory(root))
        return problem("Kol requires a writable private data folder.");
    QLockFile setup(root + "/setup.lock");
    setup.setStaleLockTime(0);
    if (!setup.tryLock())
        return problem("Another setup is running.");
    if (auto error = settings.load(); !error.isEmpty())
        return problem(error);
    const auto savedMethod = settings.values()["startupMethod"];
    const bool viaGit = o.startupMethod == "gitbash" || (o.startupMethod == "keep" && savedMethod == "gitbash");
    if (viaGit && (o.restart || o.startup == "on" || o.startupMethod == "gitbash") && gitBashPath().isEmpty())
        return problem(missingGit);
    bool reopen = false, show = false;
    const auto recover = qScopeGuard([&] {
        if (reopen) {
            QJsonObject ignored{{"startupMethod", savedMethod}};
            launch(root, desktop, show, ignored);
        }
    });
    if (o.restart) {
        const auto stopped = stopForSetup(root);
        if (!stopped["ok"].toBool())
            return stopped;
        reopen = stopped["data"].toObject()["running"].toBool();
        show = o.show || stopped["data"].toObject()["windowOpen"].toBool();
    }
    QLockFile lock(root + "/session.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock())
        return problem("Quit Kol or use --restart after finishing any active work.");
    if (auto error = settings.load(); !error.isEmpty())
        return problem(error);
    if (auto error = commit(root, settings, plan, o, key); !error.isEmpty())
        return problem(error);
    key.fill(0);
    plan.summary["applied"] = true;
    if (!configWarning.isEmpty())
        plan.summary["configWarning"] = configWarning;
    reopen = false;
    if (o.restart) {
        lock.unlock();
        if (auto error =
                launch(root, desktop, show || settings.values()["showAtLogin"].toBool() ||
                       !settings.values()["onboarded"].toBool(), plan.summary);
            !error.isEmpty())
            return problem(error);
    }
#ifdef Q_OS_WIN
    if (o.startup != "keep" || o.startupMethod != "keep" || settings.values()["startAtLogin"].toBool())
        if (auto error = loginItem(settings.values()["startAtLogin"].toBool(),
                                   settings.values()["startupMethod"].toString(),
                                   settings.values()["showAtLogin"].toBool()); !error.isEmpty())
            return problem(error);
    if (o.disableKolboo) {
        if (auto error = disableKolbooLogin(); !error.isEmpty())
            return problem(error);
        plan.summary["kolbooDisabled"] = true;
    }
#endif
    return ok(plan.summary);
}
} // namespace kol
