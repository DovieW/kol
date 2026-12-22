#include "kolboo_providers.h"
#include "settings.h"
#include <QRegularExpression>
#include <QSet>

namespace kol {
namespace {
const QStringList builtins{"openai", "groq", "fireworks", "assemblyai", "deepgram", "elevenlabs"};
QJsonObject compatibleProvider(const QJsonObject& row, QString& issue) {
    auto base = row["base_url"].toString().trimmed();
    while (base.endsWith('/'))
        base.chop(1);
    QJsonObject item{{"id", customId(base)},
                     {"base", base},
                     {"source", "local"},
                     {"name", row["name"].toString().trimmed()}};
    for (const auto& task : QStringList{"speech", "text"}) {
        const auto prefix = task == "speech" ? QString("stt_") : QString("llm_");
        const auto list = row[prefix + "models"].toArray();
        const auto labels = row[prefix + "model_names"].toObject();
        if (list.size() > 100) {
            issue = "Too many models. Keep at most 100 per task.";
            return {};
        }
        QJsonArray models;
        QSet<QString> seen;
        for (const auto& value : list) {
            const auto id = value.toString().trimmed();
            if (seen.contains(id))
                continue;
            seen.insert(id);
            const auto label = labels[id].toString().trimmed();
            models.append(QJsonObject{{"id", id}, {"label", label}});
        }
        item[task] = models.isEmpty() ? QString("") : models.first().toObject()["id"].toString();
        if (!models.isEmpty())
            item[task + "Models"] = models;
    }
    issue = validateCustomProvider(item);
    return issue.isEmpty() ? item : QJsonObject{};
}
// Keep the locally selected primary model, aliases and image permissions.
// Rerunning import can only add missing models.
QJsonObject mergeModels(QJsonObject existing, const QJsonObject& incoming) {
    for (const auto& task : QStringList{"speech", "text"}) {
        auto rows = existing[task + "Models"].toArray();
        const auto initial = existing[task].toString();
        if (rows.isEmpty() && !initial.isEmpty())
            rows.append(QJsonObject{{"id", initial}, {"label", ""}});
        const auto count = rows.size();
        for (const auto& value : incoming[task + "Models"].toArray()) {
            const auto id = value.toObject()["id"].toString();
            if (!customModelEnabled(existing, task, id))
                rows.append(value);
        }
        if (rows.size() > count) {
            existing[task + "Models"] = rows;
            existing[task] = rows.first().toObject()["id"];
        }
    }
    return existing;
}
} // namespace
bool kolbooBuiltin(const QString& id) {
    return builtins.contains(id);
}
bool kolbooCustom(const QString& id) {
    static const QRegularExpression valid(R"(\Acustom_[a-z0-9_]{1,73}\z)");
    return valid.match(id).hasMatch();
}
KolbooProviders::KolbooProviders(const QJsonObject& old, const QJsonObject& current) {
    for (const auto& id : builtins) {
        rows.append({QJsonObject{{"id", id},
                                 {"legacy", id},
                                 {"exists", true},
                                 {"managed", current[id + "Source"] == "mods"}},
                     {}});
    }
    QHash<QString, QJsonObject> existing;
    for (const auto& value : current["customProviders"].toArray()) {
        auto item = value.toObject();
        existing.insert(item["id"].toString(), item);
    }
    QSet<QString> used;
    const auto custom = old["custom_providers"].toArray();
    for (int i = 0; i < custom.size(); ++i) {
        if (i >= 128) {
            rows.append(
                {QJsonObject{
                     {"name", "Other providers"},
                     {"issue",
                      "Review the remaining providers in Kolboo. Kol supports 32 compatible endpoints."}},
                 {}});
            break;
        }
        const auto source = custom.at(i).toObject();
        const auto legacy = source["id"].toString();
        QString issue;
        auto item = compatibleProvider(source, issue);
        const auto id = item["id"].toString();
        if (!kolbooCustom(legacy))
            issue = "Invalid provider identifier.";
        else if (aliases.contains(legacy) || used.contains(id))
            issue = "This endpoint or provider appears twice in Kolboo.";
        const bool exists = existing.contains(id);
        if (issue.isEmpty() && exists) {
            const auto local = existing.value(id);
            if (local["source"] != "local")
                issue = "Kol already manages this endpoint through an integration.";
            else {
                item = mergeModels(local, item);
                issue = validateCustomProvider(item);
            }
        }
        if (!issue.isEmpty()) {
            const auto name = source["name"].toString().simplified().left(100);
            rows.append({QJsonObject{{"name", name.isEmpty() ? QString("Custom provider") : name},
                                     {"issue", issue}},
                         {}});
            continue;
        }
        aliases.insert(legacy, id);
        used.insert(id);
        rows.append({QJsonObject{{"id", id},
                                 {"legacy", legacy},
                                 {"exists", exists},
                                 {"name", item["name"]},
                                 {"base", item["base"]},
                                 {"update", exists && existing.value(id) != item},
                                 {"speech", item.value("speechModels").toArray().size()},
                                 {"text", item.value("textModels").toArray().size()}},
                     item});
    }
}
QJsonArray KolbooProviders::choices() const {
    QJsonArray result;
    for (const auto& row : rows)
        result.append(row.view);
    return result;
}
QString KolbooProviders::resolve(const QString& legacy, const QJsonObject& settings) const {
    if (kolbooBuiltin(legacy))
        return legacy;
    const auto id = aliases.value(legacy);
    if (!id.isEmpty())
        for (const auto& value : settings["customProviders"].toArray())
            if (value.toObject()["id"] == id)
                return id;
    return {};
}
QString KolbooProviders::apply(const QJsonObject& options, bool local, QJsonObject& next,
                               QJsonObject& summary, QList<ProviderTransfer>& transfers) const {
    auto selected = options["providers"].toObject();
    if (selected.isEmpty())
        return {};
    auto providers = next["customProviders"].toArray();
    QJsonArray decisions;
    int added = 0, updated = 0;
    for (const auto& item : rows) {
        const auto& view = item.view;
        if (view.contains("issue"))
            continue;
        const auto legacy = view["legacy"].toString();
        if (!selected.contains(legacy))
            continue;
        const auto choice = selected.take(legacy).toObject();
        const auto id = view["id"].toString();
        const auto action = choice["key"].toString();
        if (choice.size() != 2 || choice["id"] != id ||
            !QStringList{"keep", "missing", "replace", "new"}.contains(action))
            return "The selected provider changed. Review providers again.";
        if (!item.config.isEmpty()) {
            if (!view["exists"].toBool()) {
                providers.append(item.config);
                ++added;
            } else if (view["update"].toBool()) {
                for (int i = 0; i < providers.size(); ++i)
                    if (providers.at(i).toObject()["id"] == id)
                        providers.replace(i, item.config);
                ++updated;
            }
        }
        if (action == "missing" || action == "replace") {
            if (!local)
                return "Use this computer’s original Kolboo folder to transfer keys, or choose a new "
                       "key.";
            transfers.append({legacy, id, view["base"].toString(), action == "replace"});
        }
        auto decision = view;
        decision["key"] = action;
        decisions.append(decision);
    }
    if (!selected.isEmpty())
        return "The selected providers changed. Refresh the import.";
    if (providers.size() > 32)
        return "Keep at most 32 compatible providers. Uncheck a provider to continue.";
    next["customProviders"] = providers;
    summary["providers"] = decisions;
    summary["addedProviders"] = added;
    summary["updatedProviders"] = updated;
    return {};
}
} // namespace kol
