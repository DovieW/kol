#include "core/history.h"
#include "core/profiles.h"
#include "core/settings.h"
#include "core/setup.h"
#include "providers/network_proxy.h"
#include <QNetworkProxyFactory>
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
    "output_mode":"clipboard","output_hit_enter":true,"output_smart_paste_protection":true,
    "widget_position":"top-right","overlay_show_detailed_loading":true,
    "sound_enabled":true,"rewrite_llm_enabled":true,
    "custom_providers":[{"id":"custom_old","name":"Old","base_url":"https://old.example/v1","stt_models":["model-A"]}],
    "model_selection_transcription":{"provider_id":"custom_old","model_id":"model-A","source":"byok"},
    "model_selection_rewrite":{"provider_id":"openai","model_id":"gpt-6-luna","source":"byok"},
    "openai_api_key":"never-transfer","custom_old_api_key":"never-transfer",
    "hotkey_shortcuts":[{"type":"toggle","hotkey":{"key":"F7","modifiers":[]}}]})";
const QByteArray manualProxy = "{\"proxy_settings\":{\"mode\":\"manual\",\"manual\":{\"proxy_url\":"
                               "\"http://proxy.example:8443\",\"no_proxy\":\".inside.example,*.lab.test "
                               "10.0.0.0/"
                               "8,192.168.3.9,::1\"},\"trusted_ca_certificates\":[{\"data_base64\":"
                               "\"private-data\"}],\"danger_accept_invalid_certs\":true}}";
const QString gateway = "https://gateway.example/v1";
const QStringList team{"--gateway",  gateway + "/",    "--speech", "team-voice",    "--text",
                       "team-clean", "--organization", "staff",    "--customer-id", "person-1"};
} // namespace
class SetupTest final : public QObject {
    Q_OBJECT
  private slots:
    void deferredWork() {
        QTemporaryDir dir, dest;
        save(dir.filePath("settings.json"), oldSettings);
        SetupOptions o;
        QVERIFY(parseSetup({"--apply","--optional-config","--config-url","https://config.example",
                            "--from",dir.path(),"--organization","staff","--cleanup","on"},o).isEmpty());
        o.pending=true;
        SetupPlan waiting;
        QCOMPARE(planSetup(dest.path(),defaults(),o,waiting), QString{});
        QVERIFY(waiting.settings["customProviders"].toArray().isEmpty());
        QVERIFY(!waiting.settings["onboarded"].toBool());
        auto retry=resumeEnrollment(waiting.settings["pendingEnrollment"].toObject());
        retry.organizationConfig={{"version",1},{"name","Work"},{"gateway",gateway},
                                  {"speech",QJsonArray{"voice"}},{"cleanup",QJsonArray{"text"}}};
        SetupPlan done;
        QCOMPARE(planSetup(dest.path(),waiting.settings,retry,done),QString{});
        QVERIFY(done.settings["onboarded"].toBool());
        QVERIFY(done.settings["cleanup"].toBool());
        QCOMPARE(done.settings["model"].toString(),QString("voice"));
        QVERIFY(done.settings["pendingEnrollment"].toObject().isEmpty());
        QCOMPARE(done.settings["customProviders"].toArray().first().toObject()["litellm"].toObject()["organization"].toString(),QString("staff"));
    }
    void startupMethod() {
        QTemporaryDir to;
        SetupOptions o;
        SetupPlan plan;
        QVERIFY(parseSetup({"--startup-method", "gitbash", "--start-at-login", "on",
                            "--import", "none"}, o).isEmpty());
        QVERIFY(planSetup(to.path(), defaults(), o, plan).isEmpty());
        const auto first = plan.settings;
        QCOMPARE(first["startupMethod"].toString(), QString("gitbash"));
        QVERIFY(first["startAtLogin"].toBool());
        QVERIFY(first["showAtLogin"].toBool());
        QVERIFY(first["closeToTray"].toBool());
        QVERIFY(first["updateOnStartup"].toBool());
        SetupOptions tray;
        QVERIFY(parseSetup({"--show-at-login", "off", "--close-to-tray", "off",
                            "--update-on-startup", "off", "--import", "none"}, tray).isEmpty());
        QVERIFY(planSetup(to.path(), first, tray, plan).isEmpty());
        const auto hidden = plan.settings;
        QVERIFY(hidden["startAtLogin"].toBool());
        QVERIFY(!hidden["showAtLogin"].toBool());
        QVERIFY(!hidden["closeToTray"].toBool());
        QVERIFY(!hidden["updateOnStartup"].toBool());
        SetupOptions off;
        QVERIFY(parseSetup({"--start-at-login","off","--import","none"},off).isEmpty());
        QVERIFY(planSetup(to.path(),hidden,off,plan).isEmpty());
        QVERIFY(!plan.settings["startAtLogin"].toBool());
        QVERIFY(!plan.settings["showAtLogin"].toBool());
        QVERIFY(!plan.settings["closeToTray"].toBool());
        QVERIFY(!parseSetup({"--show-at-login","sometimes"},o).isEmpty());
        QVERIFY(!parseSetup({"--close-to-tray","sometimes"},o).isEmpty());
        QCOMPARE(plan.settings["startupMethod"].toString(), QString("gitbash"));
        QVERIFY(!parseSetup({"--startup-method","unknown"},o).isEmpty());
    }
    void flags() {
        for (const QStringList& args : QList<QStringList>{
                 {"--unknown"},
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
                 {"--network-proxy", "https://proxy.invalid:443"},
                 {"--network-proxy", "http://user:password@proxy.invalid:8080"},
                 {"--network-proxy", "http://proxy.invalid/path"},
                 {"--network-proxy", "http://proxy.invalid", "--proxy-bypass", "1.2.3.4/49"},
                 {"--network-proxy", "system", "--proxy-bypass", "localhost"},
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
        QCOMPARE(p.settings["plasmaPaste"], "copy");
        QCOMPARE(p.settings["protectPasteFocus"], true);
        QCOMPARE(p.settings["overlay"], "topRight");
        QCOMPARE(p.settings["statusWords"], true);
        QCOMPARE(p.settings["readySound"], true);
        QVERIFY(!p.settings.contains("output_hit_enter"));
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
        QCOMPARE(p.settings["cleanup"], true);
        QCOMPARE(p.settings["onboarded"], false);
        QVERIFY(!QJsonDocument(p.settings).toJson().contains("never-transfer"));
        QVERIFY(copySetupHistory(to.path(), defaults(), p).isEmpty());
        o.providers = "keep";
        QVERIFY(planSetup(to.path(), defaults(), o, p).isEmpty());
        QCOMPARE(p.settings["provider"], defaults()["provider"]);
        QCOMPARE(p.settings["cleanup"], defaults()["cleanup"]);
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
    void networkProxy() {
        QTemporaryDir from, to;
        save(from.filePath("settings.json"), manualProxy);
        SetupPlan p;
        SetupOptions o;
        QVERIFY(parseSetup(team + QStringList{"--from", from.path()}, o).isEmpty());
        auto issue = planSetup(to.path(), defaults(), o, p);
        QVERIFY2(issue.isEmpty(), qPrintable(issue));
        QCOMPARE(p.summary["networkProxy"], "manual");
        QCOMPARE(p.summary["skippedTrust"], true);
        QVERIFY(!QJsonDocument(p.settings).toJson().contains("private-data"));
        QVERIFY(!QJsonDocument(p.summary).toJson().contains("proxy.example"));
        configureNetworkProxy(p.settings["networkProxy"].toObject());
        const auto lookup = [](const QString& url) {
            return QNetworkProxyFactory::proxyForQuery(QNetworkProxyQuery(QUrl(url))).first();
        };
        for (const auto url :
             {"https://inside.example", "https://sub.inside.example", "https://a.lab.test",
              "https://10.2.3.4", "https://192.168.3.9", "https://[::1]"})
            QCOMPARE(lookup(url).type(), QNetworkProxy::NoProxy);
        const auto proxy = lookup("https://outsideinside.example/test");
        QCOMPARE(proxy.type(), QNetworkProxy::HttpProxy);
        QCOMPARE(proxy.hostName(), "proxy.example");
        QCOMPARE(proxy.port(), 8443);
        QCOMPARE(lookup("https://192.168.3.10").type(), QNetworkProxy::HttpProxy);
        save(from.filePath("settings.json"),
             "{\"proxy_settings\":{\"mode\":\"manual\",\"manual\":{\"proxy_url\":\"http://"
             "example.test\",\"password\":\"private-password\"}}}");
        const auto previous = p.settings;
        QVERIFY(planSetup(to.path(), previous, o, p).isEmpty());
        QCOMPARE(p.settings, previous);
        QVERIFY(planSetup(to.path(), defaults(), o, p).contains("credentials"));
        o.proxy = "socks5://proxy.example:1081";
        QVERIFY(planSetup(to.path(), defaults(), o, p).isEmpty());
        configureNetworkProxy(p.settings["networkProxy"].toObject());
        QCOMPARE(lookup("https://elsewhere.test").type(), QNetworkProxy::Socks5Proxy);
        o.proxy = "direct";
        QVERIFY(planSetup(to.path(), defaults(), o, p).isEmpty());
        configureNetworkProxy(p.settings["networkProxy"].toObject());
        QCOMPARE(lookup("https://elsewhere.test").type(), QNetworkProxy::NoProxy);
        QVERIFY(!QJsonDocument(p.settings).toJson().contains("private-password"));
        o.proxy = "keep";
        QVERIFY(planSetup(to.path(), defaults(), o, p).isEmpty());
        QCOMPARE(p.settings["networkProxy"], QJsonObject{});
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
