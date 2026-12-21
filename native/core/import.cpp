#include "import.h"
#include "audio/wave.h"
#include "history.h"
#include "kolboo_store.h"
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
QString shortcut(QJsonObject h) {
    QStringList keys;
    for (auto key : h["modifiers"].toArray()) {
        const auto mod = key.toString().toLower();
        if (mod == "ctrl" || mod == "control")
            keys << "Ctrl";
        else if (mod == "shift")
            keys << "Shift";
        else if (mod == "alt" || mod == "option")
            keys << "Alt";
        else if (mod == "super" || mod == "meta" || mod == "win" || mod == "cmd")
            keys << "Meta";
        else
            return {};
    }
    const auto code = h["key"].toString();
    if (code.isEmpty() || code.contains('+') || code.contains(','))
        return {};
    keys << code;
    return QKeySequence::fromString(keys.join('+'), QKeySequence::PortableText)
        .toString(QKeySequence::PortableText);
}
QJsonObject preferences(const QJsonObject& old, const QJsonObject& current, const QJsonObject& options,
                        QJsonObject& summary) {
    auto next = current;
    int skipped = 0;
    if (options["settings"].toBool()) {
        const auto selection = old["model_selection_transcription"].toObject();
        const auto provider =
            selection.isEmpty() ? old["stt_provider"].toString() : selection["provider_id"].toString();
        const auto model =
            selection.isEmpty() ? old["stt_model"].toString() : selection["model_id"].toString();
        const bool byok = selection.isEmpty() ? old["stt_use_managed_inference"] == false
                                              : selection["source"] == "byok";
        if (byok && !modelInfo(provider, model).isEmpty() && current[provider + "Source"] == "local") {
            next["provider"] = provider;
            next["model"] = model;
        } else if (!provider.isEmpty() || !model.isEmpty())
            ++skipped;
        auto candidate = next;
        if (old["stt_language"].isString()) {
            candidate["language"] = old["stt_language"].toString().toLower();
            if (validate(candidate).isEmpty())
                next = candidate;
            else
                ++skipped;
        }
        if (old["theme"] == "light" || old["theme"] == "dark" || old["theme"] == "system")
            next["theme"] = old["theme"];
    }
    if (options["shortcuts"].toBool()) {
        const QHash<QString, QString> actions{{"toggle", "toggle"},
                                              {"stop_and_send", "send"},
                                              {"hold", "hold"},
                                              {"paste_last", "pasteLast"},
                                              {"show_window", "open"}};
        QSet<QString> seen;
        auto candidate = next;
        auto shortcuts = old["hotkey_shortcuts"].toArray();
        if (!old.contains("hotkey_shortcuts")) {
            for (auto type : QStringList{"toggle", "hold", "paste_last"}) {
                if (old[type + "_hotkey"].isObject())
                    shortcuts << QJsonObject{{"type", type}, {"hotkey", old[type + "_hotkey"]}};
            }
        }
        for (auto value : shortcuts) {
            const auto card = value.toObject();
            const auto action = actions.value(card["type"].toString());
            const auto keys = shortcut(card["hotkey"].toObject());
            if (action.isEmpty() || keys.isEmpty() || seen.contains(action)) {
                ++skipped;
                continue;
            }
            candidate[action] = keys;
            seen.insert(action);
        }
        // Validate together: an F3/F4 swap must not fail halfway through.
        if (validate(candidate).isEmpty())
            next = candidate;
        else
            skipped += seen.size();
    }
    int added = 0;
    if (options["words"].toBool()) {
        auto words = next["vocabulary"].toArray();
        const auto entries = old["stt_vocabulary"].toObject()["entries"].toArray();
        for (auto item : entries) {
            const auto entry = item.toObject();
            const auto term = entry["term"].toString().trimmed();
            QString scope;
            if (!entry["model"].isNull() && !entry["model"].isUndefined()) {
                const auto fields = entry["model"].toString().split("::");
                if (fields.size() != 2 || modelInfo(fields[0], fields[1]).isEmpty()) {
                    ++skipped;
                    continue;
                }
                scope = fields[1];
            }
            const QJsonObject word{{"word", term}, {"model", scope.isNull() ? QString("") : scope}};
            if (words.contains(word))
                continue;
            auto candidate = next;
            auto plus = words;
            plus.append(word);
            candidate["vocabulary"] = plus;
            if (!validate(candidate).isEmpty()) {
                ++skipped;
                continue;
            }
            next = candidate;
            words = plus;
            ++added;
        }
    }
    QJsonObject patch, changes;
    for (auto it = next.begin(); it != next.end(); ++it) {
        if (it.value() == current[it.key()])
            continue;
        patch.insert(it.key(), it.value());
        if (it.key() != "vocabulary")
            changes.insert(it.key(), it.value());
    }
    summary["changes"] = changes;
    summary["words"] = added;
    summary["unsupported"] = skipped;
    return patch;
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
ImportReport importKolboo(const QString& root, const QJsonObject& current, const QJsonObject& options,
                          bool apply, const QString& previewToken, const ImportTask& task) {
    ImportReport report;
    auto& summary = report.summary;
    const auto error = [](const QString& message) { return ImportReport{{}, {}, message}; };
    const QString source =
        options["folder"].toString().isEmpty() ? kolbooFolder() : options["folder"].toString();
    const QFileInfo dir(source);
    if (!dir.isDir() || dir.isSymLink() || dir.canonicalFilePath() == QFileInfo(root).canonicalFilePath())
        return error("Choose the Kolboo data folder containing settings.json or history.json.");
    const auto base = dir.canonicalFilePath();
    const bool prefs =
        options["settings"].toBool() || options["shortcuts"].toBool() || options["words"].toBool();
    const bool audio = options["audio"].toBool();
    const bool text = options["history"].toBool();
    const bool move = audio && options["transfer"] == "move";
    const auto mode = options["mode"].toString("all");
    if (!QStringList{"all", "dictation", "meeting"}.contains(mode))
        return error("Choose which history types to import.");
    if (apply && move && previewToken.isEmpty())
        return error("Preview and confirm before moving recordings.");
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
        report.patch = preferences(settings, current, options, summary);
    }
    QList<Entry> entries;
    int skipped = 0, duplicates = 0, waves = 0, missing = 0, edits = 0;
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
            if (prior && (!text || held.text) && (!audio || held.audio) && !resume) {
                ++duplicates;
                continue;
            }
            const auto model = item["stt_model"].toString();
            const auto provider = item["stt_provider"].toString();
            const bool recognized = !modelInfo(provider, model).isEmpty();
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
                    const auto path = editsDir + "/" + digest(key.toUtf8()) + ".json";
                    const auto file = QFileInfo::exists(path) ? path : path + ".bak";
                    if (KolbooStore::safeChild(editsDir, file)) {
                        const auto edit = readObject(file, 4 * MiB, hash);
                        if (edit["revision"].toInteger(-1) >= floor && edit["text"].isString() &&
                            edit["text"].toString().size() <= 1000000) {
                            row["edited"] = edit["text"];
                            ++edits;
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
                const auto source = KolbooStore::sourceId(base, name);
                if (resume && (held.source != source || !QFileInfo::exists(path))) {
                    // The source is already in Kol. There is nothing to move.
                } else if (!name.isEmpty() && !KolbooStore::validName(name)) {
                    ++invalidNames;
                    ++missing;
                } else if (name.isEmpty() || !KolbooStore::safeChild(audioDir, path))
                    ++missing;
                else if (!(format = inspectWave(path)).valid())
                    ++unsupportedAudio;
                else {
                    file = path;
                    const QFileInfo info(file);
                    modified = info.lastModified().toMSecsSinceEpoch();
                    if (!remaining.contains(name))
                        total += info.size();
                    if (!format.canonical)
                        ++converted;
                    rates.insert(format.format.sampleRate());
                    row["source"] = source;
                    row["bytes"] = format.pcmBytes;
                    ++waves;
                    ++remaining[name];
                    hash.addData(QByteArray::number(modified));
                    hash.addData(QByteArray::number(info.size()));
                }
            }
            if (file.isEmpty() && !row.contains("raw")) {
                if (prior)
                    ++duplicates;
                else if ((audio && !retained(created, now, current["audioDays"].toInt())) ||
                         (text && !retained(created, now, current["textDays"].toInt())))
                    ++expired;
                else
                    ++skipped;
                continue;
            }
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
                    const auto format = inspectWave(entry.audio);
                    if (!KolbooStore::safeChild(base + "/recordings", entry.audio) ||
                        info.lastModified().toMSecsSinceEpoch() != entry.modified ||
                        format.format != entry.format.format || format.bits != entry.format.bits ||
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
        } else
            task.status(done, entries.size(), "Saved");
    }
    return report;
}
} // namespace kol
