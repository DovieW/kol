#include "setup.h"
#include "import.h"
#include "organization.h"
#include "profiles.h"
#include "providers/litellm.h"
#include "providers/network_proxy.h"
#include "settings.h"
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSettings>

namespace kol {
QString parseSetup(const QStringList& args, SetupOptions& o) {
    QString wait;
    QHash<QString, QString*> fields{{"--from", &o.folder},
                                    {"--gateway", &o.gateway},
                                    {"--config-url", &o.configUrl},
                                    {"--diagnostics", &o.diagnostics},
                                    {"--sharing", &o.sharing},
                                    {"--name", &o.name},
                                    {"--speech", &o.speech},
                                    {"--text", &o.text},
                                    {"--organization", &o.organization},
                                    {"--customer-id", &o.customer},
                                    {"--providers", &o.providers},
                                    {"--import", &o.migration},
                                    {"--cleanup", &o.cleanup},
                                    {"--startup-method", &o.startupMethod},
                                    {"--update-channel", &o.updateChannel},
                                    {"--update-on-startup", &o.updateOnStartup},
                                    {"--show-at-login", &o.showAtLogin},
                                    {"--close-to-tray", &o.closeToTray},
                                    {"--cli", &o.cli},
                                    {"--start-at-login", &o.startup}};
    QHash<QString, bool*> switches{{"--apply", &o.apply},
                                   {"--key-stdin", &o.keyStdin},
                                   {"--optional-config", &o.optionalConfig},
                                   {"--no-identity", &o.noIdentity},
                                   {"--no-audio", &o.noAudio},
                                   {"--disable-kolboo", &o.disableKolboo},
                                   {"--show", &o.show},
                                   {"--restart", &o.restart}};
    fields.insert("--wait-seconds", &wait);
    fields.insert("--network-proxy", &o.proxy);
    fields.insert("--proxy-bypass", &o.bypass);
    QSet<QString> seen;
    for (int i = 0; i < args.size(); ++i) {
        const auto arg = args[i];
        if (seen.contains(arg))
            return "Each setup option can be supplied only once.";
        seen.insert(arg);
        if (auto* toggle = switches.value(arg))
            *toggle = true;
        else if (auto* value = fields.value(arg)) {
            const auto next = args.value(++i);
            if (next.trimmed().isEmpty() || next.startsWith("--"))
                return "Missing setup option value.";
            *value = next;
        } else
            return "Unknown setup option. See kol setup --help. Supply keys only through --key-stdin.";
    }
    if (!QStringList{"auto", "all", "settings", "history", "none"}.contains(o.migration) ||
        !QStringList{"auto", "import", "keep", "gateway"}.contains(o.providers) ||
        !QStringList{"keep", "on", "off"}.contains(o.cleanup) ||
        !QStringList{"keep", "native", "gitbash"}.contains(o.startupMethod) ||
        !QStringList{"keep", "on", "off"}.contains(o.updateOnStartup) ||
        !QStringList{"keep", "on", "off"}.contains(o.showAtLogin) ||
        !QStringList{"keep", "on", "off"}.contains(o.closeToTray) ||
        !QStringList{"keep", "on", "off"}.contains(o.cli) ||
        !QStringList{"keep", "on", "off"}.contains(o.startup))
        return "Invalid setup mode. See kol setup --help.";
    if (!wait.isEmpty()) {
        bool valid = false;
        o.waitSeconds = wait.toInt(&valid);
        if (!valid || o.waitSeconds < 0 || o.waitSeconds > 3600 || !o.disableKolboo)
            return "Use --wait-seconds 0 to 3600 with --disable-kolboo.";
    }
    if (!o.diagnostics.isEmpty() && (o.configUrl.isEmpty() ||
                                     (o.diagnostics != "auto" && o.diagnostics != "on" && o.diagnostics != "off")))
        return "Use --diagnostics auto, on or off with --config-url.";
    if (!o.updateChannel.isEmpty() && o.updateChannel!="stable" && o.updateChannel!="preview")
        return "Choose stable or preview for --update-channel.";
    if (!o.sharing.isEmpty() && (o.configUrl.isEmpty() || (o.sharing!="on" && o.sharing!="off" && o.sharing!="auto")))
        return "Use --sharing auto, on or off with --config-url.";
    if (o.optionalConfig && (!o.apply || o.configUrl.isEmpty()))
        return "Use --optional-config with --config-url and --apply.";
    if (o.show && !o.restart)
        return "Use --show with --restart.";
    if (o.keyStdin && !o.apply)
        return "Use --key-stdin with --apply.";
    if (QStringList{"auto", "keep", "direct", "system"}.contains(o.proxy)) {
        if (!o.bypass.isEmpty())
            return "Use --proxy-bypass with a manual proxy URL.";
    } else if (auto error =
                   validateNetworkProxy({{"mode", "manual"}, {"url", o.proxy}, {"bypass", o.bypass}});
               !error.isEmpty())
        return error;
    if (o.gateway.isEmpty() && o.configUrl.isEmpty()) {
        if (o.keyStdin || o.noIdentity || !o.name.isEmpty() || !o.speech.isEmpty() || !o.text.isEmpty() ||
            !o.organization.isEmpty() || !o.customer.isEmpty() || o.providers == "gateway")
            return "Specify --gateway or --config-url with the gateway options.";
    } else {
        if (o.providers != "auto" && o.providers != "gateway")
            return "A gateway replaces provider import. Omit --providers or use gateway.";
        if (o.noIdentity && (!o.organization.isEmpty() || !o.customer.isEmpty()))
            return "Do not supply a customer or organization with --no-identity.";
        o.providers = "gateway";
        if (!o.configUrl.isEmpty()) {
            if (!o.gateway.isEmpty() || !o.name.isEmpty() || !o.speech.isEmpty() || !o.text.isEmpty())
                return "--config-url supplies the gateway, name and models. Omit their individual options.";
            o.configUrl = organizationUrl(o.configUrl);
            if (o.configUrl.isEmpty())
                return "Use an HTTPS organization URL without credentials, a query or a fragment.";
            return {};
        }
        if (o.cleanup == "on" && o.text.isEmpty())
            return "Choose a gateway text model with --text to enable cleanup.";
        while (o.gateway.endsWith('/'))
            o.gateway.chop(1);
        if (customId(o.gateway).isEmpty())
            return "Use an HTTPS gateway base URL without credentials, a query or a fragment.";
        if (o.speech.isEmpty())
            o.speech = "gpt-transcribe";
    }
    return {};
}

namespace {
void selectModel(QJsonObject& row, const QString& key, const QString& alias) {
    if (alias.isEmpty())
        return;
    if (row.value(key).toString().isEmpty()) {
        row[key] = alias;
        return;
    }
    if (customModelEnabled(row, key, alias))
        return;
    auto models = row[key + "Models"].toArray();
    if (models.isEmpty())
        models.append(QJsonObject{{"id", row[key]}, {"label", ""}});
    models.append(QJsonObject{{"id", alias}, {"label", ""}});
    row[key + "Models"] = models;
}

// Keep existing records and keys available for old history. An explicit gateway
// also has to win over the active profile, cleanup presets and rule overrides.
void route(QJsonObject& values, const SetupOptions& o, const QString& id, bool global) {
    if (global || values.contains("provider")) {
        values["provider"] = id;
        values["model"] = o.speech;
    }
    if (!o.text.isEmpty() && (global || values.contains("cleanupProvider"))) {
        values["cleanupProvider"] = id;
        values["cleanupModel"] = o.text;
        values["effort"] = "auto";
        values["serviceTier"] = "default";
    }
    if ((global || values.contains("cleanup")) && (o.text.isEmpty() || o.cleanup != "keep"))
        values["cleanup"] = o.cleanup == "on";
}

QString setIdentity(const SetupOptions& o, QJsonObject& row, QJsonObject& report) {
    if (o.noIdentity)
        row.remove("litellm");
    else {
        QJsonObject identity;
        if (o.customer.isEmpty()) {
            if (liteLLMUsername().isEmpty())
                return "Set a printable LiteLLM ID with --customer-id.";
            identity["identity"] = "username";
        } else
            identity = {{"identity", "custom"}, {"id", o.customer}};
        if (!o.organization.isEmpty())
            identity["organization"] = o.organization;
        row["litellm"] = identity;
    }
    report["identity"] = o.noIdentity ? "none" : o.customer.isEmpty() ? "username" : "custom";
    return {};
}

QString installWorkProvider(const SetupOptions& o, SetupPlan& plan) {
    auto& next = plan.settings;
    const bool first = workProvider(next).isEmpty();
    QJsonObject patch;
    if (auto error =
            organizationPatch(next, o.configUrl, o.organizationConfig, true, patch, o.managedKey);
        !error.isEmpty())
        return error;
    auto providers = patch["customProviders"].toArray();
    plan.gatewayId = workProviderId(o.configUrl);
    for (int i = 0; i < providers.size(); ++i) {
        auto row = providers.at(i).toObject();
        if (row["id"] != plan.gatewayId)
            continue;
        if (first || o.noIdentity || !o.customer.isEmpty() || !o.organization.isEmpty()) {
            if (auto issue = setIdentity(o, row, plan.summary); !issue.isEmpty())
                return issue;
            providers.replace(i, row);
        }
        if (row["text"].toString().isEmpty()) {
            if (o.cleanup == "on")
                return "The organization must supply a cleanup model to enable cleanup.";
            if (first)
                patch["cleanup"] = false;
        }
        plan.summary["organizationName"] = row["name"];
        plan.summary["gatewayUrl"] = row["base"];
        plan.summary["speech"] = row["speech"];
        plan.summary["text"] = row["text"];
        break;
    }
    patch["customProviders"] = providers;
    for (auto it = patch.begin(); it != patch.end(); ++it)
        next[it.key()] = it.value();
    next["sourceChosen"] = true;
    if (o.cleanup != "keep")
        next["cleanup"] = o.cleanup == "on";
    plan.summary["gateway"] = true;
    plan.summary["organizationSync"] = true;
    plan.summary["newEnrollment"] = first;
    if ((o.diagnostics == "on" || (o.diagnostics == "auto" && next["diagnosticsProvider"].toString().isEmpty())) &&
        o.configUrl.startsWith("https://", Qt::CaseInsensitive))
        next["diagnosticsProvider"] = plan.gatewayId;
    plan.summary["diagnosticsEnabled"] = next["diagnosticsProvider"] == plan.gatewayId;
    plan.summary["managedKey"] = o.managedKey;
    return {};
}

QString installGateway(const SetupOptions& o, SetupPlan& plan) {
    auto& next = plan.settings;
    const auto id = customId(o.gateway);
    plan.gatewayId = id;
    auto providers = next["customProviders"].toArray();
    int index = 0;
    while (index < providers.size() && providers.at(index).toObject()["id"] != id)
        ++index;
    auto row = index < providers.size() ? providers.at(index).toObject() : QJsonObject{};
    if (row.isEmpty()) {
        row = {{"id", id},          {"base", o.gateway}, {"name", "AI gateway"},
               {"source", "local"}, {"speech", ""},      {"text", ""}};
    } else if (row["source"] != "local")
        return "This gateway is managed by Desktop Mods. Choose a direct provider first.";
    if (!o.name.isEmpty())
        row["name"] = o.name;
    selectModel(row, "speech", o.speech);
    selectModel(row, "text", o.text);
    if (auto issue = setIdentity(o, row, plan.summary); !issue.isEmpty())
        return issue;
    if (auto issue = validateCustomProvider(row); !issue.isEmpty())
        return issue;
    if (index == providers.size())
        providers.append(row);
    else
        providers.replace(index, row);
    next["customProviders"] = providers;
    next["sourceChosen"] = true;
    route(next, o, id, true);
    int changed = 0;
    for (QString group : {"profiles", "cleanupProfiles", "appRules", "siteRules"}) {
        auto rows = next[group].toArray();
        const bool nested = group.endsWith("Profiles", Qt::CaseInsensitive);
        for (int i = 0; i < rows.size(); ++i) {
            auto item = rows.at(i).toObject();
            auto values = nested ? item["values"].toObject() : item;
            const auto before = values;
            route(values, o, id, false);
            if (before == values)
                continue;
            if (nested)
                item["values"] = values;
            else
                item = values;
            rows.replace(i, item);
            ++changed;
        }
        next[group] = rows;
    }
    plan.summary["routesUpdated"] = changed;
    plan.summary["gateway"] = true;
    return {};
}

void copyCounts(QJsonObject& into, const QJsonObject& summary) {
    for (const auto* field : {"entries", "audioFiles", "audioBytes", "duplicates", "unsupportedAudio",
                              "missingAudio", "words", "skipped", "unsupported", "addedProviders",
                              "updatedProviders", "expired", "invalidNames", "edits", "skippedTrust"})
        if (summary.contains(field))
            into[field] = summary[field];
}
} // namespace

void initializeReporting(const QString& root, const QString& id) {
    QSettings file(root + "/stats.ini", QSettings::IniFormat);
    if (isWorkProvider(id) && !file.contains("provider"))
        file.setValue("provider", id);
}

SetupOptions resumeEnrollment(const QJsonObject& pending) {
    SetupOptions o;
    o.configUrl = pending["url"].toString();
    o.diagnostics = pending["diagnostics"].toString();
    o.cleanup = pending["cleanup"].toString("keep");
    o.organization = pending["organization"].toString();
    o.customer = pending["customer"].toString();
    o.noIdentity = pending["noIdentity"].toBool();
    o.migration = "none";
    o.proxy = "keep";
    o.providers = "gateway";
    return o;
}

QString planSetup(const QString& root, const QJsonObject& current, const SetupOptions& o,
                  SetupPlan& plan) {
    plan = {};
    plan.settings = current;
    auto& next = plan.settings;
    auto& sel = plan.selection;
    auto& report = plan.summary;
    const auto folder = o.folder.isEmpty() ? kolbooFolder() : o.folder;
    const QFileInfo source(folder);
    if (!o.folder.isEmpty() && (!source.isDir() || source.isSymLink()))
        return "Choose a valid Kolboo folder.";
    const auto done = current["setupImports"].toArray();
    auto completed = done;
    const bool automatic = o.migration == "auto";
    const auto select = [&](const QString& group, const QString& kind) {
        if (automatic)
            return !done.contains(group);
        return o.migration == "all" || o.migration == kind;
    };
    const bool prefs = select("settings", "settings");
    const bool history = select("history", "history") && current["keepText"].toBool();
    const bool audio = select("audio", "history") && current["keepAudio"].toBool() && !o.noAudio;
    const bool providers =
        o.providers == "import" || (o.providers == "auto" && prefs && !done.contains("gateway"));
    const bool hasPrefs = QFileInfo::exists(folder + "/settings.json");
    const bool hasHistory = QFileInfo::exists(folder + "/history.json");
    if (!o.folder.isEmpty() && !hasPrefs && !hasHistory)
        return "The selected folder contains no Kolboo data.";
    if (source.isSymLink() && ((hasPrefs && (prefs || providers)) || (hasHistory && (history || audio))))
        return "Kolboo data must be in a regular directory.";
    auto mark = [&](const QString& key) {
        if (!completed.contains(key))
            completed.append(key);
    };
    if (hasPrefs && (prefs || providers)) {
        if (prefs) {
            sel["settings"] = true;
            sel["desktopPreferences"] = true;
            sel["cleanupChoice"] = providers || (!o.pending && (!o.gateway.isEmpty() || !o.configUrl.isEmpty()));
            sel["networkProxy"] = o.proxy == "auto";
            sel["shortcuts"] = true;
            sel["words"] = true;
            mark("settings");
        }
        // An explicit empty selection also suppresses built-in Kolboo model choices.
        QJsonObject approved;
        if (providers) {
            const auto info = inspectKolboo(folder, current);
            if (!info["settings"].toBool())
                return "Cannot read Kolboo provider settings.";
            int skipped = 0;
            for (const auto& item : info["providers"].toArray()) {
                const auto row = item.toObject();
                if (row.contains("issue")) {
                    ++skipped;
                    continue;
                }
                approved[row["legacy"].toString()] = QJsonObject{{"id", row["id"]}, {"key", "keep"}};
            }
            report["unsupportedProviders"] = skipped;
        }
        sel["providers"] = approved;
    }
    if (hasHistory && history) {
        sel["history"] = true;
        mark("history");
    }
    if (hasHistory && audio) {
        sel["audio"] = true;
        mark("audio");
    }
    if (!sel.isEmpty()) {
        sel["folder"] = source.absoluteFilePath();
        const auto preview = importKolboo(root, current, sel);
        if (!preview.error.isEmpty())
            return preview.error;
        plan.token = preview.summary["token"].toString();
        copyCounts(report, preview.summary);
        for (auto it = preview.patch.begin(); it != preview.patch.end(); ++it)
            next[it.key()] = it.value();
    }
    if (o.proxy == "direct" || o.proxy == "system")
        next["networkProxy"] = QJsonObject{{"mode", o.proxy}};
    else if (o.proxy != "auto" && o.proxy != "keep")
        next["networkProxy"] =
            QJsonObject{{"mode", "manual"},
                        {"url", o.proxy},
                        {"bypass", o.bypass.isEmpty() ? "localhost,127.0.0.1,::1" : o.bypass}};
    if (o.diagnostics == "off")
        next["diagnosticsProvider"] = "off";
    report["networkProxy"] = next["networkProxy"].toObject()["mode"].toString("default");
    if (o.pending) {
        const auto work = workProvider(current);
        plan.gatewayId = workProviderId(o.configUrl);
        if (plan.gatewayId.isEmpty() || (!work.isEmpty() && work["id"] != plan.gatewayId))
            return "Disconnect the previous organization first.";
        // Apply an explicit opt-out immediately, including to the retained
        // work connection. Enrollment can remain pending for a long time.
        if (o.noIdentity && !work.isEmpty()) {
            auto providers = next["customProviders"].toArray();
            for (int i = 0; i < providers.size(); ++i) {
                auto row = providers.at(i).toObject();
                if (row["id"] == plan.gatewayId) {
                    row.remove("litellm");
                    providers.replace(i, row);
                }
            }
            next["customProviders"] = providers;
        }
        const auto previous = current["pendingEnrollment"].toObject();
        QJsonObject pending{{"url", o.configUrl}, {"organization", o.organization},
            {"customer", o.customer}, {"noIdentity", o.noIdentity}, {"cleanup", o.cleanup},
            {"diagnostics", o.diagnostics}};
        if (o.keyStdin || (previous["url"] == o.configUrl && previous["stagedKey"].toBool()))
            pending["stagedKey"] = true;
        next["pendingEnrollment"] = pending;
        report["pendingEnrollment"] = true;
        report["newEnrollment"] = work.isEmpty();
        mark("gateway");
    } else if (!o.gateway.isEmpty() || !o.configUrl.isEmpty()) {
        next["pendingEnrollment"] = QJsonObject{};
        const auto issue = o.configUrl.isEmpty() ? installGateway(o, plan) : installWorkProvider(o, plan);
        if (!issue.isEmpty())
            return issue;
        mark("gateway");
        next["onboarded"] = true;
    } else if (o.cleanup != "keep")
        next["cleanup"] = o.cleanup == "on";
    if (!o.pending && o.cleanup == "on")
        next["featureCleanup"] = true;
    if (o.updateOnStartup != "keep")
        next["updateOnStartup"] = o.updateOnStartup == "on";
    if (o.showAtLogin != "keep")
        next["showAtLogin"] = o.showAtLogin == "on";
    if (o.cli != "keep")
        next["featureCli"] = o.cli == "on";
    enforceFeatures(next);
    if (o.closeToTray != "keep")
        next["closeToTray"] = o.closeToTray == "on";
    if (o.startupMethod != "keep")
        next["startupMethod"] = o.startupMethod;
    if (o.startup != "keep")
        next["startAtLogin"] = o.startup == "on";
    next["setupImports"] = completed;
    if (auto issue = validate(next); !issue.isEmpty())
        return issue;
    if (QJsonDocument(next).toJson().size() > 1024 * 1024)
        return "The resulting settings exceed Kol's size limit.";
    report["changed"] = next != current;
    report["import"] = !sel.isEmpty();
    report["onboarded"] = next["onboarded"];
    report["updateOnStartup"] = next["updateOnStartup"];
    report["showAtLogin"] = next["showAtLogin"];
    report["cli"] = next["featureCli"];
    report["closeToTray"] = next["closeToTray"];
    report["startupMethod"] = next["startupMethod"];
    report["startAtLogin"] = next["startAtLogin"];
    return {};
}

QString copySetupHistory(const QString& root, const QJsonObject& current, SetupPlan& plan) {
    if (plan.selection.isEmpty())
        return {};
    if (plan.token.isEmpty())
        return "Preview the import first.";
    const auto result = importKolboo(root, current, plan.selection, true, plan.token);
    if (!result.error.isEmpty())
        return result.error;
    copyCounts(plan.summary, result.summary);
    return {};
}
} // namespace kol
