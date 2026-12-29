#include "core/organization.h"
#include "core/deployment.h"
#include "core/management.h"
#include "desktop.h"
#include "core/setup.h"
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

void Desktop::clearEnrollmentKey(const QJsonObject& pending, std::function<void(QString)> finished) {
    const auto slot = stagedWorkKeyId(pending);
    if (slot.isEmpty())
        return finished({});
    walletBusy_ = true;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, finished] {
        walletBusy_ = false;
        watcher->deleteLater();
        finished(watcher->result().isEmpty() ? QString{} :
                 QString("Remove the unused pending work key from the system wallet."));
    });
    watcher->setFuture(QtConcurrent::run([slot] { return removeCredential(slot); }));
}

void Desktop::scheduleOrganization(const QJsonObject& before) {
    const auto previous = workProvider(before)["work"].toObject();
    const auto work = workProvider(settings_.values())["work"].toObject();
    const auto pending = settings_.values()["pendingEnrollment"].toObject();
    if (previous["url"] == work["url"] && previous["sync"] == work["sync"] &&
        before["pendingEnrollment"].toObject() == pending)
        return;
    if (healthReply_)
        healthReply_->abort();
    legacyStats_=false;
    healthState_="unknown";
    credentialHealth_="unknown";
    reportTimer_.start(10000);
    // Pausing or removing an organization invalidates even a response already on the wire.
    ++organizationGeneration_;
    policyReady_=false;
    organizationChecking_ = false;
    organizationError_.clear();
    if (previous["url"] != work["url"])
        organizationCheckedAt_ = 0;
    organizationTimer_.stop();
    if (work["sync"].toBool() || !pending.isEmpty())
        organizationTimer_.start(3000);
}

QJsonObject Desktop::organizationStatus() const {
    const auto row = workProvider(settings_.values());
    const auto pending = settings_.values()["pendingEnrollment"].toObject();
    const auto provider = managedProvider(settings_.values());
    return {{"sharing",sharingStats(root_,provider)},{"reportingProvider",provider["id"]},
            {"health",healthState_},{"credential",credentialHealth_},
            {"enrollmentRequired", !Deployment::current().configUrl.isEmpty()},
            {"pending", !pending.isEmpty()}, {"pendingUrl", pending["url"]},
            {"connected", !row.isEmpty()},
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
    const auto pending = settings_.values()["pendingEnrollment"].toObject();
    const bool enrolling = !pending.isEmpty();
    const bool connecting = !connectUrl.isEmpty();
    const auto reject = [&reply](const QString& message) {
        if (reply)
            reply(problem(message));
    };
    if (organizationChecking_)
        return reject("Kol is already checking organization settings.");
    if (connecting && (enrolling || !work.isEmpty()))
        return reject("Remove the existing work provider before connecting another organization.");
    if (!connecting && !enrolling && !work["sync"].toBool())
        return reject(work.isEmpty() ? "Connect an organization first." : "Organization sync is paused.");
    if (!idleForProviderChange()) {
        if (!connecting)
            organizationTimer_.start(busyInterval);
        return reject("Kol is busy. Check again after recording or processing finishes.");
    }
    organizationTimer_.stop();
    organizationChecking_ = true;
    server_.notify("status", status());
    const auto url = enrolling ? pending["url"].toString() : connecting ? connectUrl : work["url"].toString();
    if (!connecting) refreshPolicy();
    const auto generation = organizationGeneration_;
    const auto finish = [this, generation, connecting, enrolling, reply](QString error, bool changed) {
        // A successful initial connection schedules its own first refresh.
        if (generation != organizationGeneration_ && !((connecting || enrolling) && error.isEmpty())) {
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
            if (error.isEmpty() && generation != organizationGeneration_) {
                // Connecting or completing pending setup changes the generation.
                // The old policy request can no longer complete for the new connection.
                refreshPolicy();
                reportTimer_.start(500);
            }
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
        this, url, [this, generation, url, finish, pending, enrolling](QString error, QJsonObject doc, QByteArray key) {
            if (generation != organizationGeneration_ || !idleForProviderChange())
                return finish("Kol is busy. Check again after recording or processing finishes.", false);
            QJsonObject patch;
            if (error.isEmpty() && !key.isEmpty())
                error = organizationPatch(settings_.values(), url, doc, false, patch, true);
            if (!error.isEmpty())
                return finish(error, false);

            const auto apply = [this, generation, url, doc, finish, pending, enrolling](KeyUpdate result, bool managed) {
                QString issue = result.error;
                if (generation != organizationGeneration_ || !idleForProviderChange())
                    issue = "Kol is busy. Check again after recording or processing finishes.";
                // A wallet request may have taken seconds. Rebuild from current preferences.
                QJsonObject patch;
                SetupPlan plan;
                if (issue.isEmpty() && enrolling) {
                    auto options = resumeEnrollment(pending);
                    options.managedKey = managed;
                    options.organizationConfig = doc;
                    const auto current = settings_.values();
                    issue = planSetup(root_, current, options, plan);
                    if (issue.isEmpty())
                        for (auto it = plan.settings.constBegin(); it != plan.settings.constEnd(); ++it)
                            if (current[it.key()] != it.value()) patch[it.key()] = it.value();
                } else if (issue.isEmpty())
                    issue = organizationPatch(settings_.values(), url, doc, false, patch, managed);
                bool changed = false;
                if (issue.isEmpty()) {
                    for (auto it = patch.constBegin(); it != patch.constEnd(); ++it)
                        changed |= settings_.values()[it.key()] != it.value();
                    if (changed)
                        issue = configure(patch);
                    if (issue.isEmpty() && plan.summary["newEnrollment"].toBool() && url.startsWith("https://"))
                        initializeReporting(root_, plan.gatewayId);
                }
                if ((managed || enrolling) && (generation==organizationGeneration_ ||
                    (issue.isEmpty() && workProvider(settings_.values())["id"] == workProviderId(url))))
                    credentialHealth_=result.error.isEmpty()?"ready":"missing";
                if (issue.isEmpty() && enrolling)
                    return clearEnrollmentKey(pending, [finish](const QString& error) { finish(error, true); });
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
            if (key.isEmpty() && !enrolling)
                return apply({}, false);
            walletBusy_ = true;
            auto* watcher = new QFutureWatcher<KeyUpdate>(this);
            const bool managed = !key.isEmpty();
            connect(watcher, &QFutureWatcher<KeyUpdate>::finished, this, [this, watcher, apply, managed] {
                walletBusy_ = false;
                watcher->deleteLater();
                apply(watcher->result(), managed);
            });
            watcher->setFuture(
                QtConcurrent::run([id = workProviderId(url), key = std::move(key), slot = stagedWorkKeyId(pending)]() mutable {
                    if (key.isEmpty() && !slot.isEmpty()) {
                        auto staged = readCredential(slot, false);
                        if (!staged.ready())
                            return KeyUpdate{"The pending work key is unavailable. Unlock your wallet or rerun setup.", {}};
                        key = std::move(staged.key);
                    }
                    if (key.isEmpty()) {
                        auto existing = readCredential(id);
                        const bool ready = existing.ready();
                        existing.key.fill(0);
                        return KeyUpdate{ready ? QString() : QString("Waiting for a work key. Rerun setup with a key or contact your administrator."), {}};
                    }
                    auto result = provision(id, key);
                    key.fill(0);
                    return result;
                }));
        });
}
} // namespace kol
