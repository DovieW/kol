#include "core/management.h"
#include "core/deployment.h"
#include "desktop.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QSettings>
#ifdef Q_OS_MACOS
#include "platform/mac_updates.h"
#endif

namespace kol {
bool Desktop::updateInstalled() const {
    if (Deployment::current().externalUpdates || !qEnvironmentVariableIsEmpty("KOL_HOME"))
        return false;
#ifdef Q_OS_WIN
    return QFileInfo::exists(QCoreApplication::applicationDirPath() + "/install.ps1") &&
           QFileInfo::exists(sibling("unins000"));
#elif defined(Q_OS_MACOS)
    return macUpdatesAvailable();
#else
    return false;
#endif
}

QJsonObject Desktop::updateStatus() const {
    auto info = releaseStatus(root_, settings_.values());
    const bool pending =
        !policyReady_ && !managementUrl(managedProvider(settings_.values()), "updates").isEmpty();
    info["policyPending"] = pending;
    if (pending)
        info["eligible"] = false;
    info["installed"] = updateInstalled();
    info["checking"] = updating_;
    info["queued"] = updateAction_;
    info["error"] = updateError_;
    return info;
}
QJsonObject Desktop::updateCommand(const QString& command, const QJsonObject& args) {
    const auto info = updateStatus();
    if (command == "update.status")
        return ok(info);
    if (info["externallyManaged"].toBool())
        return problem("Your software manager installs Kol updates.");
    if (!info["supported"].toBool())
        return problem("Use your Linux package manager or the Kol release package.");
    if (updating_ || !updateAction_.isEmpty())
        return problem("An update is already scheduled.");
    QSettings file(root_ + "/updates.ini", QSettings::IniFormat);
    if (command == "update.channel") {
        const auto channel = args["channel"].toString();
        if (channel != "stable" && channel != "preview")
            return problem("Choose stable or preview.");
        if (info["managedChannel"].toBool())
            return problem("Your organization selects the update channel.");
        file.setValue("channel", channel);
    } else if (command == "update.resume") {
        file.setValue("pinned", false);
    } else if (command == "update.check" || command == "update.rollback") {
        if (!updateInstalled())
            return problem("Install the packaged app before checking for updates.");
        const bool rollback = command == "update.rollback";
        if (rollback && info["previous"].toString().isEmpty())
            return problem("No previous installation is available to restore.");
        if (rollback && !settings_.values()["pendingEnrollment"].toObject().isEmpty())
            return problem("Finish enrollment before restoring a previous version.");
        if (!rollback && info["policyPending"].toBool())
            return problem("Waiting for the work update policy. Try refreshing organization settings.");
        if (!rollback && !info["eligible"].toBool())
            return problem(info["pinned"].toBool()
                               ? "Resume updates after rollback first."
                               : "Updates are paused or this installation is waiting for rollout.");
        if (!idleForProviderChange())
            return problem("Finish recording or processing before updating.");
        updateAction_ = rollback ? "rollback" : "check";
    } else {
        return problem("Unknown update command.");
    }
    file.sync();
    if (file.status() != QSettings::NoError)
        return problem("Cannot save update preferences.");
    if (updateInstalled())
        updateTimer_.start(1200);
    server_.notify("status", status());
    return ok(updateStatus());
}
void Desktop::resultOfUpdate(const QString& state, const QString& error) {
    updating_ = false;
    updateAction_.clear();
    updateChannel_.clear();
    updateError_ = error;
    QSettings file(root_ + "/updates.ini", QSettings::IniFormat);
    file.setValue("lastResult", state);
    file.setValue("checkedAt", QDateTime::currentMSecsSinceEpoch());
    if (!quitting_) {
        server_.notify("status", status());
        const bool priority = updateStatus()["belowMinimum"].toBool();
        updateTimer_.start(state == "deferred"            ? 60000
                           : priority || !error.isEmpty() ? 900000
                                                          : 86400000);
        if (!error.isEmpty())
            notify(error);
    }
}
void Desktop::checkForUpdates(bool startup) {
    if (quitting_ || updating_ || !updateInstalled())
        return;
    const auto info = updateStatus();
    const bool manual = !updateAction_.isEmpty();
    const bool priority = info["belowMinimum"].toBool();
    if (!manual && !settings_.values()["autoUpdate"].toBool())
        return;
    if (!manual && startup && !priority && !settings_.values()["updateOnStartup"].toBool()) {
        updateTimer_.start(86400000);
        return;
    }
    if (updateAction_ != "rollback" && !info["eligible"].toBool()) {
        if (manual)
            resultOfUpdate("deferred", "Update deferred by organization policy.");
        else
            updateTimer_.start(900000);
        return;
    }
    // A requested update waits for the settings window to flush and close.
    // Check again at the hand-off, after the downloaded package is verified.
    if (!idleForUpdate()) {
        updateTimer_.start(manual ? 3000 : priority ? 15000 : 60000);
        return;
    }
    updating_ = true;
    updateChannel_ = info["channel"].toString();
    QSettings(root_ + "/updates.ini", QSettings::IniFormat).setValue("lastResult", "checking");
    server_.notify("status", status());
#ifdef Q_OS_WIN
    launchUpdateCheck(
        settings_.values()["startupMethod"].toString(),
        QCoreApplication::applicationDirPath() + "/install.ps1", this,
        [this](const QString& issue) {
            const bool deferred = updateAction_ == "rollback" || !idleForUpdate();
            resultOfUpdate(!issue.isEmpty() ? "failed" : deferred ? "deferred" : "current", issue);
        },
        updateAction_ == "rollback" ? updateAction_ : updateChannel_);
#elif defined(Q_OS_MACOS)
    if (updateAction_ == "rollback") {
        startMacRollback(
            root_, this,
            [this] {
                return idleForUpdate() && settings_.values()["pendingEnrollment"].toObject().isEmpty();
            },
            [this](bool started) {
                if (!started) {
                    if (!idleForUpdate())
                        return resultOfUpdate("deferred");
                    return resultOfUpdate(
                        "failed", "Could not verify the previous installation. Kol is still running.");
                }
                QSettings(root_ + "/updates.ini", QSettings::IniFormat).setValue("restoring", true);
                quit();
            });
        return;
    }
    checkMacUpdate(
        root_, updateChannel_, this, [this] { return idleForUpdate(); },
        [this](QString state, QString error) { resultOfUpdate(state, error); });
#endif
}
} // namespace kol
