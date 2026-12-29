#include "import.h"
#include "audio/wave.h"
#include "history.h"
#include "kolboo_store.h"
#include "platform/shortcuts.h"
#include "profiles.h"
#include "providers/network_proxy.h"
#include "settings.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeySequence>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>
#include <algorithm>

namespace kol {
QString kolbooFolder() {
#ifdef Q_OS_WIN
    return qEnvironmentVariable("APPDATA") + "/com.kolboo.app";
#else
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/com.kolboo.app";
#endif
}
namespace {
constexpr qint64 MiB = 1024 * 1024;
QString digest(QByteArrayView value) {
    return QString::fromLatin1(QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex());
}
QJsonObject readObject(const QString& path, qint64 limit, QCryptographicHash& hash) {
    const QFileInfo info(path);
    QFile file(path);
    if (info.isSymLink() || !info.isFile() || info.size() > limit || !file.open(QIODevice::ReadOnly))
        return {};
    const auto bytes = file.read(limit + 1);
    if (bytes.size() > limit || file.error() != QFile::NoError)
        return {};
    hash.addData(bytes);
    return QJsonDocument::fromJson(bytes).object();
}
QString shortcut(const QJsonObject& h) {
    // Kolboo stores physical modifiers. Qt maps portable Ctrl to Command
    // and Meta to Control on Apple keyboards.
#ifdef Q_OS_MACOS
    constexpr auto control = "Meta", system = "Ctrl";
#else
    constexpr auto control = "Ctrl", system = "Meta";
#endif
    QStringList keys;
    for (auto key : h["modifiers"].toArray()) {
        const auto mod = key.toString().toLower();
        if (mod == "ctrl" || mod == "control")
            keys << control;
        else if (mod == "shift")
            keys << "Shift";
        else if (mod == "alt" || mod == "option")
            keys << "Alt";
        else if (mod == "super" || mod == "meta" || mod == "win" || mod == "cmd" || mod == "command")
            keys << system;
        else if (mod == "mod")
            keys << "Ctrl";
        else
            return {};
    }
    auto code = h["key"].toString();
    if ((code.startsWith("Key") && code.size() == 4) || (code.startsWith("Digit") && code.size() == 6))
        code = code.right(1);
    if (code.startsWith("Arrow"))
        code = code.mid(5);
    if (code == "Enter")
        code = "Return";
    else if (code == "PageUp")
        code = "PgUp";
    else if (code == "PageDown")
        code = "PgDown";
    if (code.isEmpty() || code.contains('+') || code.contains(','))
        return {};
    keys << code;
    return QKeySequence::fromString(keys.join('+'), QKeySequence::PortableText)
        .toString(QKeySequence::PortableText);
}
QString preferences(const QJsonObject& old, const QJsonObject& current, const QJsonObject& options,
                    bool local, ImportReport& report) {
    auto& summary = report.summary;
    auto next = current;
    const KolbooProviders providers(old, current);
    if (auto issue = providers.apply(options, local, next, summary, report.transfers); !issue.isEmpty())
        return issue;
    int skipped = 0;
    QJsonArray reasons;
    const auto skip = [&](const QString& why, int amount = 1) {
        skipped += amount;
        if (reasons.size() < 10 && !reasons.contains(why))
            reasons.append(why);
    };
    const auto selected = [&](const QString& id) {
        return !options.contains("providers") || options["providers"].toObject().contains(id);
    };
    if (options["settings"].toBool()) {
        if (options["desktopPreferences"].toBool()) {
            // Only map preferences that Kol can express. Never infer permission
            // to submit text, capture a screen, or change retention settings.
            for (const auto& [legacy, field] : {
                     std::pair{"sound_enabled", "readySound"},
                     std::pair{"output_smart_paste_protection", "protectPasteFocus"},
                     std::pair{"overlay_show_detailed_loading", "statusWords"}})
                if (old[legacy].isBool())
                    next[field] = old[legacy];
            const auto output = old["output_mode"];
            if (output == "clipboard" || output == "paste" || output == "paste_and_clipboard") {
                next["paste"] = true;
                next["plasmaPaste"] = output == "clipboard" ? "copy" : defaultPasteMode();
            }
            static const QHash<QString, QString> positions{
                {"top-left", "topLeft"}, {"top-center", "top"}, {"top-right", "topRight"},
                {"bottom-left", "bottomLeft"}, {"bottom-center", "bottom"}, {"bottom-right", "bottomRight"}};
            const auto position = old["widget_position"].toString();
            if (old["overlay_mode"] == "never")
                next["overlay"] = "off";
            else if (positions.contains(position))
                next["overlay"] = positions.value(position);
            if (options["cleanupChoice"].toBool() && old["rewrite_llm_enabled"].isBool())
                next["cleanup"] = old["rewrite_llm_enabled"];
        }
        if (options["networkProxy"].toBool() && old.contains("proxy_settings")) {
            QJsonObject proxy;
            bool skippedTrust = false;
            if (!old["proxy_settings"].isObject())
                return "Cannot read Kolboo proxy settings. Choose a network proxy explicitly.";
            if (auto error = importNetworkProxy(old["proxy_settings"].toObject(), proxy, skippedTrust);
                !error.isEmpty())
                return error;
            next["networkProxy"] = proxy;
            summary["skippedTrust"] = skippedTrust;
        }
        for (const auto& task : QStringList{"transcription", "rewrite"}) {
            const auto selection = old["model_selection_" + task].toObject();
            const bool speech = task == "transcription";
            if (selection.isEmpty() && !speech)
                continue;
            const auto label = speech ? QString("Dictation model") : QString("Cleanup model");
            const auto source = selection.isEmpty() ? old["stt_provider"].toString()
                                                    : selection["provider_id"].toString();
            auto model =
                selection.isEmpty() ? old["stt_model"].toString() : selection["model_id"].toString();
            if ((source.isEmpty() && model.isEmpty()) || !selected(source))
                continue;
            const auto provider = providers.resolve(source, next);
            const bool byok = selection.isEmpty() ? old["stt_use_managed_inference"] == false
                                                  : selection["source"] == "byok";
            if (!byok) {
                skip(label + " uses a managed account in the source app.");
                continue;
            }
            if (provider.isEmpty() || next.value(provider + "Source") == "mods") {
                skip(label + " needs an available provider with a local key.");
                continue;
            }
            if (speech && provider == "openai" &&
                QStringList{"gpt-4o-transcribe", "gpt-4o-mini-transcribe", "whisper-1"}.contains(model))
                model = "gpt-transcribe";
            auto candidate = next;
            candidate[speech ? "provider" : "cleanupProvider"] = provider;
            candidate[speech ? "model" : "cleanupModel"] = model;
            if (!speech) {
                candidate["serviceTier"] = "default";
                candidate["effort"] = "auto";
            }
            if (validateValues(candidate).isEmpty())
                next = candidate;
            else
                skip(label + " is unavailable. Choose another model in Settings.");
        }
        if (old["stt_language"].isString()) {
            auto candidate = next;
            candidate["language"] = old["stt_language"].toString().trimmed().toLower();
            if (candidate["language"] == "")
                candidate["language"] = "auto";
            if (validateValues(candidate).isEmpty())
                next = candidate;
            else
                skip("Language must be auto or a two-letter code.");
        }
        if (old["theme"] == "light" || old["theme"] == "dark" || old["theme"] == "system")
            next["theme"] = old["theme"];
    }
    if (options["shortcuts"].toBool()) {
        const QHash<QString, QString> actions{{"toggle", "start"},
                                              {"stop_and_send", "send"},
                                              {"hold", "hold"},
                                              {"paste_last", "pasteLast"},
                                              {"show_window", "open"}};
        auto cards = old["hotkey_shortcuts"].toArray();
        if (!old.contains("hotkey_shortcuts"))
            for (const auto& type : QStringList{"toggle", "hold", "paste_last"})
                if (old[type + "_hotkey"].isObject())
                    cards.append(QJsonObject{{"type", type}, {"hotkey", old[type + "_hotkey"]}});
        QMap<QString, QJsonArray> incoming;
        for (const auto& item : cards) {
            const auto card = item.toObject();
            if (!card["hotkey"].isObject())
                continue;
            const auto type = card["type"].toString();
            const auto action = actions.value(type);
            if (action.isEmpty()) {
                if (type.startsWith("quick_ask"))
                    skip("Quick Ask shortcuts have no equivalent.");
                else if (type == "retry")
                    skip("Retry is available from history without a global shortcut.");
                else
                    skip("An unsupported shortcut was skipped.");
                continue;
            }
            const auto key = shortcut(card["hotkey"].toObject());
            QJsonObject check{{"shortcutBindings", QJsonObject{{action, QJsonArray{key}}}}};
            if (auto issue = validateShortcuts(check); !issue.isEmpty()) {
                skip(shortcutLabel(action) + " · " + issue);
                continue;
            }
            const auto sequence = QKeySequence::fromString(key, QKeySequence::PortableText);
            if (!platformShortcutSupported(sequence)) {
                skip(shortcutLabel(action) + " · " + sequence.toString(QKeySequence::NativeText) +
                     " is unavailable on this system.");
                continue;
            }
            auto& keys = incoming[action];
            if (keys.contains(key))
                continue;
            if (keys.size() >= 8) {
                skip(shortcutLabel(action) + " already has eight shortcuts.");
                continue;
            }
            keys.append(key);
        }
        if (incoming.contains("start")) {
            QJsonArray stops;
            for (const auto& key : incoming.value("start"))
                if (!incoming.value("send").contains(key))
                    stops.append(key);
            incoming.insert("stop", stops);
        }
        // Validate state-specific sets together so F3/F4 swaps survive. If
        // they conflict, keep unrelated valid actions and explain the rest.
        const auto previous = shortcutActions(next);
        auto merged = previous;
        for (auto it = incoming.cbegin(); it != incoming.cend(); ++it)
            merged[it.key()] = it.value();
        auto validateMap = [](const QJsonObject& map) {
            return validateShortcuts({{"shortcutBindings", map}});
        };
        if (!validateMap(merged).isEmpty()) {
            merged = previous;
            for (auto it = incoming.cbegin(); it != incoming.cend(); ++it) {
                auto partial = merged;
                partial[it.key()] = it.value();
                const auto issue = validateMap(partial);
                if (issue.isEmpty())
                    merged = partial;
                else
                    skip(shortcutLabel(it.key()) + " · " + issue);
            }
        }
        if (merged != previous) {
            next["shortcutBindings"] = merged;
            next["shortcutHoldMs"] = boundHoldTimes(next);
            const auto first = [&](const QString& action) {
                const auto list = merged[action].toArray();
                return list.isEmpty() ? QString("") : list.first().toString();
            };
            if (merged["start"] == merged["stop"])
                next["toggle"] = first("start");
            for (const auto& action : QStringList{"send", "hold", "open", "pasteLast"})
                if (incoming.contains(action))
                    next[action] = first(action);
        }
    }
    int added = 0;
    if (options["words"].toBool()) {
        auto words = next["vocabulary"].toArray();
        QSet<QPair<QString, QString>> seen;
        for (const auto& word : words)
            seen.insert({word.toObject()["word"].toString(), word.toObject()["model"].toString()});
        QHash<QString, int> remaining;
        QHash<QString, QSet<QString>> hints;
        for (const auto& item : dictationModels()) {
            const auto entry = item.toObject();
            if (!entry["prompt"].toBool())
                continue;
            const auto model = entry["id"].toString();
            auto config = next;
            config["model"] = model;
            config["provider"] = entry["provider"];
            const auto used = spellingHint(config);
            remaining[model] = (entry["provider"] == "groq" ? 224 : 2048) - int(used.toUtf8().size());
            for (const auto& value : words) {
                const auto rule = value.toObject();
                if (rule["model"] == model || rule["model"] == "")
                    hints[model].insert(rule["word"].toString());
            }
        }
        for (const auto& item : old["stt_vocabulary"].toObject()["entries"].toArray()) {
            const auto entry = item.toObject();
            const auto term = entry["term"].toString().trimmed();
            QString scope = "";
            if (!entry["model"].isNull() && !entry["model"].isUndefined()) {
                const auto fields = entry["model"].toString().split("::");
                if (fields.size() != 2) {
                    skip("Some spelling hints have invalid model scopes.");
                    continue;
                }
                const auto provider = providers.resolve(fields[0], next);
                scope = fields[1];
                if (modelInfo(provider, scope).isEmpty()) {
                    bool supported = false;
                    for (const auto& value : next["customProviders"].toArray())
                        if (value.toObject()["id"] == provider &&
                            customModelEnabled(value.toObject(), "speech", scope))
                            supported = true;
                    if (!supported) {
                        skip("Some spelling hints belong to unavailable models.");
                        continue;
                    }
                }
            }
            if (seen.contains({term, scope}))
                continue;
            if (words.size() >= 1000 || term.isEmpty() || term.size() > 128 || term.contains('\n') ||
                term.contains('\r')) {
                skip("Some spelling hints exceed the list or word limits.");
                continue;
            }
            const auto bytes = term.toUtf8().size();
            QStringList targets;
            bool fits = true;
            for (auto it = remaining.cbegin(); it != remaining.cend(); ++it) {
                if ((!scope.isEmpty() && scope != it.key()) || hints[it.key()].contains(term))
                    continue;
                if (bytes + (hints[it.key()].isEmpty() ? 0 : 2) > it.value()) {
                    fits = false;
                    break;
                }
                targets.append(it.key());
            }
            if (!fits) {
                skip("Some spelling hints exceed the model’s prompt limit.");
                continue;
            }
            for (const auto& key : targets) {
                remaining[key] -= bytes + (hints[key].isEmpty() ? 0 : 2);
                hints[key].insert(term);
            }
            seen.insert({term, scope});
            words.append(QJsonObject{{"word", term}, {"model", scope}});
            ++added;
        }
        next["vocabulary"] = words;
        if (added && !validateValues(next).isEmpty()) {
            next["vocabulary"] = current["vocabulary"];
            skip("Spelling hints exceed the cleanup instructions limit.", added);
            added = 0;
        }
    }
    if (auto issue = validate(next); !issue.isEmpty())
        return "Check your import choices. " + issue;
    if (QJsonDocument(next).toJson().size() > 1024 * 1024)
        return "The selected settings exceed Kol’s limit. Choose fewer items.";
    QJsonObject changes;
    for (auto it = next.constBegin(); it != next.constEnd(); ++it) {
        if (it.value() == current[it.key()])
            continue;
        report.patch.insert(it.key(), it.value());
        if (it.key() != "vocabulary" && it.key() != "customProviders" && it.key() != "networkProxy")
            changes.insert(it.key(), it.value());
    }
    summary["changes"] = changes;
    summary["words"] = added;
    summary["unsupported"] = skipped;
    summary["reasons"] = reasons;
    return {};
}
struct Entry {
    QJsonObject row;
    QString audio;
    QString name;
    WaveSource format;
    qint64 modified = 0;
    bool resume = false;
};
bool retained(qint64 created, qint64 now, int days) {
    return !days || created >= now - qint64(days) * 86400000;
}
} // namespace
// Resolve legacy placeholders for the current stats view only. Never change
// the provider or make a legacy model available for new requests.
QHash<QString, QString> kolbooSpeechModels(const QString& folder) {
    QHash<QString, QString> models;
    const QFileInfo dir(folder);
    if (!dir.isDir() || dir.isSymLink())
        return models;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const auto history = readObject(dir.canonicalFilePath() + "/history.json", 128 * MiB, hash);
    const auto entries = history["entries"].toArray();
    for (const auto& value : entries) {
        const auto item = value.toObject();
        const auto key = item["id"].toString();
        const auto model = item["stt_model"].toString();
        if (!key.isEmpty() && validCustomModel(model))
            models.insert(digest("kolboo:" + key.toUtf8()).left(32), model);
    }
    return models;
}

QJsonObject inspectKolboo(const QString& folder, const QJsonObject& current) {
    const QFileInfo dir(folder.isEmpty() ? kolbooFolder() : folder);
    if (!dir.isDir() || dir.isSymLink())
        return {};
    const auto base = dir.canonicalFilePath();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const auto settings = readObject(base + "/settings.json", 8 * MiB, hash);
    const auto history = QFileInfo(base + "/history.json");
    const bool local =
        base == QFileInfo(kolbooFolder()).canonicalFilePath() && !QFileInfo(kolbooFolder()).isSymLink();
    return {
        {"settings", !settings.isEmpty()},
        {"history", history.isFile() && !history.isSymLink()},
        {"local", local},
        {"providers", settings.isEmpty() ? QJsonArray{} : KolbooProviders(settings, current).choices()}};
}
ImportReport importKolboo(const QString& root, const QJsonObject& current, const QJsonObject& options,
                          bool apply, const QString& previewToken, const ImportTask& task) {
    ImportReport report;
    auto& summary = report.summary;
    const auto error = [](const QString& message) { return ImportReport{{}, {}, message, {}}; };
    const QString source =
        options["folder"].toString().isEmpty() ? kolbooFolder() : options["folder"].toString();
    const QFileInfo dir(source);
    if (!dir.isDir() || dir.isSymLink() || dir.canonicalFilePath() == QFileInfo(root).canonicalFilePath())
        return error("Choose the Kolboo data folder containing settings.json or history.json.");
    const auto base = dir.canonicalFilePath();
    const bool prefs = options["settings"].toBool() || options["shortcuts"].toBool() ||
                       options["words"].toBool() || !options["providers"].toObject().isEmpty();
    const bool audio = options["audio"].toBool();
    const bool text = options["history"].toBool();
    const bool move = audio && options["transfer"] == "move";
    const auto mode = options["mode"].toString("all");
    if (!QStringList{"all", "dictation", "meeting"}.contains(mode))
        return error("Choose which history types to import.");
    if (apply && (move || !options["providers"].toObject().isEmpty()) && previewToken.isEmpty())
        return error("Preview and confirm before importing providers or moving recordings.");
    if (!prefs && !audio && !text)
        return error("Choose at least one item to import.");
    if ((audio && !current["keepAudio"].toBool()) || (text && !current["keepText"].toBool()))
        return error("Import only the history types enabled under Data & privacy.");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(base.toUtf8());
    hash.addData(QJsonDocument(current).toJson(QJsonDocument::Compact));
    hash.addData(QJsonDocument(options).toJson(QJsonDocument::Compact));
    if (prefs) {
        const auto settings = readObject(base + "/settings.json", 8 * MiB, hash);
        if (settings.isEmpty())
            return error("Cannot read Kolboo settings. Choose another folder or deselect settings, "
                         "shortcuts and vocabulary.");
        const auto app = QFileInfo(kolbooFolder());
        const bool local = base == app.canonicalFilePath() && !app.isSymLink();
        if (const auto issue = preferences(settings, current, options, local, report); !issue.isEmpty())
            return error(issue);
    }
    QHash<QString, QString> aliases;
    for (const auto& item : summary["providers"].toArray()) {
        const auto row = item.toObject();
        aliases.insert(row["legacy"].toString(), row["id"].toString());
    }
    QList<Entry> entries;
    int skipped = 0, duplicates = 0, waves = 0, missing = 0, edits = 0, identified = 0;
    qint64 total = 0;
    int unsupportedAudio = 0, invalidNames = 0, converted = 0, expired = 0, backfills = 0, outOfScope = 0;
    QHash<QString, int> remaining;
    QSet<int> rates;
    if (audio || text) {
        task.status(0, 0, "Reading history");
        const auto history = readObject(base + "/history.json", 128 * MiB, hash);
        if (!history["entries"].isArray())
            return error(
                "Cannot read Kolboo history (up to 128 MiB). Choose another folder or deselect history.");
        const auto old = history["entries"].toArray();
        if (old.size() > 100000)
            return error("The source library exceeds 100,000 entries.");
        const auto floor = history["edit_revision_floor"].toInteger();
        if (floor < 0 ||
            (history.contains("edit_revision_floor") && history["edit_revision_floor"].toInteger(-1) < 0))
            return error("The source library has an invalid privacy revision.");
        const QString editsDir = base + "/history-edits";
        const QString audioDir = base + "/recordings";
        // Reuse metadata only during the scan. Apply rechecks each path
        // against fresh directory and file information before staging it.
        const QFileInfo editsFolder(editsDir), audioFolder(audioDir);
        const bool hasEdits = text && editsFolder.isDir() && !editsFolder.isSymLink();
        const auto now = QDateTime::currentMSecsSinceEpoch();
        History existing(root);
        const auto hasLibrary = QFileInfo::exists(root + "/dictations.sqlite3");
        QHash<QString, KolbooStore::Seen> imported;
        QSet<QString> moved;
        if (hasLibrary && (!existing.openReadOnly() || !KolbooStore(existing).load(imported, moved)))
            return error("Cannot read the destination library.");
        QSet<QString> seen;
        int scanned = 0;
        for (const auto& value : old) {
            if (task.stopped())
                return error("Preview cancelled.");
            if (scanned++ % 100 == 0)
                task.status(scanned, old.size(), "Checking history");
            const auto item = value.toObject();
            const auto kind = item["recording_mode"].toString("dictation");
            if (mode != "all" && kind != mode) {
                ++outOfScope;
                continue;
            }
            const auto key = item["id"].toString();
            const auto id = digest("kolboo:" + key.toUtf8()).left(32);
            const auto stamp = QDateTime::fromString(item["timestamp"].toString(), Qt::ISODate);
            const auto created = stamp.toMSecsSinceEpoch();
            if (key.isEmpty() || key.size() > 256 || !stamp.isValid() || created <= 0 ||
                created > now + 86400000 || (item.contains("status") && item["status"] != "success")) {
                ++skipped;
                continue;
            }
            if (seen.contains(id)) {
                ++duplicates;
                continue;
            }
            seen.insert(id);
            const auto held = imported.value(id);
            const bool prior = imported.contains(id);
            const bool resume = move && held.audio && moved.contains(held.source);
            // Kol 3 used the same deterministic IDs but had no origin table.
            // Match old copies only against the selected source history. Keep
            // their files independent, even when moving new recordings.
            const bool identify = held.needsOrigin && ((text && held.text) || (audio && held.audio));
            if (prior && !identify && (!text || held.text) && (!audio || held.audio) && !resume) {
                ++duplicates;
                continue;
            }
            const auto model = item["stt_model"].toString();
            const auto previous = item["stt_provider"].toString();
            const auto provider = aliases.value(previous, previous);
            const bool recognized =
                !modelInfo(provider, model).isEmpty() ||
                ((aliases.contains(previous) || kolbooBuiltin(provider)) && validCustomModel(model));
            QJsonObject row{{"created", created},
                            {"id", id},
                            {"model", recognized ? model : "Imported"},
                            {"provider", recognized ? provider : "Kolboo"},
                            {"bytes", 0}};
            row["mode"] = kind == "meeting" ? "meeting" : "dictation";
            row["existing"] = prior;
            const auto duration = item["duration_seconds"].toDouble();
            if (duration > 0 && duration < 31536000)
                row["seconds"] = duration;
            if (text && !held.text && retained(created, now, current["textDays"].toInt())) {
                const auto final = item["text"].toString();
                const auto raw = item["original_stt_text"].toString();
                if (!final.isEmpty() && (raw.size() + final.size()) <= 1000000) {
                    row["raw"] = raw.isEmpty() ? final : raw;
                    if (!raw.isEmpty() && raw != final)
                        row["cleaned"] = final;
                    if (hasEdits) {
                        const auto path = editsDir + "/" + digest(key.toUtf8()) + ".json";
                        QFileInfo file(path);
                        if (!file.exists())
                            file.setFile(path + ".bak");
                        if (KolbooStore::safeChild(editsFolder, file)) {
                            const auto edit = readObject(file.filePath(), 4 * MiB, hash);
                            if (edit["revision"].toInteger(-1) >= floor && edit["text"].isString() &&
                                edit["text"].toString().size() <= 1000000) {
                                row["edited"] = edit["text"];
                                ++edits;
                            }
                        }
                    }
                }
            }
            QString file, name;
            WaveSource format;
            qint64 modified = 0;
            if (audio && (!held.audio || resume) &&
                retained(created, now, current["audioDays"].toInt())) {
                name = item["recording_request_id"].toString();
                const auto path = audioDir + "/" + name + ".wav";
                const QFileInfo info(path);
                const auto sourceId = KolbooStore::sourceId(base, name);
                if (resume && (held.source != sourceId || !info.exists())) {
                    // The source is already in Kol. There is nothing to move.
                } else if (!name.isEmpty() && !KolbooStore::validName(name)) {
                    ++invalidNames;
                    ++missing;
                } else if (name.isEmpty() || !KolbooStore::safeChild(audioFolder, info))
                    ++missing;
                else if (!(format = inspectWave(info)).valid())
                    ++unsupportedAudio;
                else {
                    file = path;
                    modified = info.lastModified().toMSecsSinceEpoch();
                    if (!remaining.contains(name))
                        total += info.size();
                    if (!format.canonical)
                        ++converted;
                    rates.insert(format.format.sampleRate());
                    // Only Move joins this entry to the return journal. A retry
                    // can reference a WAV another entry imported with Copy.
                    if (move)
                        row["source"] = sourceId;
                    row["bytes"] = format.pcmBytes;
                    ++waves;
                    ++remaining[name];
                    hash.addData(QByteArray::number(modified));
                    hash.addData(QByteArray::number(info.size()));
                }
            }
            if (!identify && file.isEmpty() && !row.contains("raw")) {
                if (prior)
                    ++duplicates;
                else if ((audio && !retained(created, now, current["audioDays"].toInt())) ||
                         (text && !retained(created, now, current["textDays"].toInt())))
                    ++expired;
                else
                    ++skipped;
                continue;
            }
            if (identify)
                ++identified;
            if (prior)
                ++backfills;
            hash.addData(id.toLatin1());
            hash.addData(QJsonDocument(row).toJson(QJsonDocument::Compact));
            entries.append({row, file, name, format, modified, resume && !file.isEmpty()});
        }
    }
    QJsonArray audioRates;
    auto sortedRates = rates.values();
    std::sort(sortedRates.begin(), sortedRates.end());
    for (int rate : sortedRates)
        audioRates.append(rate);
    summary["rates"] = audioRates;
    summary["backfills"] = backfills;
    summary["identified"] = identified;
    summary["expired"] = expired;
    summary["filtered"] = outOfScope;
    summary["converted"] = converted;
    summary["unsupportedAudio"] = unsupportedAudio;
    summary["invalidNames"] = invalidNames;
    summary["originals"] = remaining.size();
    summary["move"] = move;
    summary["entries"] = entries.size();
    summary["audioFiles"] = waves;
    summary["audioBytes"] = total;
    summary["missingAudio"] = missing;
    summary["edits"] = edits;
    summary["skipped"] = skipped;
    summary["duplicates"] = duplicates;
    summary["applied"] = apply;
    const auto token = QString::fromLatin1(hash.result().toHex());
    if (!apply) {
        summary["token"] = token;
        return report;
    }
    if (!previewToken.isEmpty() && previewToken != token)
        return error("The source or settings changed. Preview the import again.");
    if (!entries.isEmpty()) {
        History library(root);
        if (!library.open())
            return error("Cannot open the destination library.");
        KolbooStore store(library);
        QHash<QString, QByteArray> expected;
        int done = 0, moved = 0;
        // Reserve a bounded batch before writing any WAV. Interrupted
        // reservations are removed by normal startup recovery. All file I/O
        // happens outside transactions and no original is touched until commit.
        while (done < entries.size() && !task.stopped()) {
            QList<QJsonObject> batch, audioRows;
            qint64 bytes = 0;
            int end = done;
            while (end < entries.size() && end - done < 256 && bytes < 32 * MiB) {
                const auto& entry = entries.at(end++);
                if (entry.audio.isEmpty() || entry.resume)
                    continue;
                audioRows.append(entry.row);
                bytes += entry.format.pcmBytes;
            }
            if (!store.reserve(audioRows))
                return error("Cannot prepare the destination. Close other imports and check free space.");
            QStringList written;
            auto cancel = qScopeGuard([&] { store.abandon(audioRows, written); });
            for (int index = done; index < end && !task.stopped(); ++index) {
                const auto& entry = entries.at(index);
                if (index == done || index % 32 == 0)
                    task.status(index, entries.size(), "Importing");
                auto row = entry.row;
                if (!entry.audio.isEmpty()) {
                    const auto info = QFileInfo(entry.audio);
                    if (!KolbooStore::safeChild(QFileInfo(base + "/recordings"), info) ||
                        info.lastModified().toMSecsSinceEpoch() != entry.modified)
                        return error("A recording changed. Preview again to continue.");
                    const auto format = inspectWave(info);
                    if (format.format != entry.format.format || format.bits != entry.format.bits ||
                        format.size != entry.format.size || format.offset != entry.format.offset ||
                        format.canonical != entry.format.canonical ||
                        format.pcmBytes != entry.format.pcmBytes)
                        return error("A recording changed. Preview again to continue.");
                    if (move && !expected.contains(entry.name)) {
                        expected.insert(entry.name, KolbooStore::signature(entry.audio, task.cancelled));
                        if (task.stopped())
                            break;
                        if (expected[entry.name].isEmpty())
                            return error("Cannot verify a recording. Check access and retry.");
                    }
                    if (!entry.resume) {
                        const auto dest = library.audioPath(row["id"].toString());
                        const bool wrote = KolbooStore::stageAudio(entry.audio, entry.format, dest, move,
                                                                   task.cancelled);
                        if (wrote)
                            written.append(row["id"].toString());
                        if (task.stopped())
                            break;
                        if (!wrote || audioBytes(dest) != entry.format.pcmBytes)
                            return error("Cannot copy audio. Check free space and preview again. "
                                         "Finished entries are kept.");
                    }
                    if (move && --remaining[entry.name] == 0) {
                        row["canonical"] = entry.format.canonical;
                        row["folder"] = base;
                        row["recording"] = entry.name;
                        row["signature"] = QString::fromLatin1(expected.take(entry.name).toHex());
                        row["fileSize"] = info.size();
                    }
                }
                batch << row;
            }
            if (task.stopped())
                break;
            if (!store.commit(batch))
                return error("Cannot save transcripts. Check free space and retry.");
            cancel.dismiss();
            done = end;
            if (move && !store.move(batch, moved, task.cancelled)) {
                if (task.stopped())
                    break;
                return error("Imported the entries but could not finish moving their audio. Close Kolboo "
                             "and preview again. The original files are protected.");
            }
        }
        summary["moved"] = moved;
        summary["entries"] = done;
        if (task.stopped()) {
            summary["cancelled"] = true;
            report.patch = {};
            report.transfers.clear();
        } else
            task.status(done, entries.size(), "Saved");
    }
    return report;
}
} // namespace kol
