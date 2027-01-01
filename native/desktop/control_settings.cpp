#include "control_settings.h"
#include "core/appearance.h"
#include "core/organization.h"
#include "core/profiles.h"
#include "core/settings.h"
#include "ipc/channel.h"
#include "platform/shortcuts.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QUrl>

namespace kol {
namespace {
// Keep the inventory explicit. The schema test fails when a new preference
// hasn't been assigned a section or is missing its public/internal boundary.
const QMap<QString, QStringList> groups{
    {"state",
     {"version", "onboarded", "setupImports", "pendingEnrollment", "sourceChosen", "pasteAsked",
      "pasteRevoked", "macPasteHintDismissed"}},
    {"profiles", {"activeProfile", "profiles", "appRules", "siteRules", "delivery"}},
    {"providers",
     {"provider", "model", "language", "openaiSource", "groqSource", "customProviders", "autoCatalog",
      "networkProxy"}},
    {"capture",
     {"device", "microphones", "micFallback", "minimumDictationMs", "nativeInput", "warmSeconds", "preRoll", "readySound"}},
    {"queue", {"allowQueue", "retryUnconfirmed", "raceSpeech", "raceCleanup"}},
    {"cleanup",
     {"cleanup", "cleanupProfile", "cleanupProfiles", "screenEnabled", "screenMode", "cleanupModel",
      "cleanupProvider", "serviceTier", "effort", "cleanupPrompt", "replacements", "vocabulary"}},
    {"shortcuts", {"toggle", "send", "hold", "open", "pasteLast", "shortcutBindings", "shortcutOrder", "shortcutHoldMs"}},
    {"insertion",
     {"paste", "protectPasteFocus", "checkClipboardAvailability", "requireClipboardRead", "keepTranscriptOnClipboard", "ruleEnterDefault", "enterOverrideSeconds", "autoSpace",
      "pauseOnKolFocus", "showClipboardWarnings", "autoSpaceSeconds", "allowCrossAppEnter", "plasmaPaste"}},
    {"features",
     {"featureFiles", "featureYouTube", "featureMeetings", "featureShared", "featureCleanup",
      "featureRules", "featureCli", "featureMods", "featureBrowser", "featureScreenshots", "showDictate", "meetingMini", "meetingPosition"}},
    {"retention", {"keepAudio", "keepCanceledAudio", "keepText", "audioDays", "textDays"}},
    {"reporting", {"diagnosticsProvider"}},
    {"startup",
     {"startupMethod", "startAtLogin", "autoUpdate", "updateOnStartup", "showAtLogin", "closeToTray"}},
    {"appearance",
     {"theme", "accentColor", "colorsLinked", "backgroundColor", "foregroundColor", "savedGradients"}},
    {"overlay",
     {"overlayPreset",
      "overlayPresets",
      "overlay",
      "pillShape",
      "scale",
      "overlayHeight",
      "preview",
      "hoverControls",
      "statusWords",
      "statusStages",
      "style",
      "loadingStyle",
      "recordingColor",
      "loadingColor",
      "recordingDot",
      "recordingLoop",
      "loadingReactive",
      "loadingSpinner",
      "meter",
      "loadingMeter",
      "timer",
      "timerDelaySeconds",
      "loadingTimer",
      "visualSensitivity",
      "visualSmoothness",
      "overlaySpeed",
      "overlayBackground",
      "overlayBorder",
      "overlayForeground",
      "overlayOpacity",
      "borderOpacity",
      "borderWidth",
      "overlayShadow",
      "loadingOverrides",
      "linkOverlayStyle",
      "linkOverlayColor",
      "linkOverlayMotion",
      "linkOverlayMeter",
      "linkOverlayTimer",
      "linkOverlayIndicator",
      "reduceMotion",
      "followSystemMotion"}}};
const QStringList privateKeys{"cleanupPrompt",     "customProviders", "profiles",    "cleanupProfiles",
                              "appRules",          "siteRules",       "vocabulary",  "replacements",
                              "pendingEnrollment", "networkProxy",    "microphones", "overlayPresets"};
const QStringList liveOnly{"startAtLogin", "startupMethod", "showAtLogin", "screenEnabled"};
const QStringList confirmEdits{
    "networkProxy",  "customProviders", "diagnosticsProvider", "screenEnabled",
    "screenMode",    "raceSpeech",      "raceCleanup",         "startAtLogin",
    "startupMethod", "autoUpdate",      "allowCrossAppEnter",  "appRules",
    "checkClipboardAvailability", "requireClipboardRead", "siteRules", "profiles",        "ruleEnterDefault",    "cleanupProfiles"};
const QStringList legacyKeys{"toggle", "send", "hold", "open", "pasteLast"};
QString typeOf(const QJsonValue& v) {
    if (v.isArray())
        return "array";
    if (v.isObject())
        return "object";
    if (v.isString())
        return "string";
    if (v.isDouble())
        return "integer";
    return "boolean";
}
QString revision(const QJsonObject& raw) {
    return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(raw).toJson(QJsonDocument::Compact),
                                                        QCryptographicHash::Sha256)
                                   .toHex());
}
QStringList platformNames(const QString& key) {
    if (key == "startupMethod")
        return {"windows"};
    if (key == "autoUpdate" || key == "updateOnStartup")
        return {"windows", "macos"};
    if (key == "macPasteHintDismissed")
        return {"macos"};
    return {"linux", "macos", "windows"};
}
QString platformName() {
#ifdef Q_OS_WIN
    return "windows";
#elif defined(Q_OS_MACOS)
    return "macos";
#else
    return "linux";
#endif
}
QJsonObject buildSchema() {
    auto meeting = overlayPositions;
    meeting.removeAll("off");
    const QJsonObject choices{
        {"theme", QJsonArray{"system", "dark", "light"}},
        {"delivery", QJsonArray{"inherit", "paste", "copy", "history"}},
        {"openaiSource", QJsonArray{"local", "mods"}},
        {"groqSource", QJsonArray{"local", "mods"}},
        {"screenMode", QJsonArray{"off", "window", "display", "areaDuring", "areaAfter"}},
        {"startupMethod", QJsonArray{"native", "gitbash"}},
        {"plasmaPaste", QJsonArray{"standard", "simple", "copy"}},
        {"autoSpaceSeconds", QJsonArray{30, 60, 120, 300, 900, 1800}},
        {"enterOverrideSeconds", QJsonArray{0, 30, 60, 120, 300, 900, 1800}},
        {"warmSeconds", QJsonArray{0, 15, 30, 60, 120, 300, 600, 1800}},
        {"style", QJsonArray::fromStringList(indicatorStyles)},
        {"loadingStyle", QJsonArray::fromStringList(indicatorStyles)},
        {"pillShape", QJsonArray::fromStringList(overlayShapes)},
        {"overlay", QJsonArray::fromStringList(overlayPositions)},
        {"meetingPosition", QJsonArray::fromStringList(meeting)}};
    const QMap<QString, QPair<int, int>> bounds{
        {"minimumDictationMs", {0, 5000}},
        {"scale", {75, 200}},        {"overlayHeight", {75, 200}},     {"timerDelaySeconds", {0, 3600}},
        {"overlaySpeed", {25, 500}}, {"overlayOpacity", {0, 100}},     {"borderOpacity", {0, 100}},
        {"borderWidth", {0, 4}},     {"visualSensitivity", {50, 250}}, {"visualSmoothness", {0, 100}},
        {"audioDays", {0, 36500}},   {"textDays", {0, 36500}}};
    const QMap<QString, int> limits{
        {"appRules", 100},        {"siteRules", 100},      {"profiles", 100},
        {"cleanupProfiles", 100}, {"overlayPresets", 100}, {"customProviders", 32},
        {"microphones", 128},     {"replacements", 128},   {"vocabulary", 1000},
        {"savedGradients", 64},   {"cleanupPrompt", 8192}, {"device", 2048}};
    const QJsonObject fields{
        {"profiles",
         QJsonObject{
             {"id", "id"}, {"name", "string[1..64]"}, {"parent", "id?"}, {"values", "profileFields"}}},
        {"cleanupProfiles",
         QJsonObject{{"id", "id"}, {"name", "string[1..64]"}, {"values", "cleanupFields"}}},
        {"overlayPresets",
         QJsonObject{{"id", "id"}, {"name", "string[1..64]"}, {"values", "overlayFields"}}},
        {"appRules", QJsonObject{{"app", "string[1..1024]"},
                                 {"profile", "id?"},
                                 {"autoEnter", "boolean?"},
                                 {"*", "profileFields"}}},
        {"siteRules", QJsonObject{{"pattern", "HTTP(S) origin and optional path"},
                                  {"profile", "id?"},
                                  {"autoEnter", "boolean?"},
                                  {"*", "profileFields"}}},
        {"networkProxy", QJsonObject{{"mode", QJsonArray{"system", "direct", "manual"}},
                                     {"url", "proxy URL for manual mode"},
                                     {"bypass", "string[0..4096] for manual mode"}}},
        {"customProviders",
         QJsonObject{{"id", "providers.id or organization ID"},
                     {"name", "string[1..100]"},
                     {"base", "HTTPS or loopback URL"},
                     {"speech", "model ID or empty"},
                     {"text", "model ID or empty"},
                     {"source", QJsonArray{"local", "mods"}},
                     {"speechModels", "modelRows?"},
                     {"textModels", "modelRows?"},
                     {"imageInput", "boolean?"},
                     {"litellm", QJsonObject{{"identity", QJsonArray{"username", "custom"}},
                                             {"id", "ASCII[1..256] for custom"},
                                             {"organization", "ASCII[1..256]?"}}},
                     {"work", QJsonObject{{"url", "managed"},
                                          {"sync", "boolean"},
                                          {"speechPinned", "managed"},
                                          {"textPinned", "managed"},
                                          {"managedKey", "managed"}}}}},
        {"vocabulary", QJsonObject{{"word", "string[1..128]"}, {"model", "model ID or empty"}}},
        {"replacements", QJsonObject{{"from", "string[1..128]"}, {"to", "string[1..128]"}}},
        {"microphones",
         QJsonObject{{"id", "device ID"}, {"name", "string[0..100]"}, {"enabled", "boolean"}}},
        {"savedGradients",
         QJsonObject{{"name", "string[1..40]"}, {"colors", "2 or 3 comma-separated #RRGGBB stops"}}},
        {"statusStages", QJsonArray::fromStringList(overlayStages)},
        {"loadingOverrides", QJsonArray::fromStringList(loadingKeys())}};
    QJsonObject shortcuts;
    for (const auto* action :
         {"start", "quick", "hold", "pasteLast", "open", "stop", "send", "ruleStop", "reverseRule", "toggleEnter", "cancel"})
        shortcuts[action] = "0..8 portable key sequences or Windows side keys such as Right Alt";
    const auto base = defaults();
    QJsonObject keys;
    for (auto group = groups.begin(); group != groups.end(); ++group) {
        for (const auto& name : group.value()) {
            const auto value = base.value(name);
            const bool writable = group.key() != "state";
            const auto platforms = platformNames(name);
            QJsonObject row{{"group", group.key()},
                            {"type", typeOf(value)},
                            {"default", value},
                            {"mutable", writable},
                            {"platforms", QJsonArray::fromStringList(platforms)},
                            {"available", platforms.contains(platformName())},
                            {"private", privateKeys.contains(name)},
                            {"scope", !writable                      ? "internal"
                                      : profileKeys().contains(name) ? "profile or global"
                                                                     : "global"},
                            {"restartRequired", name == "networkProxy"},
                            {"requiresDesktop", liveOnly.contains(name)},
                            {"confirmation", confirmEdits.contains(name) || group.key() == "retention"}};
            if (legacyKeys.contains(name))
                row["supersededBy"] = "shortcutBindings";
            if (choices.contains(name))
                row["enum"] = choices[name];
            if (fields.contains(name))
                row[value.isArray() ? "items" : "fields"] = fields[name];
            if (name == "shortcutBindings")
                row["fields"] = shortcuts;
            if (name == "shortcutHoldMs") {
                row["key"] = "Assigned portable key combination";
                row["values"] = QJsonObject{{"type", "integer"}, {"minimum", 0},
                                             {"maximum", maxShortcutHoldMs}, {"unit", "ms"}};
            }
            if (limits.contains(name))
                row[value.isArray() ? "maxItems" : "maxLength"] = limits[name];
            if (bounds.contains(name)) {
                row["minimum"] = bounds[name].first;
                row["maximum"] = bounds[name].second;
                row["step"] = name == "visualSmoothness" ? 5 : 1;
                if (name == "overlayHeight")
                    row["automatic"] = 0;
            }
            if (name == "language")
                row["pattern"] = "^(auto|[a-z]{2})$";
            if (name == "effort" || name == "serviceTier" || name == "provider" ||
                name == "cleanupProvider" || name == "model" || name == "cleanupModel")
                row["choicesFrom"] = "providers.list";
            if (name == "device")
                row["choicesFrom"] = "devices.list";
            if (name.endsWith("Color") ||
                QStringList{"overlayBackground", "overlayBorder", "overlayForeground"}.contains(name))
                row["format"] = "1..3 comma-separated #RRGGBB stops or automatic where supported";
            keys[name] = row;
        }
    }
    return {{"schemaVersion", 1},
            {"platform", platformName()},
            {"keys", keys},
            {"id", "32 hexadecimal characters"},
            {"modelRows",
             QJsonObject{{"maxItems", 100}, {"id", "unique model string"}, {"label", "string[0..100]"}}},
            {"profileFields", QJsonArray::fromStringList(profileKeys())},
            {"overlayFields", QJsonArray::fromStringList(overlayKeys())},
            {"cleanupFields", QJsonArray::fromStringList(cleanupKeys())},
            {"builtInOverlays", builtInOverlays()},
            {"separate", QJsonObject{{"wpm", "stats.typingSpeed (1..999, default 50)"},
                                     {"sharing", "stats.sharing (boolean)"},
                                     {"channel", "update.channel (stable or preview)"},
                                     {"releaseUrl", "update.source (Windows stable releases)"},
                                     {"file", "forms.file"},
                                     {"youtube", "forms.youtube"}}}};
}
} // namespace
QJsonObject settingsSchema() {
    static const auto schema = buildSchema();
    return schema;
}

namespace {
QJsonValue valueFor(const QString& key, const QJsonValue& value, bool content) {
    if (!privateKeys.contains(key) || content)
        return value;
    QJsonObject summary{{"redacted", true}};
    if (value.isArray()) {
        const auto rows = value.toArray();
        summary["count"] = rows.size();
        QJsonArray ids;
        for (const auto& entry : rows) {
            const auto row = entry.toObject();
            if (row.contains("id"))
                ids.append(row["id"]);
        }
        if (!ids.isEmpty())
            summary["ids"] = ids;
    } else if (value.isObject()) {
        summary["configured"] = !value.toObject().isEmpty();
        if (key == "networkProxy")
            summary["mode"] = value.toObject()["mode"].toString("system");
    } else if (value.isString())
        summary["length"] = value.toString().size();
    return summary;
}
bool shorterRetention(const QJsonObject& old, const QJsonObject& next) {
    for (const auto* key : {"keepText", "keepAudio"})
        if (old[key].toBool() && !next[key].toBool())
            return true;
    for (const auto* key : {"textDays", "audioDays"})
        if (next[key].toInt() && (!old[key].toInt() || next[key].toInt() < old[key].toInt()))
            return true;
    return false;
}
QJsonObject explain(QJsonObject base, const QStringList& keys, const QJsonObject& args, bool raw) {
    Destination target;
    const auto app = args["app"].toString();
    if (!app.isEmpty())
        target.apps.append(app);
    if (args.contains("browserRule") && !args.contains("site"))
        return problem("Specify --site when supplying a browser rule.");
    if (args.contains("site")) {
        auto url = QUrl(args["site"].toString(), QUrl::StrictMode);
        url.setQuery(QString());
        url.setFragment(QString());
        const auto site = sitePattern(url.toString(QUrl::FullyEncoded));
        if (site.isEmpty())
            return problem("Use an HTTP or HTTPS site without credentials.");
        QJsonArray matches;
        for (const auto& item : base["siteRules"].toArray()) {
            const auto pattern = sitePattern(item.toObject()["pattern"].toString());
            if (site == pattern || site.startsWith(pattern + "/"))
                matches.append(pattern);
        }
        target.browser = true;
        target.context = {
            {"token", "preview"}, {"rule", args["browserRule"].toObject()}, {"matches", matches}};
    }
    if (raw && (!target.apps.isEmpty() || target.browser))
        return problem("Use effective settings when explaining a destination.");
    auto route = resolveDestination(base, target);
    if (!route.error.isEmpty())
        return problem(route.error);
    const auto prefs = raw ? base : route.values;
    QJsonObject fields, sources;
    const bool content = args["content"].toBool();
    for (const auto& key : keys) {
        if (!base.contains(key))
            return problem("Unknown preference. See kol settings list.");
        fields[key] = valueFor(key, prefs[key], content);
        sources[key] = raw ? "Global" : route.references.value(key).toString("Global");
    }
    const auto managed = workProvider(base);
    const auto workId = managed["id"].toString();
    const auto work = managed["work"].toObject();
    QJsonObject organization;
    if (!workId.isEmpty()) {
        organization["provider"] = workId;
        organization["sync"] = work["sync"];
        for (const bool speech : {true, false}) {
            const auto key = speech ? "model" : "cleanupModel";
            const bool selected = prefs[speech ? "provider" : "cleanupProvider"] == workId;
            const bool follows = selected && !work[speech ? "speechPinned" : "textPinned"].toBool() &&
                                 (raw || !route.references.contains(key)) &&
                                 prefs[key] == managed[speech ? "speech" : "text"];
            if (follows && !raw && sources.contains(key))
                sources[key] = "Organization default";
            organization[key] = !selected ? "other provider"
                                : follows ? "managed default"
                                          : "local override";
        }
    }
    selectDelivery(route.values, base["plasmaPaste"].toString());
    const auto delivery = !route.values["paste"].toBool()         ? "history"
                          : route.values["plasmaPaste"] == "copy" ? "copy"
                                                                  : "paste";
    return ok(
        QJsonObject{{"schemaVersion", 1},
                    {"values", fields},
                    {"sources", sources},
                    {"rules", route.ruleOrder},
                    {"scope", raw ? "global" : "effective"},
                    {"activeProfile", prefs["activeProfile"]},
                    {"resolution", QJsonObject{{"organization", organization},
                                               {"device", prefs["device"]},
                                               {"micFallback", prefs["micFallback"]},
                                               {"minimumDictationMs", prefs["minimumDictationMs"]},
                                               {"appRule", !route.app.isEmpty()},
                                               {"siteRule", route.site},
                                               {"matches", target.context["matches"].toArray().size()},
                                               {"delivery", delivery},
                                               {"enter", route.enter},
                                               {"protectFocus", route.values["protectPasteFocus"]},
                                               {"needsPasteAccess", needsPasteAccess(route.values)},
                                               {"browserRuleSupplied", args.contains("browserRule")}}}});
}
} // namespace

QJsonObject settingsCommand(const Settings& settings, const QString& action, const QJsonObject& args,
                            const CommitSettings& commit, bool live) {
    const auto& before = settings.values();
    auto scope = before;
    const bool global = args["global"].toBool() || action == "reset";
    const auto profile = args["profile"].toString();
    const auto token = revision(before);
    if (args.contains("ifRevision") && token != args["ifRevision"])
        return problem("Preferences changed. Read them again and repeat the preview.");
    if (args.contains("profile")) {
        if (global || !validId(profile))
            return problem("Choose a profile ID or global scope.");
        scope["activeProfile"] = profile;
        if (const auto error = resolveSettings(scope).error; !error.isEmpty())
            return problem(error);
    } else if (global) {
        scope["activeProfile"] = "";
    }
    QStringList names;
    for (const auto& key : args["keys"].toArray()) {
        if (!before.contains(key.toString()))
            return problem("Unknown preference. See kol settings list.");
        names.append(key.toString());
    }
    if (action == "get" || action == "explain") {
        const auto result =
            explain(global ? before : scope, names.isEmpty() ? before.keys() : names, args, global);
        if (!result["ok"].toBool())
            return result;
        auto data = result["data"].toObject();
        data["revision"] = token;
        data["live"] = live;
        return ok(data);
    }
    const bool inherit = action == "inherit";
    const auto initial = defaults();
    auto patch = args["patch"].toObject();
    if (action == "reset" || inherit) {
        if (names.isEmpty())
            return problem("Specify at least one preference.");
        patch = subset(initial, names);
    } else if (action != "patch" || patch.isEmpty() || !names.isEmpty())
        return problem("Pass a nonempty patch object via --stdin.");
    if (inherit && scope["activeProfile"].toString().isEmpty())
        return problem("Select a profile to remove overrides. Use reset to restore global defaults.");
    if (patch.contains("activeProfile") && patch.size() > 1 && !global)
        return problem("Switch profiles separately or select --global.");
    bool confirm = false, requiresDesktop = false;
    const auto schema = settingsSchema()["keys"].toObject();
    const auto requested = patch.keys();
    for (const auto& name : requested) {
        const auto spec = schema[name].toObject();
        if (spec.isEmpty())
            return problem("Unknown preference. See kol settings list.");
        if (!spec["mutable"].toBool())
            return problem(name + " is internal. Use setup or the corresponding permission command.");
        if (!spec["available"].toBool())
            return problem(name + " is unavailable on this platform.");
        if (patch[name].type() != initial[name].type())
            return problem("Wrong type for " + name + ".");
        if ((inherit || !profile.isEmpty()) && !profileKeys().contains(name))
            return problem(name + " is global and cannot be overridden.");
        if (legacyKeys.contains(name) && !before["shortcutBindings"].toObject().isEmpty() &&
            !patch.contains("shortcutBindings"))
            return problem("This installation uses shortcutBindings. Edit the action map instead.");
        confirm |= confirmEdits.contains(name) && patch[name] != before[name];
        requiresDesktop |= liveOnly.contains(name) && patch[name] != before[name];
    }
    if (inherit) {
        for (const auto& pair :
             QList<QStringList>{{"provider", "model"}, {"cleanupProvider", "cleanupModel"}})
            if (names.contains(pair[0]) || names.contains(pair[1]))
                names.append(pair);
        names.removeDuplicates();
        patch = {{"inherit", QJsonArray::fromStringList(names)}};
    }
    if (!validWorkEdit(before, patch))
        return problem("Use organization refresh for managed fields. Local choices are still editable.");
    if (global) {
        // Edit the underlying settings, keeping selected presets and the active
        // profile intact. Still run the same linked-field logic as the editor.
        scope["overlayPreset"] = "";
        scope["cleanupProfile"] = "";
    }
    if (auto error = editSettings(scope, patch); !error.isEmpty())
        return problem(error);
    auto next = before;
    QJsonArray changed;
    for (auto it = patch.begin(); it != patch.end(); ++it) {
        if (before[it.key()] != it.value())
            changed.append(it.key());
        next.insert(it.key(), it.value());
    }
    if (const auto error = validate(next); !error.isEmpty())
        return problem(error);
    if (QJsonDocument(next).toJson().size() > 1024 * 1024)
        return problem("Settings are too large to save.");
    const auto resolved = resolveSettings(next).values;
    if (!resolved["paste"].toBool() && !resolved["keepText"].toBool() &&
        (patch.contains("paste") || patch.contains("keepText")))
        return problem("Enable saved text or paste before choosing history-only delivery.");
    const bool retention = shorterRetention(before, next);
    confirm |= retention;
    const bool apply = args["apply"].toBool();
    if (apply && confirm && !args["confirm"].toBool())
        return problem(retention ? "Shorter retention can permanently remove saved material. Preview "
                                   "first, then add --confirm."
                                 : "This change affects access, routing, sharing, costs or startup. "
                                   "Preview first, then add --confirm.");
    if (apply && requiresDesktop && !live)
        return problem("This change needs desktop integration. Start Kol in the tray and retry.");
    if (apply && !changed.isEmpty()) {
        if (auto error = commit(patch); !error.isEmpty())
            return problem(error);
    }
    auto after = next;
    if (!profile.isEmpty())
        after["activeProfile"] = profile;
    const auto view = explain(after, requested, args, global)["data"].toObject();
    return ok(QJsonObject{{"schemaVersion", 1},
                          {"live", live},
                          {"applied", apply},
                          {"changed", changed},
                          {"requiresDesktop", requiresDesktop},
                          {"requiresConfirmation", confirm},
                          {"mayRemoveHistory", retention},
                          {"restartRequired", changed.contains("networkProxy")},
                          {"revision", apply ? revision(next) : token},
                          {"values", view["values"]},
                          {"sources", view["sources"]}});
}
} // namespace kol
