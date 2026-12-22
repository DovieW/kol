#include "setup.h"
#include "core/settings.h"
#include "core/setup.h"
#include "desktop/runtime.h"
#include "ipc/channel.h"
#include "providers/wallet.h"
#ifdef Q_OS_WIN
#include "platform/windows_setup.h"
#endif
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLockFile>
#include <QScopeGuard>
#include <QThread>
#include <algorithm>

namespace kol {
namespace {
QJsonObject stopForSetup(const QString& root) {
    bool connected = false;
    const auto response = call(root, {{"action", "setup.stop"}}, connected);
    if (!connected) {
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
    QProcess child;
    child.setProgram(desktop);
    child.setArguments(show ? QStringList{"desktop"} : QStringList{"desktop", "--tray"});
    child.setStandardInputFile(QProcess::nullDevice());
    child.setStandardOutputFile(QProcess::nullDevice());
    child.setStandardErrorFile(QProcess::nullDevice());
    qint64 pid = 0;
    if (!child.startDetached(&pid))
        return "Cannot start the installed Kol desktop.";
    QElapsedTimer timeout;
    timeout.start();
    do {
        bool connected = false;
        const auto reply = call(root, {{"action", "setup.status"}}, connected, 1200);
        if (reply["ok"].toBool()) {
            const auto state = reply["data"].toObject();
            if (state["version"] != KOL_VERSION || state["pid"].toInteger() != pid)
                return "Another copy of Kol started. Quit it and run setup again.";
            if (show && !state["windowOpen"].toBool()) {
                QThread::msleep(120);
                continue;
            }
            if (report.contains("onboarded") && report["onboarded"] != state["onboarded"])
                return "The desktop loaded different settings. Check the installation.";
            report["pid"] = pid;
            report["restarted"] = true;
            report["shortcutError"] = state["shortcutError"];
            return {};
        }
        QThread::msleep(100);
    } while (timeout.elapsed() < 15000);
    return "Kol did not confirm startup. Check the installation and try again.";
}

QString readKey(QByteArray& key) {
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly))
        return "Cannot open standard input.";
    key = input.readLine(2052);
    if (key.endsWith('\n'))
        key.chop(1);
    if (key.endsWith('\r'))
        key.chop(1);
    if (key.isEmpty() || key.size() > 2048 ||
        std::any_of(key.begin(), key.end(), [](char c) { return c < '!' || c > '~'; }))
        return "Supply a valid gateway key on standard input.";
    return {};
}

QString commit(const QString& root, Settings& prefs, SetupPlan& plan, const QByteArray& key) {
    const auto id = plan.gatewayId;
    Credential previous;
    auto scrub = qScopeGuard([&] { previous.key.fill(0); });
    if (!id.isEmpty()) {
        if (qEnvironmentVariableIsSet(environmentKey(id).toLatin1().constData()) &&
            !qEnvironmentVariableIsEmpty(environmentKey(id).toLatin1().constData()))
            return "An environment variable overrides this gateway key. Unset it before setup.";
        previous = readCredential(id, false);
        if (!previous.error.isEmpty())
            return previous.error;
        if (key.isEmpty() && !previous.ready())
            return "This gateway needs a key. Use --key-stdin.";
    }
    if (auto error = copySetupHistory(root, prefs.values(), plan); !error.isEmpty())
        return error;
    const bool writing = !key.isEmpty() && previous.key != key;
    const auto undo = [&](const QString& message) {
        if (writing) {
            const auto issue = previous.ready() ? saveCredential(id, previous.key) : removeCredential(id);
            if (!issue.isEmpty())
                return message + " Check the gateway key in the system wallet.";
        }
        return message;
    };
    if (writing) {
        if (auto error = saveCredential(id, key); !error.isEmpty())
            return error;
        auto saved = readCredential(id, false);
        const bool matches = saved.ready() && saved.key == key;
        saved.key.fill(0);
        if (!matches)
            return undo("Cannot verify the gateway key in the system wallet.");
    }
    if (plan.settings != prefs.values()) {
        if (auto error = prefs.update(plan.settings); !error.isEmpty())
            return undo(error);
    }
    plan.summary["keySaved"] = writing;
    return {};
}
} // namespace

QJsonObject runSetup(const QString& root, const QString& desktop, const QStringList& args) {
    if (args == QStringList{"--stop"})
        return stopForSetup(root);
    SetupOptions o;
    if (auto error = parseSetup(args, o); !error.isEmpty())
        return problem(error);
    if (o.apply && o.disableKolboo && !o.restart)
        return problem("Use --restart to verify Kol before disabling Kolboo.");
#ifndef Q_OS_WIN
    if (o.disableKolboo || o.startup != "keep")
        return problem("Automated login switching is only available on Windows.");
#endif
    QByteArray key;
    auto scrub = qScopeGuard([&] { key.fill(0); });
    if (o.keyStdin)
        if (auto error = readKey(key); !error.isEmpty())
            return problem(error);
    Settings settings(root);
    SetupPlan plan;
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
    bool reopen = false, show = false;
    const auto recover = qScopeGuard([&] {
        if (reopen) {
            QJsonObject ignored;
            launch(root, desktop, show, ignored);
        }
    });
    if (o.restart) {
        const auto stopped = stopForSetup(root);
        if (!stopped["ok"].toBool())
            return stopped;
        reopen = stopped["data"].toObject()["running"].toBool();
        show = stopped["data"].toObject()["windowOpen"].toBool();
    }
    QLockFile lock(root + "/session.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock())
        return problem("Quit Kol or use --restart after finishing any active work.");
    if (auto error = settings.load(); !error.isEmpty())
        return problem(error);
#ifdef Q_OS_WIN
    if (o.disableKolboo) {
        if (auto error = closeIdleKolboo(o.waitSeconds); !error.isEmpty())
            return problem(error);
    }
#endif
    if (auto error = planSetup(root, settings.values(), o, plan); !error.isEmpty())
        return problem(error);
    if (auto error = commit(root, settings, plan, key); !error.isEmpty())
        return problem(error);
    key.fill(0);
    plan.summary["applied"] = true;
    reopen = false;
    if (o.restart) {
        lock.unlock();
        if (auto error =
                launch(root, desktop, show || !settings.values()["onboarded"].toBool(), plan.summary);
            !error.isEmpty())
            return problem(error);
    }
#ifdef Q_OS_WIN
    if (o.startup != "keep")
        if (auto error = loginItem(settings.values()["startAtLogin"].toBool()); !error.isEmpty())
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
