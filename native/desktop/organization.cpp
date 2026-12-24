#include "core/organization.h"
#include "desktop.h"
#include "providers/wallet.h"
#include <QDateTime>
#include <QFutureWatcher>
#include <QtConcurrentRun>

namespace kol {
namespace {
constexpr int refreshInterval = 15 * 60 * 1000;
constexpr int errorInterval = 5 * 60 * 1000;
constexpr int busyInterval = 10000;

struct KeyUpdate {
    QString error;
    QByteArray previous;
    bool changed = false;
};

KeyUpdate provision(const QString& id, const QByteArray& key) {
    auto old = readCredential(id);
    if (old.environment)
        return {"An environment key overrides the organization key. Unset it to sync.", {}};
    if (!old.error.isEmpty() || old.key == key)
        return {old.error, {}};
    if (auto issue = saveCredential(id, key); !issue.isEmpty())
        return {issue, {}};
    auto saved = readCredential(id, false);
    const bool matches = saved.ready() && saved.key == key;
    saved.key.fill(0);
    return {matches ? QString() : QString("Cannot verify the organization key in the system wallet."),
            std::move(old.key), true};
}
} // namespace

void Desktop::scheduleOrganization(const QJsonObject& before) {
    const auto previous = workProvider(before)["work"].toObject();
    const auto work = workProvider(settings_.values())["work"].toObject();
    if (previous["url"] == work["url"] && previous["sync"] == work["sync"])
        return;
    // Pausing or removing an organization invalidates even a response already on the wire.
    ++organizationGeneration_;
    organizationChecking_ = false;
    organizationError_.clear();
    if (previous["url"] != work["url"])
        organizationCheckedAt_ = 0;
    organizationTimer_.stop();
    if (work["sync"].toBool())
        organizationTimer_.start(3000);
}

QJsonObject Desktop::organizationStatus() const {
    const auto row = workProvider(settings_.values());
    return {{"connected", !row.isEmpty()},
            {"providerId", row["id"]},
            {"diagnosticsAvailable", row["work"].toObject()["url"].toString().startsWith("https://")},
            {"name", row["name"].toString()},
            {"managedKey", row["work"].toObject()["managedKey"].toBool()},
            {"enabled", row["work"].toObject()["sync"].toBool()},
            {"checking", organizationChecking_},
            {"checkedAt", organizationCheckedAt_},
            {"error", organizationError_}};
}

void Desktop::checkOrganization(const Reply& reply, const QString& connectUrl) {
    const auto work = workProvider(settings_.values())["work"].toObject();
    const bool connecting = !connectUrl.isEmpty();
    const auto reject = [&reply](const QString& message) {
        if (reply)
            reply(problem(message));
    };
    if (organizationChecking_)
        return reject("Kol is already checking organization settings.");
    if (connecting && !work.isEmpty())
        return reject("Remove the existing work provider before connecting another organization.");
    if (!connecting && !work["sync"].toBool())
        return reject(work.isEmpty() ? "Connect an organization first." : "Organization sync is paused.");
    if (!idleForProviderChange()) {
        if (!connecting)
            organizationTimer_.start(busyInterval);
        return reject("Kol is busy. Check again after recording or processing finishes.");
    }
    organizationTimer_.stop();
    organizationChecking_ = true;
    server_.notify("status", status());
    const auto url = connecting ? connectUrl : work["url"].toString();
    const auto generation = organizationGeneration_;
    const auto finish = [this, generation, connecting, reply](QString error, bool changed) {
        // A successful initial connection schedules its own first refresh.
        if (generation != organizationGeneration_ && !(connecting && error.isEmpty())) {
            if (reply)
                reply(problem("The organization connection changed. Check its settings."));
            return;
        }
        organizationChecking_ = false;
        const bool idle = idleForProviderChange();
        if (error.isEmpty())
            organizationCheckedAt_ = QDateTime::currentMSecsSinceEpoch();
        if (!connecting || error.isEmpty()) {
            if (idle)
                organizationError_ = error;
            organizationTimer_.start(!idle             ? busyInterval
                                     : error.isEmpty() ? refreshInterval
                                                       : errorInterval);
        }
        if (changed && error.isEmpty() && server_.hasWindow())
            server_.notify("settings", snapshot());
        else
            server_.notify("status", status());
        if (reply)
            reply(error.isEmpty() ? ok(organizationStatus()) : problem(error));
    };
    fetchOrganization(
        this, url, [this, generation, url, finish](QString error, QJsonObject doc, QByteArray key) {
            if (generation != organizationGeneration_ || !idleForProviderChange())
                return finish("Kol is busy. Check again after recording or processing finishes.", false);
            QJsonObject patch;
            if (error.isEmpty() && !key.isEmpty())
                error = organizationPatch(settings_.values(), url, doc, false, patch, true);
            if (!error.isEmpty())
                return finish(error, false);

            const auto apply = [this, generation, url, doc, finish](KeyUpdate result, bool managed) {
                QString issue = result.error;
                if (generation != organizationGeneration_ || !idleForProviderChange())
                    issue = "Kol is busy. Check again after recording or processing finishes.";
                // A wallet request may have taken seconds. Rebuild from current preferences.
                QJsonObject patch;
                if (issue.isEmpty())
                    issue = organizationPatch(settings_.values(), url, doc, false, patch, managed);
                bool changed = false;
                if (issue.isEmpty()) {
                    for (auto it = patch.constBegin(); it != patch.constEnd(); ++it)
                        changed |= settings_.values()[it.key()] != it.value();
                    if (changed)
                        issue = configure(patch);
                }
                if (issue.isEmpty() || !result.changed)
                    return finish(issue, changed || result.changed);

                walletBusy_ = true;
                auto* undo = new QFutureWatcher<QString>(this);
                connect(undo, &QFutureWatcher<QString>::finished, this, [this, undo, issue, finish] {
                    walletBusy_ = false;
                    undo->deleteLater();
                    finish(undo->result().isEmpty() ? issue
                                                    : "Check the organization key in the system wallet.",
                           false);
                });
                undo->setFuture(QtConcurrent::run([id = workProviderId(url), previous = result.previous] {
                    return previous.isEmpty() ? removeCredential(id) : saveCredential(id, previous);
                }));
            };
            if (key.isEmpty())
                return apply({}, false);
            walletBusy_ = true;
            auto* watcher = new QFutureWatcher<KeyUpdate>(this);
            connect(watcher, &QFutureWatcher<KeyUpdate>::finished, this, [this, watcher, apply] {
                walletBusy_ = false;
                watcher->deleteLater();
                apply(watcher->result(), true);
            });
            watcher->setFuture(
                QtConcurrent::run([id = workProviderId(url), key = std::move(key)]() mutable {
                    auto result = provision(id, key);
                    key.fill(0);
                    return result;
                }));
        });
}
} // namespace kol
