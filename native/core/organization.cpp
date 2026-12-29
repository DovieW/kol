#include "organization.h"
#include "settings.h"
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSet>
#include <QTimer>
#include <algorithm>

namespace kol {
namespace {
bool validUrl(const QString& value) {
    const QUrl url(value, QUrl::StrictMode);
    return !customId(value).isEmpty() && !url.authority().contains('@') && url.port() != 0;
}

QString parseModels(const QJsonValue& value, QJsonArray& rows) {
    if (!value.isArray() || value.toArray().size() > 64)
        return "Check the organization’s model lists.";
    QSet<QString> seen;
    for (const auto& item : value.toArray()) {
        const auto model = item.toString();
        if (!validCustomModel(model) || seen.contains(model))
            return "The organization returned an invalid or repeated model.";
        rows.append(QJsonObject{{"id", model}, {"label", ""}});
        seen.insert(model);
    }
    return {};
}

void retainSelections(const QJsonObject& settings, const QString& provider, bool speech,
                      const QJsonArray& previous, QJsonArray& rows) {
    // A profile or rule can still have an explicit selection the service
    // stopped suggesting. Keep that alias without accumulating every old model.
    QSet<QString> used;
    const auto collect = [&](const QJsonObject& item) {
        if (item[speech ? "provider" : "cleanupProvider"] == provider)
            used.insert(item[speech ? "model" : "cleanupModel"].toString());
        if (speech)
            for (const auto& word : item["vocabulary"].toArray())
                used.insert(word.toObject()["model"].toString());
    };
    collect(settings);
    for (const auto* group : {"profiles", "cleanupProfiles", "appRules", "siteRules"})
        for (const auto& item : settings[group].toArray()) {
            const auto obj = item.toObject();
            collect(obj.contains("values") ? obj["values"].toObject() : obj);
        }
    for (const auto& value : rows)
        used.remove(value.toObject()["id"].toString());
    for (const auto& value : previous)
        if (used.contains(value.toObject()["id"].toString()))
            rows.append(value);
}

QJsonArray replaceWorkRow(const QJsonObject& settings, const QJsonObject& row) {
    auto rows = settings["customProviders"].toArray();
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).toObject()["id"] == row["id"]) {
            rows.replace(i, row);
            return rows;
        }
    }
    rows.append(row);
    return rows;
}
} // namespace

QString organizationUrl(QString address) {
    address = address.trimmed();
    while (address.endsWith('/'))
        address.chop(1);
    if (!address.endsWith("/v1/config"))
        address += "/v1/config";
    if (!validUrl(address))
        return {};
    return QUrl(address, QUrl::StrictMode)
        .adjusted(QUrl::NormalizePathSegments)
        .toString(QUrl::FullyEncoded);
}

QString workProviderId(const QString& url) {
    if (url.isEmpty() || organizationUrl(url) != url)
        return {};
    return "custom-work-" + customId(url).mid(7);
}

bool isWorkProvider(const QString& id) {
    return id.startsWith("custom-work-") && validId(id.mid(12));
}

QJsonObject workProvider(const QJsonObject& settings) {
    for (const auto& entry : settings["customProviders"].toArray())
        if (entry.toObject().contains("work"))
            return entry.toObject();
    return {};
}

namespace {
bool validFeatures(const QJsonValue& value) {
    if (value.isUndefined()) return true;
    if (!value.isObject()) return false;
    const auto switches = value.toObject();
    static const QStringList known{"featureFiles", "featureYouTube", "featureMeetings", "featureShared",
        "featureCleanup", "featureRules", "featureCli", "featureMods", "featureBrowser", "featureScreenshots"};
    for (auto it = switches.begin(); it != switches.end(); ++it)
        if (!known.contains(it.key()) || !it.value().isBool()) return false;
    return true;
}
}
QJsonObject managedFeatures(const QJsonObject& settings) {
    const auto work = workProvider(settings)["work"].toObject();
    if (!work.contains("features") && settings["pendingEnrollment"].toObject().isEmpty())
        return {};
    auto policy = work["features"].toObject();
    // Only affirmative grants enable the restricted features, even when
    // a managed installation has an older cache or a partial policy.
    for (auto key : {"featureCli", "featureMods", "featureMeetings", "featureFiles", "featureYouTube"})
        if (!policy.contains(key)) policy.insert(key, false);
    return policy;
}
void enforceFeatures(QJsonObject& settings) {
    const auto switches = managedFeatures(settings);
    for (auto it = switches.begin(); it != switches.end(); ++it)
        settings.insert(it.key(), it.value());
    // A grant only makes screenshot controls available. Capturing still
    // requires independent user consent, even for an explicit app rule.
    if (!settings["featureScreenshots"].toBool(true))
        settings["screenEnabled"] = false;
}
QString validateWorkProvider(const QJsonObject& row) {
    const auto work = row["work"].toObject();
    const auto url = work["url"].toString();
    const auto id = workProviderId(url);
    const auto name = row["name"].toString();
    if (std::any_of(name.cbegin(), name.cend(),
                    [](QChar ch) { return ch.category() == QChar::Other_Control; }) ||
        id.isEmpty() || id != row["id"] || row["source"] != "local" ||
        work.size() != 4 + int(work.contains("managedKey")) + int(work.contains("features")) ||
        !validFeatures(work["features"]) || (work.contains("features") && !work["sync"].toBool()) ||
        (work.contains("managedKey") && !work["managedKey"].toBool()) || !work["sync"].isBool() ||
        !work["speechPinned"].isBool() || !work["textPinned"].isBool() ||
        row["speech"].toString().isEmpty() || !validUrl(row["base"].toString()) ||
        (QUrl(url).scheme() == "https" && QUrl(row["base"].toString()).scheme() != "https"))
        return "Check the work provider and its organization URL.";
    return {};
}

bool validWorkEdit(const QJsonObject& settings, const QJsonObject& edits) {
    const auto policy = managedFeatures(settings);
    for (auto it = policy.begin(); it != policy.end(); ++it)
        if (edits.contains(it.key()) && edits[it.key()] != it.value()) return false;
    if (!edits.contains("customProviders"))
        return true;
    // A settings window can change local options or disconnect. It may not
    // roll the trusted gateway and models back to an out-of-date snapshot.
    const auto edited = workProvider(edits);
    if (edited.isEmpty())
        return true;
    auto expected = workProvider(settings);
    for (const auto* key : {"litellm", "imageInput"})
        expected.insert(key, edited[key]);
    auto work = expected.value("work").toObject();
    if (!work.contains("features"))
        work["sync"] = edited["work"].toObject()["sync"];
    expected["work"] = work;
    return edited == expected;
}

QJsonObject workDefaults(const QJsonObject& row) {
    QJsonObject patch{{"provider", row["id"]}, {"model", row["speech"]}};
    if (!row["text"].toString().isEmpty()) {
        patch["cleanupProvider"] = row["id"];
        patch["cleanupModel"] = row["text"];
        patch["effort"] = "auto";
        patch["serviceTier"] = "default";
    }
    return patch;
}

void rememberWorkChoices(const QJsonObject& settings, QJsonObject& edits) {
    // A personal model stays pinned even if a later default temporarily matches it.
    if (!edits.contains("model") && !edits.contains("cleanupModel"))
        return;
    auto row = workProvider(edits.contains("customProviders") ? edits : settings);
    if (row.isEmpty())
        return;
    auto work = row["work"].toObject();
    if (edits.contains("model") &&
        edits.value("provider").toString(settings["provider"].toString()) == row["id"])
        work["speechPinned"] = edits["model"] != row["speech"];
    if (edits.contains("cleanupModel") &&
        edits.value("cleanupProvider").toString(settings["cleanupProvider"].toString()) == row["id"])
        work["textPinned"] = edits["cleanupModel"] != row["text"];
    if (row["work"] != work) {
        row["work"] = work;
        edits["customProviders"] =
            replaceWorkRow(edits.contains("customProviders") ? edits : settings, row);
    }
}

QString organizationPatch(const QJsonObject& settings, const QString& url, const QJsonObject& document,
                          bool selectNew, QJsonObject& patch, bool managedKey) {
    patch = {};
    const auto id = workProviderId(url);
    const auto name = document["name"].toString();
    if (id.isEmpty() || document.size() != 5 + int(document.contains("features")) ||
        !validFeatures(document["features"]) || document["version"] != 1 || name.isEmpty() ||
        name != name.trimmed() || !document["gateway"].isString())
        return "The organization returned an invalid configuration.";
    auto row = workProvider(settings);
    const bool first = row.isEmpty();
    if (!first && row["id"] != id)
        return "A different organization is connected. Remove its provider first.";
    if (first)
        row = {
            {"id", id},
            {"source", "local"},
            {"speech", ""},
            {"text", ""},
            {"work",
             QJsonObject{{"url", url}, {"sync", true}, {"speechPinned", false}, {"textPinned", false}}}};
    if (row["work"].toObject()["managedKey"].toBool() && !managedKey &&
        row["base"] != document["gateway"])
        return "The new gateway is missing its organization key. Check with your administrator.";
    row["base"] = document["gateway"];
    row["name"] = name;
    auto work = row["work"].toObject();
    if (managedKey)
        work["managedKey"] = true;
    else
        work.remove("managedKey");
    if (document.contains("features"))
        work["features"] = document["features"];
    else if (work.contains("features"))
        return "Organization feature settings are missing. Keeping the last policy.";
    work["sync"] = true;
    row["work"] = work;
    auto next = settings;
    for (const bool speech : {true, false}) {
        const QString key = speech ? "speech" : "text";
        QJsonArray models;
        if (auto error = parseModels(document[speech ? "speech" : "cleanup"], models); !error.isEmpty())
            return error;
        if (models.isEmpty()) {
            if (speech)
                return "The organization must provide a dictation model.";
            // An omitted cleanup recommendation leaves an existing local choice intact.
            continue;
        }
        const auto current = row[key].toString();
        const auto suggested = models.first().toObject()["id"].toString();
        const auto providerKey = speech ? "provider" : "cleanupProvider";
        const auto modelKey = speech ? "model" : "cleanupModel";
        if (!first && settings[providerKey] == id && settings[modelKey] == current &&
            !work[key + "Pinned"].toBool() && current != suggested)
            next[modelKey] = suggested;
        if (!speech && suggested != current)
            row.remove("imageInput");
        retainSelections(next, id, speech, row[key + "Models"].toArray(), models);
        row[key] = suggested;
        row[key + "Models"] = models;
    }
    if (auto error = validateCustomProvider(row); !error.isEmpty())
        return error;
    if (first && selectNew) {
        patch = workDefaults(row);
    } else {
        for (const auto* key : {"model", "cleanupModel"})
            if (next[key] != settings[key])
                patch[key] = next[key];
    }
    const auto features = work["features"].toObject();
    for (auto it = features.begin(); it != features.end(); ++it)
        if (settings[it.key()] != it.value()) patch[it.key()] = it.value();
    patch["customProviders"] = replaceWorkRow(settings, row);
    return {};
}

void fetchOrganization(QObject* owner, const QString& url, OrganizationReply done) {
    if (workProviderId(url).isEmpty())
        return done("Enter an HTTPS organization URL without credentials, query or fragment.", {}, {});
    // This request is independent of provider traffic and carries no user identity.
    auto* network = new QNetworkAccessManager(owner);
    QNetworkRequest request{QUrl(url)};
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("X-Kol-Managed-Key", "1");
    request.setRawHeader("X-Kol-Features", "1");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    auto* reply = network->get(request);
    constexpr int limit = 64 * 1024;
    reply->setReadBufferSize(limit + 1);
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > limit)
            reply->abort();
    });
    QTimer::singleShot(8000, reply, [reply] {
        if (!reply->isFinished())
            reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, owner, [network, reply, done = std::move(done)] {
        network->deleteLater();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 403)
            return done(
                "Organization access denied. Check your work network or contact your administrator.", {},
                {});
        if (reply->error() != QNetworkReply::NoError ||
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            return done("Could not load organization settings. Check the URL and connection.", {}, {});
        const auto type = reply->header(QNetworkRequest::ContentTypeHeader).toString().section(';', 0, 0);
        if (reply->bytesAvailable() > limit || type.trimmed().toLower() != "application/json")
            return done("The organization returned an unexpected response.", {}, {});
        const auto body = QJsonDocument::fromJson(reply->readAll());
        if (!body.isObject())
            return done("The organization returned invalid JSON.", {}, {});
        auto doc = body.object();
        QByteArray key;
        if (doc.contains("gatewayKey")) {
            key = doc.take("gatewayKey").toString().toUtf8();
            if (key.isEmpty() || key.size() > 2048 ||
                std::any_of(key.begin(), key.end(), [](char c) { return c < '!' || c > '~'; }))
                return done("The organization returned an invalid gateway key.", {}, {});
        }
        done({}, doc, key);
    });
}
} // namespace kol
