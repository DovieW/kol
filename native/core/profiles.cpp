#include "profiles.h"
#include "organization.h"
#include "settings.h"
#include "platform/shortcuts.h"
#include <QMap>
#include <QSet>
#include <QUrl>
#include <algorithm>

namespace kol {
QStringList cleanupKeys() {
    static const QStringList keys{"cleanupProvider", "cleanupModel", "cleanupPrompt",
                                  "serviceTier",     "effort",       "screenMode"};
    return keys;
}
// Loading inherits these fields until a preset explicitly overrides them.
// Fields with different names on each side are paired by editSettings below.
QStringList loadingKeys() {
    static const QStringList keys{"overlay",           "pillShape",          "scale",
                                  "preview",           "hoverControls",      "statusWords",
                                  "visualSensitivity", "statusStages",       "overlayShadow",
                                  "reduceMotion",      "followSystemMotion", "overlayHeight",
                                  "overlaySpeed",      "overlayBackground",  "overlayBorder",
                                  "overlayForeground", "overlayOpacity",     "borderOpacity",
                                  "borderWidth",       "visualSmoothness"};
    return keys;
}
QStringList overlayKeys() {
    static const QStringList keys =
        loadingKeys() +
        QStringList{
            "style",          "loadingStyle",   "meter",         "loadingMeter",
            "recordingColor", "loadingColor",   "recordingLoop", "loadingReactive", "loadingOverrides",
            "recordingDot",   "loadingSpinner", "timer", "timerDelaySeconds", "loadingTimer",
            "linkOverlayStyle", "linkOverlayColor", "linkOverlayMotion",
            "linkOverlayMeter", "linkOverlayTimer", "linkOverlayIndicator"};
    return keys;
}
QJsonObject loadingValues(const QJsonObject& values) {
    auto result = values;
    const auto overrides = values["loadingOverrides"].toObject();
    if (overrides.isEmpty())
        return result;
    const auto keys = loadingKeys();
    for (auto it = overrides.begin(); it != overrides.end(); ++it)
        if (keys.contains(it.key()))
            result.insert(it.key(), it.value());
    return result;
}
QStringList profileKeys() {
    static const QStringList keys =
        QStringList{"provider",    "model",          "language",      "device",     "microphones",
                    "micFallback", "nativeInput",    "readySound",    "vocabulary", "replacements",
                    "cleanup",     "cleanupProfile", "overlayPreset", "allowQueue", "delivery"} +
        cleanupKeys() + overlayKeys();
    return keys;
}
QJsonObject subset(const QJsonObject& values, const QStringList& keys) {
    QJsonObject result;
    for (const auto& key : keys)
        if (values.contains(key))
            result[key] = values.value(key);
    return result;
}
static QJsonArray makeBuiltInOverlays() {
    auto studio = subset(defaults(), overlayKeys());
    // Existing rules can still reference the retired examples.
    studio["style"] = studio["loadingStyle"] = QStringLiteral("studio");
    studio["visualSensitivity"] = 100;
    studio["overlaySpeed"] = 100;
    studio["overlayBackground"] = studio["overlayBorder"] = QStringLiteral("");
    studio["borderOpacity"] = 20;
    studio["loadingOverrides"] = QJsonObject{};
    studio["recordingColor"] = "#ffae52,#ee629c";
    studio["loadingColor"] = "#77d9eb,#58a6ff,#aa9aff";
    auto orbit = studio, minimal = studio;
    orbit["style"] = orbit["loadingStyle"] = QStringLiteral("fireflies");
    orbit["recordingColor"] = "#23aa93,#56d778,#c0ec68";
    orbit["loadingColor"] = "#ef5468,#ff984d,#ffe064";
    orbit["pillShape"] = "rounded";
    orbit["recordingLoop"] = true;
    minimal["style"] = minimal["loadingStyle"] = QStringLiteral("line");
    minimal["scale"] = 85;
    minimal["borderWidth"] = 0;
    minimal["overlayShadow"] = false;
    minimal["recordingColor"] = minimal["loadingColor"] = QStringLiteral("");
    minimal["visualSmoothness"] = 70;
    return {QJsonObject{{"id", "studio"}, {"name", "Studio"}, {"values", studio}},
            QJsonObject{{"id", "orbit"}, {"name", "Orbit"}, {"values", orbit}},
            QJsonObject{{"id", "minimal"}, {"name", "Minimal"}, {"values", minimal}}};
}

QJsonArray builtInOverlays() {
    static const auto presets = makeBuiltInOverlays();
    return presets;
}

namespace {
QJsonObject lookup(const QJsonArray& rows, const QString& id) {
    for (const auto& item : rows)
        if (item.toObject()["id"] == id)
            return item.toObject();
    return {};
}
QJsonObject named(const QJsonObject& base, const QString& group, const QString& id) {
    if (group == "overlayPresets" && !validId(id))
        return lookup(builtInOverlays(), id);
    return lookup(base[group].toArray(), id);
}
void merge(Resolution& out, const QJsonObject& values, const QString& source, const QString& reference = {}) {
    if (values.contains("screenMode"))
        out.explicitScreen = false;
    for (auto it = values.begin(); it != values.end(); ++it) {
        out.values.insert(it.key(), it.value());
        out.sources.insert(it.key(), source);
        out.references.insert(it.key(), reference.isEmpty() ? source : reference);
    }
}
QString applyValues(const QJsonObject& base, Resolution& out, QJsonObject patch, const QString& source, const QString& reference = {}) {
    if (patch.contains("provider") != patch.contains("model") ||
        patch.contains("cleanupProvider") != patch.contains("cleanupModel"))
        return "Choose a provider and model together.";
    const auto allowed = profileKeys();
    for (auto it = patch.begin(); it != patch.end(); ++it)
        if (!allowed.contains(it.key()) || it.value().type() != base.value(it.key()).type())
            return "This setting cannot be overridden here.";
    for (const bool overlay : {false, true}) {
        const auto field = overlay ? "overlayPreset" : "cleanupProfile";
        if (!patch.contains(field))
            continue;
        const auto id = patch[field].toString();
        if (id.isEmpty()) {
            merge(out, subset(base, overlay ? overlayKeys() : cleanupKeys()), source, reference);
        } else {
            const auto row = named(base, overlay ? "overlayPresets" : "cleanupProfiles", id);
            if (row.isEmpty())
                return overlay ? "Select an existing overlay preset."
                               : "Select an existing cleanup profile.";
            const auto keys = overlay ? overlayKeys() : cleanupKeys();
            merge(out, subset(base, keys), source, reference);
            merge(out, subset(row["values"].toObject(), keys), row["name"].toString(),
                  (overlay ? QString("overlayPresets/") : QString("cleanupProfiles/")) + id);
        }
    }
    if (patch.contains("cleanupModel")) {
        if (!patch.contains("effort"))
            patch["effort"] = "auto";
        if (!patch.contains("serviceTier"))
            patch["serviceTier"] = "default";
    }
    merge(out, patch, source, reference);
    return {};
}
QString applyProfile(const QJsonObject& base, Resolution& out, QString id) {
    QList<QJsonObject> chain;
    QSet<QString> seen;
    const auto profiles = base["profiles"].toArray();
    while (!id.isEmpty()) {
        if (seen.contains(id))
            return "A profile cannot inherit from itself.";
        const auto row = lookup(profiles, id);
        if (row.isEmpty())
            return "Choose an existing settings profile.";
        chain.prepend(row);
        seen.insert(id);
        id = row["parent"].toString();
    }
    for (const auto& item : chain) {
        if (auto error = applyValues(base, out, item["values"].toObject(), item["name"].toString(),
                                     "profiles/" + item["id"].toString());
            !error.isEmpty())
            return error;
    }
    return {};
}
QString applyApp(const QJsonObject& base, Resolution& out, QJsonObject rule,
                 SettingsValidation* checks = nullptr, const QString& source = "App rule") {
    if (rule.contains("profile")) {
        if (!rule["profile"].isString() || rule["profile"].toString().isEmpty())
            return "Choose a settings profile for this rule.";
        const auto id = rule.take("profile").toString();
        if (auto error = applyProfile(base, out, id); !error.isEmpty())
            return error;
        out.values["activeProfile"] = id;
    }
    if (rule.contains("autoEnter")) {
        if (!rule["autoEnter"].isBool())
            return "Choose a valid automatic Enter action.";
        out.enter = rule.take("autoEnter").toBool();
    }
    if (auto error = applyValues(base, out, rule, source); !error.isEmpty())
        return error;
    // A profile may replace an earlier capture choice. Only a rule's own
    // choice may request a fresh screenshot when the destination changes.
    if (rule.contains("screenMode"))
        out.explicitScreen = rule["screenMode"] != "off";
    return checks ? checks->check(out.values) : validateValues(out.values);
}
} // namespace

Resolution resolveSettings(const QJsonObject& base, const QStringList& apps) {
    Resolution out;
    out.values = base;
    out.enter = base["ruleEnterDefault"].toBool();
    out.error = applyValues(base, out, subset(base, {"cleanupProfile", "overlayPreset"}), "Global");
    if (!out.error.isEmpty())
        return out;
    out.error = applyProfile(base, out, base["activeProfile"].toString());
    if (!out.error.isEmpty() || !base["featureRules"].toBool())
        return out;
    // The platform identity precedes legacy process-name matches, regardless of list order.
    for (const auto& app : apps) {
        if (app.trimmed().isEmpty())
            continue;
        const auto rules = base["appRules"].toArray();
        for (qsizetype index = 0; index < rules.size(); ++index) {
            auto rule = rules.at(index).toObject();
            const auto key = rule.value("app").toString().trimmed();
            if (key.compare(app, Qt::CaseInsensitive))
                continue;
            rule.remove("app");
            out.app = key;
            out.ruleOrder.append("appRules/" + QString::number(index));
            out.error = applyApp(base, out, rule);
            return out;
        }
    }
    return out;
}
QString sitePattern(const QString& input) {
    const auto text = input.trimmed();
    QUrl url(text, QUrl::StrictMode);
    if (text.size() > 1024 || text.contains('\\') || !url.isValid() ||
        (url.scheme() != "http" && url.scheme() != "https") || url.host().isEmpty() ||
        !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment())
        return {};
    if (url.port() == (url.scheme() == "http" ? 80 : 443))
        url.setPort(-1);
    auto result = url.toString(QUrl::NormalizePathSegments | QUrl::FullyEncoded);
    while (result.endsWith('/'))
        result.chop(1);
    return result.size() <= 1024 ? result : QString{};
}

Resolution resolveDestination(const QJsonObject& base, const Destination& target) {
    auto out = resolveSettings(base, target.apps);
    if (!out.error.isEmpty() || !base["featureRules"].toBool() || !target.browser)
        return out;
    // A generic Chrome rule is not permission to take another screenshot
    // after a tab change. Only a matching desktop site rule can opt in.
    out.explicitScreen = false;
    const auto& context = target.context;
    if (context["token"].toString().isEmpty() || !context["rule"].isObject()) {
        out.enter = false;
        if (context["error"].toBool())
            out.error = "Site rules unavailable. Check the Kol extension.";
        return out;
    }
    const auto quick = context["rule"].toObject();
    if (!quick.isEmpty()) {
        out.error = applySiteOverride(out.values, out.enter, quick);
        if (!out.error.isEmpty())
            return out;
        out.site = true;
        out.ruleOrder.append("browser");
        for (auto it = quick.begin(); it != quick.end(); ++it)
            out.references[it.key()] = "Browser rule";
    }
    // Only locally saved settings may select profiles, devices or screenshots.
    // The extension matches paths without sharing the active tab's address.
    const auto matches = context["matches"].toArray();
    if (matches.isEmpty())
        return out;
    QMap<int, QPair<qsizetype, QJsonObject>> ordered;
    const auto rules = base["siteRules"].toArray();
    for (qsizetype index = 0; index < rules.size(); ++index) {
        auto rule = rules.at(index).toObject();
        const auto pattern = sitePattern(rule.take("pattern").toString());
        if (!pattern.isEmpty() && matches.contains(pattern))
            ordered.insert(pattern.size(), {index, rule});
    }
    for (const auto& [index, rule] : ordered) {
        out.ruleOrder.append("siteRules/" + QString::number(index));
        out.site = true;
        out.error = applyApp(base, out, rule, nullptr, "Site rule");
        if (!out.error.isEmpty())
            return out;
    }
    return out;
}
void EnterRules::begin(const Destination& target, const Resolution& route, bool usingRules, qint64 now) {
    // Keep expired choices until the same destination is visible again.
    // Bound stale browser tab tokens without dropping active timers.
    if (overrides_.size() > 128)
        overrides_.removeIf([now](auto it) { return it.value().until <= now; });
    current_.scope = target.apps.value(0).toCaseFolded();
    if (target.browser) {
        // The extension shares matched rules and a tab token, never a URL.
        // Without a match, do not leak an override to another tab.
        QString site;
        for (const auto& entry : target.context["matches"].toArray())
            if (entry.toString().size() > site.size())
                site = entry.toString();
        const auto token = target.context["token"].toString();
        if (token.isEmpty())
            current_.scope.clear();
        else
            current_.scope += site.isEmpty() ? "/tab/" + token : "/site/" + site;
    }
    current_.seconds = route.values["enterOverrideSeconds"].toInt(300);
    rules_ = usingRules;
    current_.baseline = route.enter;
    const auto previous = overrides_.constFind(current_.scope);
    expired_ = previous != overrides_.cend() && previous->until <= now;
    enabled_ = current_.seconds && previous != overrides_.cend() && !expired_
                   ? previous->enabled : current_.baseline;
}
bool EnterRules::takeExpiryNotice() {
    if (!expired_ || !rules_ || !current_.seconds || enabled_ != current_.baseline)
        return false;
    const auto previous = overrides_.find(current_.scope);
    if (previous == overrides_.end())
        return false;
    expired_ = false;
    const bool changed = previous->enabled != enabled_;
    overrides_.erase(previous);
    return changed;
}
void EnterRules::remember(qint64 now) {
    if (rules_)
        remember(current_, enabled_, now);
}
void EnterRules::remember(const Context& context, bool enabled, qint64 now) {
    if (context.scope.isEmpty())
        return;
    if (!context.seconds || enabled == context.baseline)
        overrides_.remove(context.scope);
    else
        overrides_.insert(context.scope, Override{enabled, now + context.seconds * 1000LL});
}
bool needsPasteAccess(const QJsonObject& effective) {
    if ((effective["paste"].toBool() && effective["plasmaPaste"] != "copy") ||
        effective["delivery"] == "paste")
        return true;
    if (!effective["featureRules"].toBool())
        return false;
    QHash<QString, QJsonObject> profiles;
    for (const auto& entry : effective["profiles"].toArray()) {
        const auto profile = entry.toObject();
        profiles.insert(profile["id"].toString(), profile);
    }
    auto routes = effective["appRules"].toArray();
    for (const auto& entry : effective["siteRules"].toArray())
        routes.append(entry);
    for (const auto& entry : routes) {
        const auto rule = entry.toObject();
        if (rule.contains("delivery")) {
            if (rule["delivery"] == "paste")
                return true;
            continue;
        }
        // Only a profile reachable through an enabled app rule can change
        // the shared input requirements. The nearest explicit choice wins.
        auto id = rule["profile"].toString();
        for (qsizetype depth = 0; !id.isEmpty() && depth < profiles.size(); ++depth) {
            const auto profile = profiles.value(id);
            const auto values = profile["values"].toObject();
            if (values["delivery"] == "paste")
                return true;
            if (values.contains("delivery"))
                break;
            id = profile["parent"].toString();
        }
    }
    return false;
}
void selectDelivery(QJsonObject& recording, const QString& pasteMode) {
    const auto choice = recording["delivery"];
    if (choice == "paste") {
        recording["paste"] = true;
        recording["plasmaPaste"] = pasteMode;
    } else if (choice == "copy") {
        recording["plasmaPaste"] = "copy";
    } else if (choice == "history") {
        recording["paste"] = false;
    }
}
QString applyOverride(QJsonObject& prefs, bool& enter, const QJsonObject& rule) {
    Resolution out;
    out.values = prefs;
    out.enter = enter;
    if (auto error = applyApp(prefs, out, rule); !error.isEmpty())
        return error;
    prefs = out.values;
    enter = out.enter;
    return {};
}
QString SettingsValidation::profiles(const QJsonObject& p) {
    for (const auto* group : {"cleanupProfiles", "overlayPresets", "profiles"}) {
        const bool profile = QString::fromLatin1(group) == "profiles";
        const bool overlay = QString::fromLatin1(group) == "overlayPresets";
        const auto keys = profile ? profileKeys() : overlay ? overlayKeys() : cleanupKeys();
        const auto list = p[group].toArray();
        if (list.size() > 100)
            return "Keep at most 100 entries in each list of profiles.";
        QSet<QString> names, ids;
        if (overlay)
            for (const auto& row : builtInOverlays())
                names.insert(row.toObject()["name"].toString().toCaseFolded());
        for (const auto& item : list) {
            const auto row = item.toObject();
            const auto id = row["id"].toString(), name = row["name"].toString().trimmed().toCaseFolded();
            const auto values = row["values"].toObject();
            for (auto it = values.constBegin(); it != values.constEnd(); ++it)
                if (it.value().type() != p.value(it.key()).type())
                    return "This profile contains an invalid value.";
            if (!validId(id) || ids.contains(id) || name.isEmpty() || names.contains(name) ||
                name.size() > 64 || !row["values"].isObject() || subset(values, keys) != values ||
                row.size() != 3 + int(profile && row.contains("parent")) ||
                (row.contains("parent") && !row["parent"].isString()))
                return "Use unique profile names up to 64 characters and valid profile settings.";
            names.insert(name);
            ids.insert(id);
            auto base = p;
            base["activeProfile"] = profile ? id : QStringLiteral("");
            if (!profile)
                base[overlay ? "overlayPreset" : "cleanupProfile"] = id;
            const auto resolved = resolveSettings(base);
            if (!resolved.error.isEmpty())
                return resolved.error;
            if (auto error = check(resolved.values); !error.isEmpty())
                return row["name"].toString() + " · " + error;
        }
    }
    const auto current = resolveSettings(p);
    if (!current.error.isEmpty())
        return current.error;
    if (auto error = check(current.values); !error.isEmpty())
        return error;
    for (const bool site : {false, true}) {
        const auto rules = p[site ? "siteRules" : "appRules"].toArray();
        if (rules.size() > 100)
            return site ? "Keep at most 100 site rules." : "Keep at most 100 app rules.";
        QSet<QString> seen;
        for (const auto& item : rules) {
            auto rule = item.toObject();
            const auto name = rule.take(site ? "pattern" : "app").toString().trimmed();
            const auto key = site ? sitePattern(name) : name.toCaseFolded();
            if (site && key.isEmpty())
                return "Enter an HTTP or HTTPS address without credentials, a query or a fragment.";
            if (key.isEmpty() || key.size() > 1024 || seen.contains(key) || rule.isEmpty())
                return site ? "Each site needs a unique address and at least one override."
                            : "Each app needs one unique name and at least one override.";
            seen.insert(key);
            auto copy = current;
            if (auto error = applyApp(p, copy, rule, this); !error.isEmpty())
                return name + " · " + error;
        }
    }
    return {};
}

QString editSettings(const QJsonObject& raw, QJsonObject& patch) {
    // Binding resets and partial CLI edits should drop obsolete hold times.
    if (!patch.contains("shortcutHoldMs") && !raw["shortcutHoldMs"].toObject().isEmpty()) {
        auto next = raw;
        for (const auto* key : {"shortcutBindings", "toggle", "send", "hold", "open", "pasteLast"})
            if (patch.contains(key))
                next[key] = patch[key];
        const auto durations = boundHoldTimes(next);
        if (durations != raw["shortcutHoldMs"])
            patch["shortcutHoldMs"] = durations;
    }
    const auto active = raw["activeProfile"].toString();
    if (patch.contains("profileScope") && patch.take("profileScope").toString() != active)
        return "The active profile changed. Check the selected profile and try again.";
    auto profiles = raw["profiles"].toArray();
    auto profile = lookup(profiles, active);
    auto values = profile["values"].toObject();
    const auto before = values;
    const auto reset = patch.take("inherit").toArray();
    for (const auto& value : reset)
        values.remove(value.toString());
    const auto current = resolveSettings(raw).values;
    // Keep a complete value on each side. Unlinking then changes only the
    // switch, so the first frame after an unlink is identical on both tabs.
    const auto sync = [&](const QString& link, const QString& recording, const QString& loading,
                          bool inverted = false) {
        if (patch.contains("overlayPreset") || !patch.value(link).toBool(current[link].toBool()))
            return;
        auto counterpart = [inverted](QJsonValue value) {
            return inverted ? QJsonValue(!value.toBool()) : value;
        };
        if (patch.contains(recording))
            patch[loading] = counterpart(patch.value(recording));
        else if (patch.contains(loading))
            patch[recording] = counterpart(patch.value(loading));
        else if (patch.contains(link))
            patch[loading] = counterpart(current[recording]);
    };
    sync("linkOverlayStyle", "style", "loadingStyle");
    sync("linkOverlayColor", "recordingColor", "loadingColor");
    // A recording loop corresponds to a non-reactive loading animation.
    sync("linkOverlayMotion", "recordingLoop", "loadingReactive", true);
    sync("linkOverlayMeter", "meter", "loadingMeter");
    sync("linkOverlayTimer", "timer", "loadingTimer");
    sync("linkOverlayIndicator", "recordingDot", "loadingSpinner");
    // A selected preset is shared. Editing one of the bundled examples makes
    // a private copy on the first change, leaving the examples restorable.
    for (const bool overlay : {false, true}) {
        const auto group = overlay ? "overlayPresets" : "cleanupProfiles";
        const auto field = overlay ? "overlayPreset" : "cleanupProfile";
        const auto keys = overlay ? overlayKeys() : cleanupKeys();
        auto edits = subset(patch, keys);
        if (patch.contains(field)) {
            for (const auto& key : keys)
                values.remove(key);
            continue;
        }
        auto id = current[field].toString();
        if (id.isEmpty() || edits.isEmpty())
            continue;
        auto rows = raw[group].toArray();
        auto row = named(raw, group, id);
        if (row.isEmpty())
            return "The selected preset has changed.";
        if (!validId(id)) {
            id = newId();
            row["id"] = id;
            const auto label = row["name"].toString() + " copy";
            auto name = label;
            for (int i = 2; std::any_of(rows.cbegin(), rows.cend(),
                                        [&](const auto& v) {
                                            return v.toObject()["name"].toString().compare(
                                                       name, Qt::CaseInsensitive) == 0;
                                        });
                 ++i)
                name = label + " " + QString::number(i);
            row["name"] = name;
            patch[field] = id;
            rows.append(row);
        }
        auto fields = row["values"].toObject();
        for (auto it = edits.begin(); it != edits.end(); ++it) {
            fields.insert(it.key(), it.value());
            patch.remove(it.key());
            values.remove(it.key());
        }
        row["values"] = fields;
        for (qsizetype i = 0; i < rows.size(); ++i)
            if (rows.at(i).toObject()["id"] == id)
                rows.replace(i, row);
        patch[group] = rows;
    }
    if (active.isEmpty()) {
        rememberWorkChoices(raw, patch);
        return {};
    }
    const auto keys = profileKeys();
    if (patch.contains("model") || patch.contains("provider")) {
        if (!patch.contains("provider"))
            patch["provider"] = current["provider"];
        if (!patch.contains("model"))
            patch["model"] = current["model"];
    }
    if (patch.contains("cleanupModel") || patch.contains("cleanupProvider")) {
        if (!patch.contains("cleanupProvider"))
            patch["cleanupProvider"] = current["cleanupProvider"];
        if (!patch.contains("cleanupModel"))
            patch["cleanupModel"] = current["cleanupModel"];
    }
    for (const auto& key : keys)
        if (patch.contains(key))
            values.insert(key, patch.take(key));
    if (before != values) {
        profile["values"] = values;
        for (qsizetype i = 0; i < profiles.size(); ++i)
            if (profiles.at(i).toObject()["id"] == active)
                profiles.replace(i, profile);
        patch["profiles"] = profiles;
    }
    return {};
}
} // namespace kol
