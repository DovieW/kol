#include "core/history.h"
#include "core/profiles.h"
#include "core/settings.h"
#include "core/setup.h"
#include <QtTest>

using namespace kol;
namespace {
void save(QString path, QByteArray data) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), data.size());
}
const QByteArray oldSettings = R"({
    "stt_language":"he","theme":"dark","stt_vocabulary":{"entries":[{"term":"Aword"}]},
    "custom_providers":[{"id":"custom_old","name":"Old","base_url":"https://old.example/v1","stt_models":["model-A"]}],
    "model_selection_transcription":{"provider_id":"custom_old","model_id":"model-A","source":"byok"},
    "model_selection_rewrite":{"provider_id":"openai","model_id":"gpt-6-luna","source":"byok"},
    "openai_api_key":"never-transfer","custom_old_api_key":"never-transfer",
    "hotkey_shortcuts":[{"type":"toggle","hotkey":{"key":"F7","modifiers":[]}}]})";
const QString gateway = "https://gateway.example/v1";
const QStringList team{"--gateway",  gateway + "/",    "--speech", "team-voice",    "--text",
                       "team-clean", "--organization", "staff",    "--customer-id", "person-1"};
} // namespace
class SetupTest final : public QObject {
    Q_OBJECT
  private slots:
    void flags() {
        for (const QStringList& args :
             QList<QStringList>{{"--unknown"},
                                {"--key", "no-argv"},
                                {"--gateway", "https://user:password@example.test"},
                                {"--gateway", "http://private.example/v1"},
                                {"--key-stdin"},
                                {"--apply", "--key-stdin"},
                                {"--organization", "test"},
                                {"--from", "--apply"},
                                {"--providers", "gateway"},
                                {"--gateway", "/"},
                                {"--import", "ha"},
                                {"--import", "all", "--import", "history"},
                                {"--speech", "a"},
                                {"--gateway", gateway, "--cleanup", "on"},
                                team + QStringList{"--no-identity"},
                                team + QStringList{"--providers", "keep"},
                                team + QStringList{"--key-stdin"}}) {
            SetupOptions options;
            const auto error = parseSetup(args, options);
            QVERIFY2(!error.isEmpty(), qPrintable(args.join(" ")));
            QVERIFY(!error.contains("password") && !error.contains("no-argv"));
        }
    }
    void migration() {
        QTemporaryDir from, to;
        save(from.filePath("settings.json"), oldSettings);
        save(from.filePath("history.json"),
             R"({"entries":[{"id":"abc","text":"sensitive","timestamp":"2025-01-01T01:01:01.000Z"}]})");
        SetupOptions o;
        QVERIFY(
            parseSetup(
                team + QStringList{"--from", from.path(), "--cleanup", "on", "--apply", "--key-stdin"}, o)
                .isEmpty());
        SetupPlan p;
        const auto issue = planSetup(to.path(), defaults(), o, p);
        QVERIFY2(issue.isEmpty(), qPrintable(issue));
        QVERIFY(QDir(to.path()).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
        QCOMPARE(p.settings["language"], "he");
        QCOMPARE(p.settings["toggle"], "F7");
        QCOMPARE(p.settings["theme"], "dark");
        QCOMPARE(p.summary["words"], 1);
        QCOMPARE(p.summary["entries"], 1);
        QCOMPARE(p.settings["provider"], customId(gateway));
        QCOMPARE(p.settings["cleanupProvider"], customId(gateway));
        QCOMPARE(p.settings["model"], "team-voice");
        QCOMPARE(p.settings["cleanupModel"], "team-clean");
        QCOMPARE(p.settings["cleanup"], true);
        QCOMPARE(p.settings["onboarded"], true);
        QCOMPARE(p.settings["customProviders"].toArray().size(), 1);
        const auto entry = p.settings["customProviders"].toArray().first().toObject();
        QCOMPARE(entry["litellm"].toObject()["organization"], "staff");
        QCOMPARE(entry["litellm"].toObject()["id"], "person-1");
        QVERIFY(!QJsonDocument(p.settings).toJson().contains("never-transfer"));
        for (const auto* field : {"sensitive", "person-1", "Aword", "never-transfer", "old.example"})
            QVERIFY(!QJsonDocument(p.summary).toJson().contains(field));
        auto error = copySetupHistory(to.path(), defaults(), p);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        Settings settings(to.path());
        QVERIFY(settings.update(p.settings).isEmpty());
        QVERIFY(settings.update({{"theme", "light"}}).isEmpty());
        QVERIFY(settings.load().isEmpty());
        SetupPlan again;
        QVERIFY(planSetup(to.path(), settings.values(), o, again).isEmpty());
        QCOMPARE(again.settings, settings.values());
        QCOMPARE(again.summary["import"], false);
        QCOMPARE(again.summary["changed"], false);
        o.migration = "all";
        QVERIFY(planSetup(to.path(), settings.values(), o, again).isEmpty());
        QCOMPARE(again.summary["duplicates"], 1);
        QCOMPARE(again.settings["theme"], "dark");
        QCOMPARE(again.settings["vocabulary"].toArray().size(), 1);
        save(from.filePath("settings.json"), R"({"theme":"system"})");
        QVERIFY(copySetupHistory(to.path(), settings.values(), again).contains("changed"));
    }
    void importProviders() {
        QTemporaryDir from, to;
        save(from.filePath("settings.json"), oldSettings);
        SetupPlan p;
        SetupOptions o;
        o.folder = from.path();
        const auto error = planSetup(to.path(), defaults(), o, p);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(p.settings["provider"], customId("https://old.example/v1"));
        QCOMPARE(p.summary["addedProviders"], 1);
        QCOMPARE(p.settings["onboarded"], false);
        QVERIFY(!QJsonDocument(p.settings).toJson().contains("never-transfer"));
        QVERIFY(copySetupHistory(to.path(), defaults(), p).isEmpty());
        o.providers = "keep";
        QVERIFY(planSetup(to.path(), defaults(), o, p).isEmpty());
        QCOMPARE(p.settings["provider"], defaults()["provider"]);
        QCOMPARE(p.settings["customProviders"].toArray().size(), 0);
        QCOMPARE(p.settings["theme"], "dark");
        o.migration = "none";
        QVERIFY(planSetup(to.path(), defaults(), o, p).isEmpty());
        QCOMPARE(p.settings, defaults());
        o.providers = "import";
        QVERIFY(planSetup(to.path(), defaults(), o, p).isEmpty());
        QCOMPARE(p.summary["addedProviders"], 1);
        QCOMPARE(p.settings["theme"], defaults()["theme"]);
    }
    void profilesAndRules() {
        QTemporaryDir from, to;
        auto current = defaults();
        const auto profileId = newId(), cleanupId = newId();
        const QJsonObject previous{
            {"provider", "groq"}, {"model", "whisper-large-v3"}, {"language", "he"}};
        const QJsonObject cleanup{{"cleanupProvider", "openai"},
                                  {"cleanupModel", current["cleanupModel"]}};
        current["profiles"] =
            QJsonArray{QJsonObject{{"id", profileId}, {"name", "Work"}, {"values", previous}}};
        current["cleanupProfiles"] =
            QJsonArray{QJsonObject{{"id", cleanupId}, {"name", "Default"}, {"values", cleanup}}};
        current["activeProfile"] = profileId;
        current["cleanupProfile"] = cleanupId;
        current["cleanup"] = true;
        auto app = previous;
        app["app"] = "SomeApp";
        current["appRules"] = QJsonArray{app};
        auto site = cleanup;
        site["pattern"] = "https://site.example";
        site["cleanup"] = true;
        current["siteRules"] = QJsonArray{site};
        auto issue = validate(current);
        QVERIFY2(issue.isEmpty(), qPrintable(issue));
        SetupOptions o;
        SetupPlan p;
        QVERIFY(parseSetup(team + QStringList{"--from", from.path()}, o).isEmpty());
        save(from.filePath("settings.json"), oldSettings);
        issue = planSetup(to.path(), current, o, p);
        QVERIFY2(issue.isEmpty(), qPrintable(issue));
        QCOMPARE(p.summary["routesUpdated"], 4);
        const auto applied = resolveSettings(p.settings, {"SomeApp"}).values;
        QCOMPARE(applied["provider"], customId(gateway));
        QCOMPARE(applied["cleanupProvider"], customId(gateway));
        QCOMPARE(applied["language"], "he");
        QCOMPARE(applied["cleanup"], true);
        QCOMPARE(p.settings["siteRules"].toArray().first().toObject()["cleanupProvider"],
                 customId(gateway));
        o.noIdentity = true;
        o.text.clear();
        o.speech = "different alias";
        const auto prior = p.settings;
        QVERIFY(planSetup(to.path(), prior, o, p).isEmpty());
        QCOMPARE(p.settings["customProviders"].toArray().size(), 1);
        const auto row = p.settings["customProviders"].toArray().first().toObject();
        QVERIFY(customModelEnabled(row, "speech", "team-voice"));
        QVERIFY(customModelEnabled(row, "speech", "different alias"));
        QVERIFY(!row.contains("litellm"));
        QCOMPARE(p.settings["cleanup"], false);
        QCOMPARE(p.settings["siteRules"].toArray().first().toObject()["cleanup"], false);
    }
    void skipDisabledAndRejectBrokenSources() {
        QTemporaryDir from, to;
        SetupOptions o;
        o.folder = from.path();
        SetupPlan p;
        save(from.filePath("history.json"), "invalid");
        QVERIFY(!planSetup(to.path(), defaults(), o, p).isEmpty());
        auto prefs = defaults();
        prefs["keepText"] = false;
        prefs["keepAudio"] = false;
        QVERIFY(planSetup(to.path(), prefs, o, p).isEmpty());
        QVERIFY(p.selection.isEmpty());
        save(from.filePath("settings.json"), "invalid");
        QVERIFY(!planSetup(to.path(), prefs, o, p).isEmpty());
        o.migration = "none";
        QVERIFY(planSetup(to.path(), prefs, o, p).isEmpty());
    }
};
QTEST_GUILESS_MAIN(SetupTest)
#include "setup_test.moc"
