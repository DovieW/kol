#include "audio/wave.h"
#include "core/history.h"
#include "core/import.h"
#include "core/kolboo_store.h"
#include "core/settings.h"
#include "platform/shortcuts.h"
#include "providers/provider.h"
#include <QCryptographicHash>
#include <QtEndian>
#include <QtTest>
#include <filesystem>
using namespace kol;
namespace {
void writeFile(QString path, QByteArray bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}
} // namespace
class ImportTest final : public QObject {
    Q_OBJECT
  private slots:
    void preferences() {
        QTemporaryDir source, destination;
        const auto path = source.filePath("settings.json");
        const QJsonObject options{
            {"folder", source.path()}, {"words", true}, {"settings", true}, {"shortcuts", true}};
        writeFile(path, R"({"stt_provider":"groq","stt_model":"whisper-large-v3","stt_language":"he",
            "stt_use_managed_inference":false,"groq_api_key":"never-transfer","session":"private",
            "startAtLogin":true,"hotkey_shortcuts":[{"type":"show_window","hotkey":{"key":"F3","modifiers":["shift","alt"]}},
                {"type":"toggle","hotkey":{"key":"F4","modifiers":[]}},{"type":"stop_and_send","hotkey":{"key":"F3","modifiers":[]}}],
            "stt_vocabulary":{"entries":[{"term":"Kol"},{"term":"Kol"},{"term":"שלום","model":"groq::whisper-large-v3"},
                {"term":"bad","model":"other::unsupported"}]}})");
        const auto report = importKolboo(destination.path(), defaults(), options);
        QVERIFY2(report.error.isEmpty(), qPrintable(report.error));
        QCOMPARE(report.summary["words"], 2);
        QCOMPARE(report.patch["toggle"], "F4");
        QCOMPARE(report.patch["send"], "F3");
        QVERIFY(report.patch["open"].toString().endsWith("+F3"));
        QCOMPARE(report.patch["provider"], "groq");
        QVERIFY(!report.patch.contains("startAtLogin"));
        QVERIFY(!QJsonDocument(report.patch).toJson().contains("never-transfer"));
        QVERIFY(!QJsonDocument(report.summary).toJson().contains("Kol"));
        QVERIFY(!QFileInfo::exists(destination.filePath("settings.json")));
        Settings settings(destination.path());
        QVERIFY(settings.update(report.patch).isEmpty());
        QCOMPARE(spellingHint(settings.values()), "Kol, שלום");
        auto changed = settings.values();
        changed["model"] = "whisper-large-v3-turbo";
        QCOMPARE(spellingHint(changed), "Kol");
        writeFile(
            path,
            R"({"model_selection_transcription":{"source":"managed","provider_id":"groq","model_id":"whisper-large-v3"},"stt_language":"bad-code"})");
        const auto stale = importKolboo(destination.path(), defaults(), options, true,
                                        report.summary["token"].toString());
        QVERIFY(stale.error.contains("changed"));
        const auto clean = importKolboo(destination.path(), defaults(), options);
        QVERIFY(clean.patch.isEmpty());
        QCOMPARE(clean.summary["unsupported"], 2);
    }
    void sharedShortcutActions() {
        QTemporaryDir from, to;
        writeFile(from.filePath("settings.json"), R"({"hotkey_shortcuts":[
         {"type":"toggle","hotkey":{"key":"F5"}},
         {"type":"toggle","hotkey":{"key":"F6"}},
         {"type":"stop_and_send","hotkey":{"key":"F5"}},
         {"type":"paste_last","hotkey":{"key":"KeyG","modifiers":["control","alt"]}},
         {"type":"show_window","hotkey":{"key":"KeyK","modifiers":["meta"]}},
         {"type":"show_window","hotkey":{"key":"ArrowRight","modifiers":["alt"]}},
         {"type":"hold","hotkey":{"key":"Enter","modifiers":["shift"]}},
         {"type":"quick_ask_toggle","hotkey":null},
         {"type":"quick_ask_hold","hotkey":{"key":"F7"}},
         {"type":"hold","hotkey":{"key":"A"}}]})");
        const auto result =
            importKolboo(to.path(), defaults(), {{"folder", from.path()}, {"shortcuts", true}});
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
#ifdef Q_OS_WIN
        const int unsupported = 1; // Windows supports standalone letter keys.
#else
        const int unsupported = 2;
#endif
        QCOMPARE(result.summary["unsupported"], unsupported);
        QCOMPARE(result.summary["reasons"].toArray().size(), unsupported);
        const auto actions = shortcutActions(result.patch);
        QCOMPARE(actions["start"].toArray(), (QJsonArray{"F5", "F6"}));
        QCOMPARE(actions["send"].toArray(), QJsonArray{"F5"});
        QCOMPARE(actions["stop"].toArray(), QJsonArray{"F6"});
#ifdef Q_OS_WIN
        QCOMPARE(actions["hold"].toArray(), (QJsonArray{"Shift+Return", "A"}));
#else
        QCOMPARE(actions["hold"].toArray(), QJsonArray{"Shift+Return"});
#endif
        const auto open = actions["open"].toArray();
        QCOMPARE(open.size(), 2);
        QCOMPARE(open[1].toString(), "Alt+Right");
        const auto paste = QKeySequence::fromString(actions["pasteLast"].toArray().first().toString(),
                                                    QKeySequence::PortableText);
#ifdef Q_OS_MACOS
        QCOMPARE(open[0].toString(), "Ctrl+K");
        QCOMPARE(paste[0], QKeyCombination(Qt::MetaModifier | Qt::AltModifier, Qt::Key_G));
#else
        QCOMPARE(open[0].toString(), "Meta+K");
        QCOMPARE(paste[0], QKeyCombination(Qt::ControlModifier | Qt::AltModifier, Qt::Key_G));
#endif
        QVERIFY(validateShortcuts(result.patch).isEmpty());
    }
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    void unsupportedShortcutPreservesOtherChoices() {
        QTemporaryDir from, to;
        writeFile(from.filePath("settings.json"), R"({"theme":"light","hotkey_shortcuts":[
          {"type":"show_window","hotkey":{"key":"F25"}},
          {"type":"toggle","hotkey":{"key":"F9"}}]})");
        const QJsonObject options{{"folder", from.path()}, {"shortcuts", true}, {"settings", true}};
        const auto result = importKolboo(to.path(), defaults(), options);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.summary["unsupported"], 1);
        QCOMPARE(result.patch["theme"], "light");
        QCOMPARE(result.patch["toggle"], "F9");
        QVERIFY(!result.patch.contains("open"));
    }
#endif
    void selectProviders() {
        QTemporaryDir from, to;
        const QString base = "https://example.org/v1";
        const auto id = customId(base);
        const QByteArray fixture = R"({
            "custom_providers":[
              {"id":"custom_test","name":"Tests","base_url":"https:\/\/example.org/v1/",
               "stt_models":["audio-1","audio-2"], "stt_model_names":{"audio-1":"First"},
               "llm_models":["writer","writer-fast"], "llm_model_names":{"writer-fast":"Fast edit"}},
              {"id":"custom_bad","name":"Broken","base_url":"https:\/\/example.com?key=never-copy","stt_models":["abc"]}],
            "model_selection_transcription":{"provider_id":"custom_test","model_id":"audio-2","source":"byok"},
            "model_selection_rewrite":{"provider_id":"custom_test","model_id":"writer-fast","source":"byok"},
            "custom_test_api_key":"never-copy","session":"never-copy"})";
        writeFile(from.filePath("settings.json"), fixture);
        const auto discovery = inspectKolboo(from.path(), defaults());
        QVERIFY(!discovery["local"].toBool());
        QVERIFY(!QJsonDocument(discovery).toJson().contains("never-copy"));
        const auto choices = discovery["providers"].toArray();
        auto custom = choices.at(choices.size() - 2).toObject();
        QCOMPARE(custom["speech"], 2);
        QCOMPARE(custom["text"], 2);
        QCOMPARE(custom["name"], "Tests");
        QVERIFY(choices.last().toObject().contains("issue"));
        QJsonObject option{{"folder", from.path()}, {"settings", true}, {"providers", QJsonObject{}}};
        QVERIFY(importKolboo(to.path(), defaults(), option).patch.isEmpty());
        const auto select = [&](QString key) {
            option["providers"] = QJsonObject{{"custom_test", QJsonObject{{"id", id}, {"key", key}}}};
        };
        select("missing");
        QVERIFY(!importKolboo(to.path(), defaults(), option).error.isEmpty());
        select("new");
        auto preview = importKolboo(to.path(), defaults(), option);
        QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
        QVERIFY(!QJsonDocument(preview.patch).toJson().contains("never-copy"));
        QCOMPARE(preview.summary["addedProviders"], 1);
        QVERIFY(preview.transfers.isEmpty());
        const auto token = preview.summary["token"].toString();
        select("keep");
        QVERIFY(!importKolboo(to.path(), defaults(), option, true, token).error.isEmpty());
        select("new");
        const auto result = importKolboo(to.path(), defaults(), option, true, token);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.patch["provider"], id);
        QCOMPARE(result.patch["model"], "audio-2");
        QCOMPARE(result.patch["cleanupProvider"], id);
        QCOMPARE(result.patch["cleanupModel"], "writer-fast");
        const auto config = result.patch["customProviders"].toArray().first().toObject();
        QCOMPARE(config["textModels"].toArray().last().toObject()["label"], "Fast edit");
        QCOMPARE(config["speechModels"].toArray().first().toObject()["label"], "First");
        Settings prefs(to.path());
        QVERIFY(prefs.update(result.patch).isEmpty());
        QVERIFY(prefs.load().isEmpty());
        auto job = sampleSubmission(prefs.values(), id, "audio-2");
        QCOMPARE(job.request[id + "Base"], base);
        QVERIFY(job.validate().isEmpty());
        auto again = importKolboo(to.path(), prefs.values(), option);
        QVERIFY2(again.error.isEmpty(), qPrintable(again.error));
        QVERIFY(again.patch.isEmpty());
        auto values = prefs.values();
        values["model"] = "missing";
        QVERIFY(!validate(values).isEmpty());
        // Approval creates only opaque pairings. The test never accesses a wallet.
        const auto old = QJsonDocument::fromJson(fixture).object();
        const KolbooProviders metadata(old, defaults());
        QList<ProviderTransfer> actions;
        QJsonObject summary;
        auto next = defaults();
        select("missing");
        QVERIFY(metadata.apply(option, true, next, summary, actions).isEmpty());
        QCOMPARE(actions.size(), 1);
        QCOMPARE(actions.first().id, id);
        QVERIFY(!actions.first().replace);
        option["providers"] =
            QJsonObject{{"custom_test", QJsonObject{{"id", "openai"}, {"key", "replace"}}}};
        QVERIFY(!metadata.apply(option, true, next, summary, actions).isEmpty());
    }
    void legacyOrigin() {
        QTemporaryDir src, dest;
        QVERIFY(QDir(src.path()).mkdir("recordings"));
        const auto original = src.filePath("recordings/clip.wav");
        writeFile(original, waveHeader(4) + "abcd");
        writeFile(
            src.filePath("history.json"),
            R"({"entries":[{"id":"old","timestamp":"2024-01-01T11:00:00Z","text":"original","recording_request_id":"clip"}]})");

        // A 3.x copy has a deterministic ID and independent audio, but no import marker.
        const auto id = QString::fromLatin1(
            QCryptographicHash::hash("kolboo:old", QCryptographicHash::Sha256).toHex().left(32));
        History h(dest.path());
        QVERIFY(h.open());
        QVERIFY(h.start(id, requestSnapshot(defaults()), 1));
        writeFile(h.audioPath(id), waveHeader(4) + "wxyz");
        QVERIFY(h.transition(id, "transcribing", 4));
        QVERIFY(h.setRaw(id, "original"));
        QVERIFY(h.finish(id, {}));
        QVERIFY(h.edit(id, "corrected locally"));
        QJsonObject options{
            {"folder", src.path()}, {"history", true}, {"audio", true}, {"transfer", "move"}};
        const auto preview = importKolboo(dest.path(), defaults(), options);
        QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
        QCOMPARE(preview.summary["identified"], 1);
        QCOMPARE(preview.summary["originals"], 0);
        QVERIFY(!h.get(id).contains("importedMode"));
        const auto result =
            importKolboo(dest.path(), defaults(), options, true, preview.summary["token"].toString());
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.summary["moved"], 0);
        QCOMPARE(h.get(id)["importedMode"], "dictation");
        QCOMPARE(h.get(id)["text"], "corrected locally");
        QVERIFY(QFileInfo::exists(original));
        QFile copy(h.audioPath(id));
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), waveHeader(4) + "wxyz");
        QCOMPARE(importKolboo(dest.path(), defaults(), options).summary["entries"], 0);
    }
    void incrementalMove() {
        QTemporaryDir source, dest;
        QVERIFY(QDir(source.path()).mkdir("recordings"));
        const auto original = source.filePath("recordings/sample.wav");
        auto high = waveHeader(48000 * 4);
        qToLittleEndian<quint16>(2, high.data() + 22);
        qToLittleEndian<quint32>(48000, high.data() + 24);
        qToLittleEndian<quint32>(48000 * 4, high.data() + 28);
        qToLittleEndian<quint16>(4, high.data() + 32);
        high += QByteArray(48000 * 4, 'x');
        writeFile(original, high);
        const QByteArray index = R"({"entries":[
            {"id":"one","timestamp":"2025-02-01T10:01:00Z","text":"transcript","recording_request_id":"sample"},
            {"id":"two","timestamp":"2025-02-01T10:00:00Z","text":"retry","recording_request_id":"sample"},
            {"id":"three","timestamp":"2025-02-01T09:00:00Z","text":"skip","recording_mode":"meeting"},
            {"id":"four","timestamp":"2025-02-01T08:00:00Z","text":"older","recording_request_id":"expired"},
            {"id":"five","timestamp":"2025-02-01T07:00:00Z","text":"malformed","recording_request_id":"bad"}]})";
        writeFile(source.filePath("history.json"), index);
        writeFile(source.filePath("recordings/bad.wav"), "broken");
        QJsonObject options{{"folder", source.path()}, {"mode", "dictation"}, {"history", true}};
        const auto text = importKolboo(dest.path(), defaults(), options, true);
        QVERIFY2(text.error.isEmpty(), qPrintable(text.error));
        QCOMPARE(text.summary["entries"], 4);
        QCOMPARE(text.summary["filtered"], 1);
        History h(dest.path());
        QVERIFY(h.open());
        const auto id = h.page().first().toObject()["id"].toString();
        const auto retry = h.page().at(1).toObject()["id"].toString();
        QVERIFY(h.edit(id, "local edits"));
        options["audio"] = true;
        options["transfer"] = "move";
        auto preview = importKolboo(dest.path(), defaults(), options);
        QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
        QCOMPARE(preview.summary["entries"], 2);
        QCOMPARE(preview.summary["backfills"], 2);
        QCOMPARE(preview.summary["converted"], 2);
        QCOMPARE(preview.summary["originals"], 1);
        QCOMPARE(preview.summary["missingAudio"], 1);
        QCOMPARE(preview.summary["unsupportedAudio"], 1);
        QVERIFY(!importKolboo(dest.path(), defaults(), options, true).error.isEmpty());
        QVERIFY(!importKolboo(dest.path(), defaults(), options, true, "wrong").error.isEmpty());
        QVERIFY(QFileInfo::exists(original));
        const auto result =
            importKolboo(dest.path(), defaults(), options, true, preview.summary["token"].toString());
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.summary["moved"], 1);
        QCOMPARE(h.get(id)["text"], "local edits");
        QVERIFY(h.get(id)["moved"].toBool());
        QCOMPARE(h.get(id)["bytes"].toInteger(), BytesPerSecond);
        QVERIFY(h.get(retry)["hasAudio"].toBool());
        QVERIFY(!QFileInfo::exists(original));
        QCOMPARE(importKolboo(dest.path(), defaults(), options).summary["entries"], 0);
        KolbooStore store(h);
        QCOMPARE(store.moved()["files"], 1);
        QVERIFY(h.erase(retry));
        QCOMPARE(store.moved()["files"], 1);
        QJsonObject report;
        writeFile(original, "changed");
        QVERIFY(store.restore(report, {}).isEmpty());
        QCOMPARE(report["blocked"], 1);
        QCOMPARE(store.moved()["files"], 1);
        QVERIFY(h.get(id)["hasAudio"].toBool());
        QVERIFY(QFile::remove(original));
        QVERIFY(store.restore(report, {}).isEmpty());
        QCOMPARE(report["restored"], 1);
        QCOMPARE(store.moved()["files"], 0);
        QVERIFY(!h.get(id)["hasAudio"].toBool());
        QVERIFY(!h.get(id)["moved"].toBool());
        QCOMPARE(h.get(id)["text"], "local edits");
        QFile restored(original);
        QVERIFY(restored.open(QIODevice::ReadOnly));
        QCOMPARE(restored.readAll(), high);
        QFile history(source.filePath("history.json"));
        QVERIFY(history.open(QIODevice::ReadOnly));
        QCOMPARE(history.readAll(), index);
    }
    void moveDetachesSharedSource() {
        QTemporaryDir src, dest;
        QVERIFY(QDir(src.path()).mkdir("recordings"));
        const auto input = src.filePath("recordings/clip.wav");
        const auto alias = src.filePath("alias.wav");
        const auto bytes = waveHeader(4) + "abcd";
        writeFile(input, bytes);
        std::error_code ec;
        std::filesystem::create_hard_link(QFileInfo(input).filesystemFilePath(),
                                          QFileInfo(alias).filesystemFilePath(), ec);
        if (ec)
            QSKIP("Test volume does not support hard links");
        writeFile(
            src.filePath("history.json"),
            R"({"entries":[{"id":"a","timestamp":"2024-01-01T11:00:00Z","text":"clip","recording_request_id":"clip"}]})");
        QJsonObject options{
            {"folder", src.path()}, {"history", true}, {"audio", true}, {"transfer", "move"}};
        const auto preview = importKolboo(dest.path(), defaults(), options);
        const auto result =
            importKolboo(dest.path(), defaults(), options, true, preview.summary["token"].toString());
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.summary["moved"], 1);
        QVERIFY(!QFileInfo::exists(input));
        writeFile(alias, waveHeader(4) + "0000");
        History h(dest.path());
        QVERIFY(h.open());
        const auto id = h.page().first().toObject()["id"].toString();
        QFile playback(h.audioPath(id));
        QVERIFY(playback.open(QIODevice::ReadOnly));
        QCOMPARE(playback.readAll(), bytes);
        playback.close();
        QJsonObject report;
        QVERIFY(KolbooStore(h).restore(report, {}).isEmpty());
        QCOMPARE(report["restored"], 1);
        QFile returned(input);
        QVERIFY(returned.open(QIODevice::ReadOnly));
        QCOMPARE(returned.readAll(), bytes);
    }
    void returningASharedRecordingKeepsIndependentCopies() {
        QTemporaryDir src, dest;
        QVERIFY(QDir(src.path()).mkdir("recordings"));
        const auto path = src.filePath("recordings/clip.wav");
        writeFile(path, waveHeader(4) + "abcd");
        QJsonArray rows;
        QJsonObject options{{"folder", src.path()}, {"history", true}, {"audio", true}};
        History h(dest.path());
        QVERIFY(h.open());
        for (int i = 1; i <= 3; ++i) {
            rows.append(QJsonObject{{"id", QString::number(i)},
                                    {"timestamp", "2024-01-01T10:00:00Z"},
                                    {"text", "retry"},
                                    {"recording_request_id", "clip"}});
            writeFile(src.filePath("history.json"),
                      QJsonDocument(QJsonObject{{"entries", rows}}).toJson());
            if (i > 1) {
                options["transfer"] = "move";
                const auto preview = importKolboo(dest.path(), defaults(), options);
                const auto result = importKolboo(dest.path(), defaults(), options, true,
                                                 preview.summary["token"].toString());
                QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
                QCOMPARE(result.summary["moved"], 1);
                QJsonObject report;
                QVERIFY(KolbooStore(h).restore(report, {}).isEmpty());
                QCOMPARE(report["restored"], 1);
                QVERIFY(QFileInfo::exists(path));
                int playable = 0;
                for (const auto& entry : h.page())
                    playable += h.get(entry.toObject()["id"].toString())["hasAudio"].toBool();
                QCOMPARE(playable, i - 1);
            }
            options["transfer"] = "copy";
            const auto copy = importKolboo(dest.path(), defaults(), options, true);
            QVERIFY2(copy.error.isEmpty(), qPrintable(copy.error));
            QCOMPARE(copy.summary["entries"], 1);
        }
    }
    void incrementalCopyAndRecovery() {
        QTemporaryDir src, dest;
        QVERIFY(QDir(src.path()).mkdir("recordings"));
        const auto recording = src.filePath("recordings/clip.wav");
        const auto bytes = waveHeader(4) + "abcd";
        writeFile(recording, bytes);
        writeFile(
            src.filePath("history.json"),
            R"({"entries":[{"id":"a","timestamp":"2024-01-01T11:00:00Z","text":"backfill","recording_request_id":"clip"}]})");
        QJsonObject options{{"folder", src.path()}, {"audio", true}};
        auto result = importKolboo(dest.path(), defaults(), options, true);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(QFileInfo::exists(recording));
        History h(dest.path());
        QVERIFY(h.open());
        auto id = h.page().first().toObject()["id"].toString();
        QVERIFY(!h.get(id)["keepText"].toInt());
        options["history"] = true;
        result = importKolboo(dest.path(), defaults(), options, true);
        QCOMPARE(result.summary["backfills"], 1);
        QCOMPARE(h.get(id)["text"], "backfill");
        QCOMPARE(h.page().size(), 1);
        QVERIFY(h.get(id)["hasAudio"].toBool());
        QVERIFY(h.erase(id));
        options["transfer"] = "move";
        const auto preview = importKolboo(dest.path(), defaults(), options);
        result =
            importKolboo(dest.path(), defaults(), options, true, preview.summary["token"].toString());
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(!QFileInfo::exists(recording));
        QCOMPARE(KolbooStore(h).moved()["files"], 1);
        QVERIFY(h.erase(id));
        QCOMPARE(KolbooStore(h).moved()["files"], 0);
        QVERIFY(QDir(dest.filePath("kolboo-originals")).entryList(QDir::Files).isEmpty());
    }
    void cancelAndResume() {
        QTemporaryDir src, dest;
        QJsonArray rows;
        for (int i = 0; i < 420; ++i)
            rows.append(QJsonObject{
                {"id", QString::number(i)}, {"timestamp", "2024-01-02T10:00:00Z"}, {"text", "example"}});
        writeFile(src.filePath("history.json"), QJsonDocument(QJsonObject{{"entries", rows}}).toJson());
        QJsonObject options{{"folder", src.path()}, {"history", true}};
        bool stop = false;
        ImportTask task{[&] { return stop; },
                        [&](int n, int, QString stage) { stop = stage == "Importing" && n > 260; }};
        const auto part = importKolboo(dest.path(), defaults(), options, true, {}, task);
        QVERIFY2(part.error.isEmpty(), qPrintable(part.error));
        QCOMPARE(part.summary["cancelled"], true);
        QCOMPARE(part.summary["entries"], 256);
        auto rest = importKolboo(dest.path(), defaults(), options, true);
        QCOMPARE(rest.summary["duplicates"], 256);
        QCOMPARE(rest.summary["entries"], 164);
        QCOMPARE(importKolboo(dest.path(), defaults(), options).summary["duplicates"], 420);
    }
    void history() {
        QTemporaryDir source, dest;
        QVERIFY(QDir(source.path()).mkdir("recordings"));
        QVERIFY(QDir(source.path()).mkdir("history-edits"));
        auto path = source.filePath("history.json");
        const auto audio = source.filePath("recordings/clip.wav");
        const auto bytes = waveHeader(4) + "abcd";
        writeFile(audio, bytes);
        const QJsonObject options{{"folder", source.path()}, {"audio", true}, {"history", true}};
        const QByteArray original = R"({"edit_revision_floor":5,"entries":[
           {"id":"good","timestamp":"2025-01-01T10:00:00.100Z","status":"success",
             "text":"rewritten","original_stt_text":"raw","stt_model":"gpt-transcribe","stt_provider":"openai",
             "recording_request_id":"clip"},
           {"id":"good","timestamp":"2025-01-01T10:00:00.100Z","text":"duplicate"},
           {"id":"other","timestamp":"2025-01-01T09:00:00Z","text":"clean","recording_request_id":"../../../p"},
           {"id":"cleared","timestamp":"2025-01-01T08:00:00Z","text":"","recording_request_id":"clip"},
           {"id":"failed","timestamp":"2025-01-01T07:00:00Z","status":"error","text":"provider body"}]})";
        writeFile(path, original);
        for (const QByteArray key : {"good", "other", "cleared"}) {
            const auto hash = QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex();
            writeFile(source.filePath("history-edits/" + hash + ".json"),
                      key == "good" ? R"({"revision":6,"text":"correction"})"
                                    : R"({"revision":4,"text":"revoked"})");
        }
        const auto preview = importKolboo(dest.path(), defaults(), options);
        QVERIFY2(preview.error.isEmpty(), qPrintable(preview.error));
        QVERIFY(!QFileInfo::exists(dest.filePath("dictations.sqlite3")));
        QCOMPARE(preview.summary["edits"], 1);
        QCOMPARE(preview.summary["entries"], 3);
        QCOMPARE(preview.summary["duplicates"], 1);
        QCOMPARE(preview.summary["missingAudio"], 1);
        QCOMPARE(preview.summary["audioFiles"], 2);
        QCOMPARE(preview.summary["skipped"], 1);
        QVERIFY(!QJsonDocument(preview.summary).toJson().contains("rewritten"));
        auto prefs = defaults();
        prefs["keepText"] = false;
        QVERIFY(!importKolboo(dest.path(), prefs, options, true).error.isEmpty());
        const auto token = preview.summary["token"].toString();
        // A missing primary edit can be recovered from the backup. A
        // newly written primary supersedes it and invalidates the preview.
        const auto edit = source.filePath(
            "history-edits/" + QCryptographicHash::hash("good", QCryptographicHash::Sha256).toHex() +
            ".json");
        QVERIFY(QFile::rename(edit, edit + ".bak"));
        QCOMPARE(importKolboo(dest.path(), defaults(), options).summary["token"].toString(), token);
        writeFile(edit, R"({"revision":7,"text":"newer"})");
        QVERIFY(!importKolboo(dest.path(), defaults(), options, true, token).error.isEmpty());
        QVERIFY(!QFileInfo::exists(dest.filePath("dictations.sqlite3")));
        QVERIFY(QFile::remove(edit));
        auto result = importKolboo(dest.path(), defaults(), options, true, token);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        auto repeated = importKolboo(dest.path(), defaults(), options, true);
        QVERIFY2(repeated.error.isEmpty(), qPrintable(repeated.error));
        QCOMPARE(repeated.summary["entries"], 0);
        History history(dest.path());
        QVERIFY(history.open());
        QCOMPARE(history.page().size(), 3);
        auto id = history.page()[0].toObject()["id"].toString();
        auto item = history.get(id);
        QCOMPARE(item["raw"], "raw");
        QCOMPARE(item["cleaned"], "rewritten");
        QCOMPARE(item["text"], "correction");
        QVERIFY(item["hasAudio"].toBool());
        QVERIFY(history.page("revoked").isEmpty());
        QVERIFY(history.page("provider body").isEmpty());
        QVERIFY(history.erase(id));
        QFile src(audio), index(path);
        QVERIFY(src.open(QIODevice::ReadOnly));
        QCOMPARE(src.readAll(), bytes);
        QVERIFY(index.open(QIODevice::ReadOnly));
        QCOMPARE(index.readAll(), original);
    }
};
QTEST_GUILESS_MAIN(ImportTest)
#include "import_test.moc"
