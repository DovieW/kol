#include "management.h"
#include "deployment.h"
#include "organization.h"
#include "profiles.h"
#include "providers/litellm.h"
#include "settings.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QUrl>
#include <QVersionNumber>

namespace kol {
QJsonObject managedProvider(const QJsonObject& prefs) {
    auto row = workProvider(prefs);
    const auto pending = prefs["pendingEnrollment"].toObject();
    if (!row.isEmpty() || pending.isEmpty())
        return row;
    const auto url = pending["url"].toString();
    row = {{"id", workProviderId(url)}, {"work", QJsonObject{{"sync", true}, {"url", url}}}};
    if (!pending["noIdentity"].toBool()) {
        const auto customer = pending["customer"].toString();
        QJsonObject identity{{"identity", customer.isEmpty() ? "username" : "custom"}};
        if (!customer.isEmpty())
            identity["id"] = customer;
        if (!pending["organization"].toString().isEmpty())
            identity["organization"] = pending["organization"];
        row["litellm"] = identity;
    }
    return row;
}

QString managementUrl(const QJsonObject& provider, const QString& path) {
    const auto work = provider["work"].toObject();
    const auto url = work["url"].toString();
    const auto id = provider["id"].toString();
    QUrl endpoint(url);
    if (id.isEmpty() || !work["sync"].toBool() || workProviderId(url) != id ||
        endpoint.scheme() != "https" || !endpoint.path().endsWith("/v1/config"))
        return {};
    endpoint.setPath(endpoint.path().chopped(6) + path);
    return endpoint.toString();
}

bool sharingStats(const QString& root, const QJsonObject& provider) {
    return !managementUrl(provider, "health").isEmpty() &&
           QSettings(root + "/stats.ini", QSettings::IniFormat).value("provider").toString() ==
               provider["id"].toString();
}
QString reportingID(const QString& root, const QJsonObject& provider) {
    if (!sharingStats(root, provider))
        return {};
    const auto identity = provider["litellm"].toObject();
    // A new account must never inherit another account's pending reports.
    const auto scope =
        QCryptographicHash::hash(provider["id"].toString().toUtf8() + '\0' +
                                     QJsonDocument(identity).toJson(QJsonDocument::Compact) + '\0' +
                                     diagnosticReporter(identity).toUtf8(),
                                 QCryptographicHash::Sha256)
            .toHex();
    QSettings file(root + "/stats.ini", QSettings::IniFormat);
    auto id = file.value("installation").toString();
    if (!validId(id) || file.value("scope").toByteArray() != scope) {
        id = newId();
        file.setValue("installation", id);
        file.setValue("scope", scope);
        file.sync();
        if (file.status() != QSettings::NoError)
            return {};
    }
    return id;
}
QString setSharing(const QString& root, const QJsonObject& provider, bool enabled) {
    if (managementUrl(provider, "health").isEmpty())
        return "Check your work connection.";
    QSettings file(root + "/stats.ini", QSettings::IniFormat);
    if (!enabled) {
        file.remove("installation");
        file.remove("scope");
    }
    file.setValue("provider", enabled ? provider["id"].toString() : QString{});
    file.sync();
    return file.status() == QSettings::NoError ? QString{}
                                               : QString("Could not save the reporting preference.");
}

namespace {
QString stableSource(const QString& value) {
    // Match Resolve-KolReleaseUrl in the bundled Windows bootstrap. Never
    // accept a URL containing credentials, whitespace, a query or a fragment.
    static const QRegularExpression invalid(R"([\s\\])");
    const QUrl url(value, QUrl::StrictMode);
    if (value.size() > 2048 || value.contains(invalid) || !url.isValid() || url.scheme() != "https" ||
        url.host().isEmpty() || url.port() == 0 || url.authority().contains('@') || url.hasQuery() ||
        url.hasFragment())
        return {};
    auto base = url.toString(QUrl::FullyEncoded);
    while (base.endsWith('/'))
        base.chop(1);
    return base;
}
} // namespace
QString saveReleaseSource(const QString& root, const QString& value, bool reset) {
    const auto path = root + "/release-url.txt";
    if (reset && !value.isEmpty())
        return "Choose a trusted URL or --reset.";
    if (reset)
        return !QFileInfo::exists(path) || QFile::remove(path)
                   ? QString{}
                   : QString("Cannot reset the release source.");
    const auto base = stableSource(value).toUtf8();
    if (base.isEmpty())
        return "Use a trusted HTTPS releases URL without credentials, query or fragment.";
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(base) != base.size() || !file.commit())
        return "Cannot save the release source.";
    return {};
}
QJsonObject releaseSource(const QString& root, bool content) {
#ifdef Q_OS_WIN
    QFile file(root + "/release-url.txt");
    const bool custom = file.exists();
    const auto base = !custom                          ? QString("https://github.com/DovieW/kol/releases")
                      : file.open(QIODevice::ReadOnly) ? stableSource(QString::fromUtf8(file.read(2049)))
                                                       : QString{};
    QJsonObject info{{"custom", custom},
                     {"valid", !base.isEmpty()},
                     {"host", QUrl(base).host()},
                     {"preview", "github.com/DovieW/kol/actions"}};
    if (content)
        info["stable"] = base;
    return info;
#else
    Q_UNUSED(root)
    Q_UNUSED(content)
#ifdef Q_OS_MACOS
    return {{"feed", "https://github.com/DovieW/kol/releases/latest/download/appcast.xml"}};
#else
    return {{"method", "package manager"}};
#endif
#endif
}

void saveReportResult(const QString& root, const QString& provider, const QString& kind,
                      const QString& state, int httpStatus, bool manual) {
    if (!isWorkProvider(provider))
        return;
    QSettings file(root + "/stats.ini", QSettings::IniFormat);
    QJsonObject result{{"at", QDateTime::currentMSecsSinceEpoch()},
                       {"state", state},
                       {"submission", manual ? "manual" : "automatic"}};
    if (httpStatus > 0)
        result["httpStatus"] = httpStatus;
    file.setValue("results/" + provider + "/" + kind,
                  QJsonDocument(result).toJson(QJsonDocument::Compact));
}
QJsonValue lastReportResult(const QString& root, const QString& provider, const QString& kind) {
    if (!isWorkProvider(provider))
        return QJsonValue::Null;
    QSettings file(root + "/stats.ini", QSettings::IniFormat);
    const auto value =
        QJsonDocument::fromJson(file.value("results/" + provider + "/" + kind).toByteArray()).object();
    // Only return the receipt fields Kol writes, even for a manually edited INI file.
    if (!value.value("at").isDouble() || !value.value("state").isString())
        return QJsonValue::Null;
    return subset(value, {"at", "state", "httpStatus", "submission"});
}
bool belowVersion(const QString& version, const QString& target) {
    return !target.isEmpty() && QVersionNumber::fromString(version) < QVersionNumber::fromString(target);
}
bool validPolicy(const QJsonObject& policy) {
    static const QRegularExpression version(QStringLiteral(R"(\A[0-9]{1,4}\.[0-9]{1,4}\.[0-9]{1,4}\z)"));
    for (const auto* name : {"minimum", "recommended"})
        if (!policy[name].isString() ||
            (!policy[name].toString().isEmpty() && !version.match(policy[name].toString()).hasMatch()))
            return false;
    const auto target = policy["recommended"].toString();
    const int rollout = policy["rollout"].toInt(-1);
    return policy.size() == 6 && policy["schema"] == 1 && policy["paused"].isBool() &&
           policy["channel"].isString() &&
           QStringList{"", "stable", "preview"}.contains(policy["channel"].toString()) && rollout >= 0 &&
           rollout <= 100 && (target.isEmpty() || !belowVersion(target, policy["minimum"].toString()));
}
void savePolicy(const QString& root, const QString& provider, const QJsonObject& policy) {
    if (provider.isEmpty() || !validPolicy(policy))
        return;
    QSettings file(root + "/updates.ini", QSettings::IniFormat);
    file.setValue("policy/" + provider, QJsonDocument(policy).toJson(QJsonDocument::Compact));
    file.setValue("policyTime/" + provider, QDateTime::currentMSecsSinceEpoch());
}
void initializeUpdates(const QString& root) {
    QSettings file(root + "/updates.ini", QSettings::IniFormat);
    if (!file.contains("cohort"))
        file.setValue("cohort", QRandomGenerator::global()->bounded(100));
    const auto previous = file.value("installed").toString();
    const auto revision = file.value("installedRevision").toString();
    const bool changed = previous != KOL_VERSION || (!revision.isEmpty() && revision != KOL_REVISION);
    const bool restoring = file.value("restoring").toBool();
    if (!previous.isEmpty() && changed) {
        const bool rollback =
            belowVersion(KOL_VERSION, previous) || (restoring && previous == KOL_VERSION);
        file.setValue("pinned", rollback);
        file.setValue("lastResult", rollback ? "rollback" : "installed");
        file.setValue("checkedAt", QDateTime::currentMSecsSinceEpoch());
#ifdef Q_OS_MACOS
        if (!rollback && previous == file.value("candidateVersion").toString() &&
            revision == file.value("candidateRevision").toString()) {
            file.setValue("seal", file.value("candidateSeal"));
            file.setValue("backupVersion", previous);
        }
        file.remove("candidateVersion");
        file.remove("candidateRevision");
        file.remove("candidateSeal");
#endif
    } else if (restoring) {
        // The helper relaunched the original build. Leave the previous hold unchanged.
        file.setValue("lastResult", "failed");
    }
    file.remove("restoring");
    file.setValue("installed", KOL_VERSION);
    file.setValue("installedRevision", KOL_REVISION);
    file.remove("previous");
    QFile receipt(root + "/Restore/previous.json");
    if (receipt.size() < 2048 && receipt.open(QIODevice::ReadOnly)) {
        const auto data = QJsonDocument::fromJson(receipt.readAll()).object();
        const auto prior = data["version"].toString();
        const auto hash = data["sha256"].toString();
        const auto revision = data["revision"].toString();
        const bool verifiedName = QRegularExpression("^[0-9a-fA-F]{64}$").match(hash).hasMatch();
        const bool earlier = belowVersion(prior, KOL_VERSION) ||
                             (prior == KOL_VERSION && !revision.isEmpty() && revision != KOL_REVISION);
        // 4.2.22 is the first release that can load the startup preferences
        // in a 4.3 settings file. Keep this in sync with Read-KolReceipt.
        if (earlier && QRegularExpression("^[0-9]+[.][0-9]+[.][0-9]+$").match(prior).hasMatch() &&
            !belowVersion(prior, "4.2.22") && verifiedName &&
            QFileInfo::exists(root + "/Restore/" + hash + ".exe"))
            file.setValue("previous", prior);
    }
#ifdef Q_OS_MACOS
    const auto seal = file.value("seal").toString();
    const auto version = file.value("backupVersion").toString();
    if (QRegularExpression("^[a-fA-F0-9]{40}$").match(seal).hasMatch() && !version.isEmpty() &&
        belowVersion(version, KOL_VERSION) &&
        QFileInfo::exists(root + "/Restore/" + seal + ".app/Contents/Info.plist"))
        file.setValue("previous", version);
#endif
}
QJsonObject releaseStatus(const QString& root, const QJsonObject& prefs) {
    QSettings file(root + "/updates.ini", QSettings::IniFormat);
    const auto provider = managedProvider(prefs);
    const auto id = provider["id"].toString();
    auto policy = QJsonDocument::fromJson(file.value("policy/" + id).toByteArray()).object();
    if (managementUrl(provider, "updates").isEmpty() || !validPolicy(policy))
        policy = {};
    const auto minimum = policy["minimum"].toString();
    const auto recommended = policy["recommended"].toString();
    const auto managed = policy["channel"].toString();
    const auto local = file.value("channel") == "preview" ? "preview" : "stable";
    const auto cohort = qBound(0, file.value("cohort", 99).toInt(), 99);
    const auto rollout = policy["rollout"].toInt(100);
    const bool priority = belowVersion(KOL_VERSION, minimum);
    const bool pinned = file.value("pinned").toBool();
    const bool paused = policy["paused"].toBool();
    const bool externallyManaged = Deployment::current().externalUpdates;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    const bool supported = !externallyManaged;
#else
    const bool supported = false;
#endif
    return {{"version", KOL_VERSION},
            {"revision", QStringLiteral(KOL_REVISION).left(12)},
            {"minimum", minimum},
            {"recommended", recommended},
            {"belowMinimum", priority},
            {"behind", belowVersion(KOL_VERSION, recommended)},
            {"supported", supported},
            {"externallyManaged", externallyManaged},
            {"pinned", pinned},
            {"cohort", cohort},
            {"rollout", rollout},
            {"paused", paused},
            {"channel", managed.isEmpty() ? QString::fromLatin1(local) : managed},
            {"managedChannel", !managed.isEmpty()},
            {"previous", file.value("previous").toString()},
            {"auto", prefs["autoUpdate"].toBool()},
            {"eligible", supported && !paused && !pinned && (priority || cohort < rollout)},
            {"policyChecked", policy.isEmpty() ? 0LL : file.value("policyTime/" + id).toLongLong()},
            {"checkedAt", file.value("checkedAt").toLongLong()},
            {"lastResult", file.value("lastResult", supported ? "unknown" : "manual").toString()}};
}
} // namespace kol
