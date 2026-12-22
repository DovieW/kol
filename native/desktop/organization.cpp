#include "core/organization.h"
#include "desktop.h"
#include <QDateTime>

namespace kol {
namespace {
constexpr int refreshInterval = 15 * 60 * 1000;
constexpr int errorInterval = 5 * 60 * 1000;
constexpr int busyInterval = 10000;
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
            {"name", row["name"].toString()},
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
    fetchOrganization(
        this, url, [this, generation, connecting, url, reply](QString error, QJsonObject doc) {
            if (generation != organizationGeneration_) {
                if (reply)
                    reply(problem("The organization connection changed. Check its settings."));
                return;
            }
            organizationChecking_ = false;
            const bool idle = idleForProviderChange();
            if (!idle)
                error = "Kol is busy. Check again after recording or processing finishes.";
            QJsonObject patch;
            if (error.isEmpty())
                error = organizationPatch(settings_.values(), url, doc, false, patch);
            bool changed = false;
            if (error.isEmpty()) {
                for (auto it = patch.constBegin(); it != patch.constEnd(); ++it)
                    changed |= settings_.values()[it.key()] != it.value();
                if (changed)
                    error = configure(patch);
            }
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
        });
}
} // namespace kol
