#include "core/management.h"
#include "desktop.h"
#include "providers/litellm.h"
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>

namespace kol {
namespace {
QNetworkRequest request(const QString& url) {
    QNetworkRequest r{QUrl(url)};
    r.setTransferTimeout(6000);
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    return r;
}
} // namespace

void Desktop::refreshPolicy() {
    const auto row = managedProvider(settings_.values());
    const auto url = managementUrl(row, "updates");
    if (url.isEmpty() || quitting_)
        return;
    auto* manager = new QNetworkAccessManager(this);
    auto* response = manager->get(request(url));
    response->setReadBufferSize(4097);
    QTimer::singleShot(8000, response, &QNetworkReply::abort);
    const auto generation = organizationGeneration_;
    connect(response, &QNetworkReply::finished, this, [this, manager, response, row, url, generation] {
        manager->deleteLater();
        if (quitting_ || generation != organizationGeneration_ ||
            managementUrl(managedProvider(settings_.values()), "updates") != url)
            return;
        const auto old = updateStatus();
        const bool legacy = response->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404;
        const bool received =
            response->error() == QNetworkReply::NoError && response->bytesAvailable() <= 4096;
        const auto policy =
            received ? QJsonDocument::fromJson(response->readAll()).object() : QJsonObject{};
        const bool fresh = validPolicy(policy);
        if (fresh)
            savePolicy(root_, row["id"].toString(), policy);
        // Older config servers do not expose policy. On transient errors keep the
        // last known restrictions and never assume a new work install is unrestricted.
        policyReady_ = fresh || legacy || old["policyChecked"].toInteger() > 0;
        const auto current = updateStatus();
        const bool priority = current["belowMinimum"].toBool();
        const bool entering =
            !old["eligible"].toBool() && (!old["policyPending"].toBool() ||
                                          settings_.values()["updateOnStartup"].toBool() || priority);
        if (current["eligible"].toBool() && (entering || (priority && !old["belowMinimum"].toBool())) &&
            updateInstalled())
            updateTimer_.start(10000);
        server_.notify("status", status());
        if (fresh)
            reportTimer_.start(500);
    });
}

void Desktop::sendHealth() {
    if (quitting_ || healthReply_)
        return;
    const auto row = managedProvider(settings_.values());
    const auto installation = reportingID(root_, row);
    if (installation.isEmpty())
        return;
    if (!idleForProviderChange()) {
        reportTimer_.start(10000);
        return;
    }
    const auto identity = row["litellm"].toObject();
    const auto account = diagnosticReporter(identity);
    const auto organization = identity["organization"].toString();
    const auto update = releaseStatus(root_, settings_.values());
    const auto keys = keys_.status();
    const auto groups = history_.pendingUsage(installation);
    const auto enrollment = organizationStatus();
    const auto mic = deviceSnapshot()["microphoneOrder"].toArray();
    QJsonObject body{{"schema", 1},
                     {"installation", installation},
                     {"version", KOL_VERSION},
                     {"revision", update["revision"]},
                     {"platform", QSysInfo::kernelType()},
                     {"channel", update["channel"]},
                     {"cohort", update["cohort"]},
                     {"update", update["pinned"].toBool() ? QJsonValue("pinned") : update["lastResult"]},
                     {"enrollment", enrollment["pending"].toBool() ? "pending"
                                    : organizationError_.isEmpty() ? "connected"
                                                                   : "error"},
                     {"microphone", mic.isEmpty() ? "missing" : "ready"},
                     {"shortcuts", !keys["error"].toString().isEmpty()     ? "missing"
                                   : keys["assigned"].toObject().isEmpty() ? "unknown"
                                                                           : "ready"},
                     {"credential", credentialHealth_},
                     {"usage", groups}};
    static const QRegularExpression label(QStringLiteral(R"(\A[A-Za-z0-9_.@+-]{1,128}\z)"));
    if (!account.isEmpty() && (organization.isEmpty() || label.match(organization).hasMatch())) {
        body["account"] = account;
        body["organization"] = organization;
    }
    auto* manager = new QNetworkAccessManager(this);
    auto* response = manager->post(request(managementUrl(row, "health")),
                                   QJsonDocument(body).toJson(QJsonDocument::Compact));
    healthReply_ = response;
    response->setReadBufferSize(1024);
    QTimer::singleShot(8000, response, &QNetworkReply::abort);
    connect(response, &QNetworkReply::finished, this, [this, manager, response, groups, installation] {
        manager->deleteLater();
        healthReply_ = nullptr;
        if (quitting_ || installation != reportingID(root_, managedProvider(settings_.values())))
            return;
        const auto statusCode = response->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        legacyStats_ = statusCode == 404 || statusCode == 405;
        const bool sent = statusCode == 204 && response->error() == QNetworkReply::NoError;
        if (sent && !groups.isEmpty())
            history_.acknowledgeUsage(installation, groups);
        healthState_ = sent ? "received" : legacyStats_ ? "legacy" : "unavailable";
        saveReportResult(root_, managedProvider(settings_.values())["id"].toString(), "health",
                         healthState_, statusCode);
        server_.notify("status", status());
        reportTimer_.start(sent && !groups.isEmpty() && !history_.pendingUsage(installation, 1).isEmpty()
                               ? 3000
                               : (sent || legacyStats_ ? 15 : 5) * 60000);
    });
}
} // namespace kol
