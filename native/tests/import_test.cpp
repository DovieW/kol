#include "audio/wave.h"
#include "core/history.h"
#include "core/import.h"
#include "core/settings.h"
#include <QtTest>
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
