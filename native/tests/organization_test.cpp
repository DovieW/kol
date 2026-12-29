#include "core/organization.h"
#include "core/deployment.h"
#include "core/management.h"
#include "providers/litellm.h"
#include "core/profiles.h"
#include "core/settings.h"
#include "core/setup.h"
#include "providers/provider.h"
#include "providers/wallet.h"
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QVersionNumber>
#include <QtTest>

using namespace kol;
namespace {
const QString url = "https://config.example/work/v1/config";
const QString gateway = "https://gateway.example/v1";
const QString id = workProviderId(url);
QJsonObject example() {
    return {{"version", 1},
            {"name", "Team"},
            {"gateway", gateway},
            {"speech", QJsonArray{"team-voice", "fast"}},
            {"cleanup", QJsonArray{"team-text", "brief"}}};
}
QJsonObject newer() {
    auto doc = example();
    doc["speech"] = QJsonArray{"voice-v2"};
    doc["cleanup"] = QJsonArray{"text-v2"};
    doc["gateway"] = "https://new.example/v1";
    return doc;
}
} // namespace

class OrganizationTest final : public QObject {
    Q_OBJECT
  private slots:
    void deviceEnrollment() {
        Deployment machine{url, true};
        auto prefs = defaults();
        prefs["featureCli"] = prefs["featureMeetings"] = true;
        QVERIFY(machine.apply(prefs, false).size());
        QVERIFY(machine.apply(prefs, true).isEmpty());
        enforceFeatures(prefs);
        QVERIFY(!prefs["featureMeetings"].toBool());
        QVERIFY(!prefs["featureCli"].toBool());
        const auto options = resumeEnrollment(prefs["pendingEnrollment"].toObject());
        QCOMPARE(options.configUrl, url);
        QCOMPARE(options.diagnostics, QString("auto"));
        QVERIFY((!Deployment{"http://localhost", true}.apply(prefs, true).isEmpty()));
        QTemporaryDir dir;
        SetupPlan plan;
        auto resume = options;
        resume.organizationConfig = example();
        resume.organizationConfig["features"] = QJsonObject{{"featureMeetings",true}};
        QVERIFY(planSetup(dir.path(), prefs, resume, plan).isEmpty());
        QVERIFY(machine.apply(plan.settings, false).isEmpty());
        QVERIFY(plan.settings["featureMeetings"].toBool());
        QVERIFY(plan.settings["pendingEnrollment"].toObject().isEmpty());
        QVERIFY((!Deployment{"https://different.example",true}.apply(plan.settings,true).isEmpty()));
        // Device policy must still constrain a legacy, pre-policy enrollment.
        resume.organizationConfig = example();
        QVERIFY(planSetup(dir.path(), prefs, resume, plan).isEmpty());
        plan.settings["featureCli"] = plan.settings["featureMeetings"] = true;
        QVERIFY(machine.apply(plan.settings, true).isEmpty());
        enforceFeatures(plan.settings);
        QVERIFY(!plan.settings["featureCli"].toBool());
        QVERIFY(!plan.settings["featureMeetings"].toBool());
        QVERIFY(!validWorkEdit(plan.settings, {{"featureMods",true}}));
    }
    void managedSwitches() {
        QTemporaryDir dir;
        Settings prefs(dir.path());
        QVERIFY(!prefs.effective()["featureCli"].toBool());
        QVERIFY(!prefs.effective()["featureMeetings"].toBool());
        QVERIFY(!prefs.effective()["screenEnabled"].toBool());
        auto doc = example();
        doc["features"] = QJsonObject{{"featureMeetings",false},{"featureCli",true},{"featureMods",false}};
        QJsonObject patch;
        QVERIFY(organizationPatch(prefs.values(), url, doc, true, patch).isEmpty());
        QVERIFY(prefs.update(patch).isEmpty());
        const auto policy = managedFeatures(prefs.values());
        QCOMPARE(policy.size(), 5);
        QVERIFY(!policy["featureFiles"].toBool(true));
        QVERIFY(!policy["featureYouTube"].toBool(true));
        QVERIFY(!validWorkEdit(prefs.values(), {{"featureMeetings",true}}));
        QVERIFY(!validWorkEdit(prefs.values(), {{"featureCli",false}}));
        QVERIFY(prefs.update({{"featureMeetings",true},{"featureMods",true},{"screenEnabled",true}}).isEmpty());
        Settings after(dir.path());
        QVERIFY(after.load().isEmpty());
        QVERIFY(!after.effective()["featureMeetings"].toBool());
        QVERIFY(!after.effective()["featureMods"].toBool());
        QVERIFY(after.effective()["featureCli"].toBool());
        QVERIFY(after.effective()["screenEnabled"].toBool());
        QVERIFY(!organizationPatch(after.values(), url, example(), false, patch).isEmpty());
        for (const auto& bad : {QJsonObject{{"featureMeetings",1}}, QJsonObject{{"keepAudio",true}}}) {
            doc["features"] = bad;
            QVERIFY(!organizationPatch(after.values(), url, doc, false, patch).isEmpty());
        }
        doc["features"] = QJsonObject{{"featureMeetings",true},{"featureCli",false}};
        QVERIFY(organizationPatch(after.values(), url, doc, false, patch).isEmpty());
        QVERIFY(after.update(patch).isEmpty());
        QVERIFY(after.effective()["featureMeetings"].toBool());
        QVERIFY(!after.effective()["featureCli"].toBool());
        QVERIFY(!after.effective()["featureMods"].toBool());
        doc["features"] = QJsonObject{{"featureCleanup",false},{"featureScreenshots",false}};
        QVERIFY(organizationPatch(after.values(), url, doc, false, patch).isEmpty());
        QVERIFY(after.update(patch).isEmpty());
        QVERIFY(!after.effective()["screenEnabled"].toBool());
        QVERIFY(!after.effective()["featureCleanup"].toBool());
        doc["features"] = QJsonObject{{"featureScreenshots",true}};
        QVERIFY(organizationPatch(after.values(), url, doc, false, patch).isEmpty());
        QVERIFY(after.update(patch).isEmpty());
        QVERIFY(!after.effective()["screenEnabled"].toBool());
    }
    void management() {
        QTemporaryDir root;
        auto settings=defaults();
        settings["pendingEnrollment"]=QJsonObject{{"url",url},{"noIdentity",true}};
        const auto pending=managedProvider(settings);
        QVERIFY(diagnosticReporter(pending["litellm"].toObject()).isEmpty());
        QCOMPARE(managementUrl(pending,"health"),QString("https://config.example/work/v1/health"));
        QVERIFY(!sharingStats(root.path(),pending));
        initializeReporting(root.path(),id);
        auto installation=reportingID(root.path(),pending);
        QVERIFY(validId(installation));
        QCOMPARE(reportingID(root.path(),pending),installation);
        QVERIFY(setSharing(root.path(),pending,false).isEmpty());
        initializeReporting(root.path(),id);
        QVERIFY(reportingID(root.path(),pending).isEmpty());
        QVERIFY(setSharing(root.path(),pending,true).isEmpty());
        QVERIFY(reportingID(root.path(),pending)!=installation);
        initializeUpdates(root.path());
        auto state=releaseStatus(root.path(),settings);
        const auto cohort=state["cohort"];
        initializeUpdates(root.path());
        const auto installed = state["version"].toString();
        const auto current = QVersionNumber::fromString(installed);
        const auto next = QVersionNumber(current.majorVersion(), current.minorVersion(),
                                         current.microVersion() + 1).toString();
        QJsonObject doc{{"schema",1},{"channel","preview"},{"minimum",installed},{"recommended",next},
                        {"rollout",0},{"paused",false}};
        QVERIFY(validPolicy(doc));
        savePolicy(root.path(),id,doc);
        state=releaseStatus(root.path(),settings);
        QVERIFY(!state["belowMinimum"].toBool());
        QVERIFY(state["behind"].toBool());
        QVERIFY(!state["eligible"].toBool());
        doc["minimum"] = next;
        savePolicy(root.path(),id,doc);
        state = releaseStatus(root.path(),settings);
        QCOMPARE(state["cohort"],cohort);
        QVERIFY(state["belowMinimum"].toBool());
        QCOMPARE(state["supported"],state["eligible"]);
        QCOMPARE(state["channel"].toString(),QString("preview"));
        doc["paused"]=true;
        savePolicy(root.path(),id,doc);
        QVERIFY(!releaseStatus(root.path(),settings)["eligible"].toBool());
        doc["rollout"]=101;
        QVERIFY(!validPolicy(doc));
        doc["rollout"]=100;
        doc["url"]="https://unexpected.invalid";
        QVERIFY(!validPolicy(doc));
        QVERIFY(!releaseStatus(root.path(),defaults())["belowMinimum"].toBool());
        QVERIFY(!belowVersion("4.10.0","4.9.18"));
    }
    void updateReceipt() {
        QTemporaryDir root;
        QSettings file(root.filePath("updates.ini"),QSettings::IniFormat);
        initializeUpdates(root.path());
        file.setValue("installed","99.0.0");
        file.setValue("restoring",true);
        initializeUpdates(root.path());
        QCOMPARE(file.value("lastResult").toString(),QString("rollback"));
        QVERIFY(file.value("pinned").toBool());
        file.setValue("pinned",false);
        file.setValue("restoring",true);
        initializeUpdates(root.path());
        QCOMPARE(file.value("lastResult").toString(),QString("failed"));
        QVERIFY(!file.value("pinned").toBool());
        file.setValue("installedRevision","other");
        file.setValue("restoring",true);
        initializeUpdates(root.path());
        QCOMPARE(file.value("lastResult").toString(),QString("rollback"));
        QVERIFY(file.value("pinned").toBool());
        file.setValue("installed","4.2.23");
        initializeUpdates(root.path());
        QCOMPARE(file.value("lastResult").toString(),QString("installed"));
        QVERIFY(!file.value("pinned").toBool());
    }
    void restoreSettingsCompatibility() {
        QTemporaryDir root;
        QVERIFY(QDir(root.path()).mkdir("Restore"));
        const QString hash(64,'a');
        QFile installer(root.filePath("Restore/"+hash+".exe"));
        QVERIFY(installer.open(QIODevice::WriteOnly));
        installer.close();
        for (const auto* prior:{"4.2.23","4.2.22","4.2.21","4.2.17"}) {
            QFile receipt(root.filePath("Restore/previous.json"));
            QVERIFY(receipt.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(receipt.write(QJsonDocument(QJsonObject{{"version",prior},{"sha256",hash}}).toJson())>0);
            receipt.close();
            initializeUpdates(root.path());
            const auto restored=releaseStatus(root.path(),defaults())["previous"].toString();
            const bool compatible = QString(prior)=="4.2.23" || QString(prior)=="4.2.22";
            QCOMPARE(restored,compatible ? QString(prior) : QString{});
        }
    }
    void windowsSource() {
        QTemporaryDir temp;
        const auto root=temp.path();
        for (const auto* invalid : {"", "http://mirror.invalid", "https://x:0", "https://user@x/",
                                    "https://x/?download", "https://x/#", "https://x\\share", "https://x y/"})
            QVERIFY2(!saveReleaseSource(root,invalid,false).isEmpty(),invalid);
        QVERIFY(saveReleaseSource(root,"https://EXAMPLE.test/releases/",false).isEmpty());
        QFile saved(root+"/release-url.txt");
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(),QByteArray("https://example.test/releases"));
        saved.close();
#ifdef Q_OS_WIN
        QVERIFY(!releaseSource(root,false).contains("stable"));
        QCOMPARE(releaseSource(root,true)["stable"].toString(),QString("https://example.test/releases"));
#endif
        QVERIFY(!saveReleaseSource(root,"https://x/",true).isEmpty());
        QVERIFY(saveReleaseSource(root,{},true).isEmpty());
        QVERIFY(!saved.exists());
    }
    void trustedSources() {
        QCOMPARE(organizationUrl(" https://CONFIG.example/work/ "), url);
        QCOMPARE(organizationUrl(url + "/"), url);
        QCOMPARE(organizationUrl("http://[::1]:8787"), QString("http://[::1]:8787/v1/config"));
        for (const auto* input : {"", "https://", "file:///etc/passwd", "http://config.example",
                                  "https://user@config.example", "https://@config.example", "https://x:0",
                                  "https://x?t=a", "https://x#", "ftp://localhost"})
            QVERIFY2(organizationUrl(input).isEmpty(), input);
        QVERIFY(isWorkProvider(id));
        QVERIFY(id != workProviderId("https://other.example/v1/config"));
        QVERIFY(environmentKey(id).startsWith("KOL_WORK_"));
        QVERIFY(environmentKey(id) != environmentKey(customId(gateway)));
        for (const auto& args : QList<QStringList>{{"--speech", "other"},
                                                   {"--gateway", gateway},
                                                   {"--name", "Other"},
                                                   {"--text", "other"},
                                                   {"--providers", "import"}}) {
            SetupOptions o;
            QVERIFY(!parseSetup(QStringList{"--config-url", url} + args, o).isEmpty());
        }
    }
    void managedDiagnostics() {
        QTemporaryDir dir;
        SetupOptions o;
        QVERIFY(!parseSetup({"--diagnostics", "on"}, o).isEmpty());
        auto current = defaults();
        for (const auto& mode : QStringList{"auto", "off", "auto", "on", "auto"}) {
            o = {};
            QCOMPARE(parseSetup({"--config-url", url, "--import", "none", "--diagnostics", mode}, o), QString());
            o.organizationConfig = example();
            SetupPlan plan;
            QCOMPARE(planSetup(dir.path(), current, o, plan), QString());
            const bool enable = mode == "on" ||
                                (mode == "auto" && current["diagnosticsProvider"] != "off");
            QCOMPARE(plan.settings["diagnosticsProvider"].toString(), enable ? id : QString("off"));
            QCOMPARE(plan.summary["diagnosticsEnabled"].toBool(), enable);
            current = plan.settings;
        }
    }
    void setupAndRepeat() {
        QTemporaryDir dir;
        SetupOptions o;
        SetupPlan plan;
        QCOMPARE(parseSetup({"--config-url", "https://config.example/work", "--import", "none",
                             "--organization", "office", "--customer-id", "staff-1", "--cleanup", "on"},
                            o),
                 QString());
        QCOMPARE(o.configUrl, url);
        o.organizationConfig = example();
        auto current = defaults();
        const QJsonObject personal{{"id", customId(gateway)}, {"base", gateway},  {"name", "Mine"},
                                   {"source", "local"},       {"speech", "mine"}, {"text", ""}};
        current["customProviders"] = QJsonArray{personal};
        QCOMPARE(planSetup(dir.path(), current, o, plan), QString());
        QCOMPARE(plan.gatewayId, id);
        QCOMPARE(plan.settings["provider"].toString(), id);
        QCOMPARE(plan.settings["model"].toString(), QString("team-voice"));
        QCOMPARE(plan.settings["cleanupModel"].toString(), QString("team-text"));
        QVERIFY(plan.settings["cleanup"].toBool());
        const auto row = workProvider(plan.settings);
        QCOMPARE(row["litellm"].toObject()["organization"].toString(), QString("office"));
        QCOMPARE(row["litellm"].toObject()["id"].toString(), QString("staff-1"));
        QCOMPARE(plan.settings["customProviders"].toArray().at(0).toObject(), personal);
        auto job = sampleSubmission(plan.settings, id, "fast");
        QCOMPARE(job.validate(), QString());
        QCOMPARE(job.request[id + "Base"].toString(), gateway);
        job.request[id + "Source"] = "mods";
        QVERIFY(!job.validate().isEmpty());
        current = plan.settings;
        current["provider"] = personal["id"];
        current["model"] = "mine";
        current["cleanup"] = false;
        SetupOptions again;
        QCOMPARE(parseSetup({"--config-url", url, "--import", "none"}, again), QString());
        again.organizationConfig = newer();
        QCOMPARE(planSetup(dir.path(), current, again, plan), QString());
        QCOMPARE(plan.settings["provider"], personal["id"]);
        QCOMPARE(plan.settings["model"].toString(), QString("mine"));
        QCOMPARE(plan.settings["cleanupModel"].toString(), QString("text-v2"));
        QVERIFY(!plan.settings["cleanup"].toBool());
        QCOMPARE(workProvider(plan.settings)["litellm"].toObject(), row["litellm"].toObject());
        QCOMPARE(plan.settings["customProviders"].toArray().size(), 2);
    }
    void preserveSelectionsAcrossReopen() {
        QTemporaryDir dir;
        Settings prefs(dir.path());
        QJsonObject patch;
        QCOMPARE(organizationPatch(prefs.values(), url, example(), false, patch), QString());
        QVERIFY(!patch.contains("provider"));
        QCOMPARE(prefs.update(patch), QString());
        const auto row = workProvider(prefs.values());
        QCOMPARE(prefs.update(workDefaults(row)), QString());
        const QJsonObject choice{{"provider", id}, {"model", "team-voice"}};
        const QJsonArray profiles{QJsonObject{{"id", newId()}, {"name", "Mine"}, {"values", choice}}};
        const QJsonArray rules{QJsonObject{{"app", "editor"}, {"provider", id}, {"model", "fast"}}};
        const QJsonArray sites{QJsonObject{
            {"pattern", "https://example.org"}, {"cleanupProvider", id}, {"cleanupModel", "brief"}}};
        QCOMPARE(prefs.update({{"profiles", profiles}, {"appRules", rules}, {"siteRules", sites}}),
                 QString());
        QCOMPARE(organizationPatch(prefs.values(), url, newer(), false, patch), QString());
        QCOMPARE(prefs.update(patch), QString());
        Settings saved(dir.path());
        QCOMPARE(saved.load(), QString());
        const auto p = saved.values();
        QCOMPARE(p["model"].toString(), QString("voice-v2"));
        QCOMPARE(p["cleanupModel"].toString(), QString("text-v2"));
        QCOMPARE(p["profiles"].toArray(), profiles);
        QCOMPARE(p["appRules"].toArray(), rules);
        QCOMPARE(p["siteRules"].toArray(), sites);
        const auto updated = workProvider(p);
        QCOMPARE(updated["id"], row["id"]);
        QCOMPARE(updated["base"], newer().value("gateway"));
        QVERIFY(customModelEnabled(updated, "speech", "team-voice"));
        QVERIFY(customModelEnabled(updated, "speech", "fast"));
        QVERIFY(customModelEnabled(updated, "text", "brief"));
        QVERIFY(!customModelEnabled(updated, "text", "team-text"));
        QVERIFY(!validWorkEdit(p, {{"customProviders", QJsonArray{row}}}));
        auto paused = updated;
        auto work = updated["work"].toObject();
        work["sync"] = false;
        paused["work"] = work;
        paused["imageInput"] = true;
        QVERIFY(validWorkEdit(p, {{"customProviders", QJsonArray{paused}}}));
        QCOMPARE(organizationPatch(p, url, newer(), false, patch), QString());
        QCOMPARE(patch.size(), 1);
        QCOMPARE(patch.value("customProviders"), p["customProviders"]);
    }
    void localPinsStayLocal() {
        QTemporaryDir dir;
        Settings prefs(dir.path());
        QJsonObject patch;
        QCOMPARE(organizationPatch(prefs.values(), url, example(), true, patch), QString());
        QCOMPARE(prefs.update(patch), QString());
        patch = {{"model", "fast"}, {"cleanupModel", "brief"}};
        QCOMPARE(editSettings(prefs.values(), patch), QString());
        QCOMPARE(prefs.update(patch), QString());
        auto temporary = example();
        temporary["speech"] = QJsonArray{"fast"};
        temporary["cleanup"] = QJsonArray{"brief"};
        for (const auto& doc : {temporary, newer()}) {
            QCOMPARE(organizationPatch(prefs.values(), url, doc, false, patch), QString());
            QCOMPARE(prefs.update(patch), QString());
            QCOMPARE(prefs.values()["model"].toString(), QString("fast"));
            QCOMPARE(prefs.values()["cleanupModel"].toString(), QString("brief"));
        }
        patch = workDefaults(workProvider(prefs.values()));
        rememberWorkChoices(prefs.values(), patch);
        QCOMPARE(prefs.update(patch), QString());
        auto speechOnly = example();
        speechOnly["cleanup"] = QJsonArray{};
        QCOMPARE(organizationPatch(prefs.values(), url, speechOnly, false, patch), QString());
        QCOMPARE(prefs.update(patch), QString());
        QCOMPARE(prefs.values()["model"].toString(), QString("team-voice"));
        QCOMPARE(prefs.values()["cleanupModel"].toString(), QString("text-v2"));
    }
    void invalidUpdatesNeverApply() {
        QJsonObject patch;
        QCOMPARE(organizationPatch(defaults(), url, example(), true, patch), QString());
        auto row = workProvider(patch);
        QVERIFY(!organizationPatch(patch, "https://elsewhere.example/v1/config", example(), true, row)
                     .isEmpty());
        for (const auto& bad : QList<QJsonObject>{{{"version", 2}},
                                                  {{"secret", "no"}},
                                                  {{"apiKey", "no"}},
                                                  {{"name", "Team\nname"}},
                                                  {{"name", "Team\tname"}},
                                                  {{"gateway", "http://127.0.0.1:8080"}},
                                                  {{"gateway", "https://user:pass@host"}},
                                                  {{"speech", QJsonArray{}}},
                                                  {{"speech", QJsonArray{"x", "x"}}},
                                                  {{"cleanup", "bad"}},
                                                  {{"cleanup", QJsonArray{QJsonObject{}}}},
                                                  {{"litellm", true}},
                                                  {{"screenEnabled", true}},
                                                  {{"startupMethod", "native"}}}) {
            auto doc = example();
            doc.insert(bad.begin().key(), bad.begin().value());
            QVERIFY(!organizationPatch(defaults(), url, doc, true, patch).isEmpty());
            QVERIFY(patch.isEmpty());
        }
    }
    void managedIdentity() {
        QTemporaryDir dir;
        SetupOptions o;
        SetupPlan plan;
        QCOMPARE(parseSetup({"--config-url", url, "--organization", "staff", "--import", "none"}, o),
                 QString());
        o.organizationConfig = example();
        o.managedKey = true;
        QCOMPARE(planSetup(dir.path(), defaults(), o, plan), QString());
        auto row = workProvider(plan.settings);
        QVERIFY(row["work"].toObject()["managedKey"].toBool());
        QCOMPARE(row["litellm"].toObject()["identity"].toString(), QString("username"));
        QCOMPARE(row["litellm"].toObject()["organization"].toString(), QString("staff"));
        QJsonObject patch;
        QVERIFY(!organizationPatch(plan.settings, url, newer(), false, patch).isEmpty());
        QVERIFY(patch.isEmpty());
        QCOMPARE(organizationPatch(plan.settings, url, newer(), false, patch, true), QString());
        QCOMPARE(workProvider(patch)["litellm"], row["litellm"]);
        QVERIFY(!QJsonDocument(plan.settings).toJson().contains("gatewayKey"));
    }
    void httpContract() {
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const auto source = organizationUrl("http://127.0.0.1:" + QString::number(server.serverPort()));
        const auto valid = QJsonDocument(example()).toJson(QJsonDocument::Compact);
        auto provisioned = example();
        provisioned["gatewayKey"] = "fake-example-key";
        const auto managed = QJsonDocument(provisioned).toJson(QJsonDocument::Compact);
        provisioned["gatewayKey"] = "bad\nkey";
        const auto malformed = QJsonDocument(provisioned).toJson(QJsonDocument::Compact);
        const QByteArray header = "HTTP/1.1 200 OK\r\nContent-Type: application/json; "
                                  "charset=utf-8\r\nConnection: close\r\n\r\n";
        for (const auto& packet : QList<QByteArray>{
                 header + valid, header + managed, header + malformed, "HTTP/1.1 403 Forbidden\r\n\r\n",
                 header + "{", header + QByteArray(66000, ' ') + valid,
                 "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n" + valid,
                 "HTTP/1.1 302 Found\r\nLocation: /other\r\n\r\n"}) {
            bool finished = false;
            QString issue;
            QJsonObject body;
            fetchOrganization(this, source, [&](QString error, QJsonObject doc, QByteArray key) {
                QCOMPARE(key, packet == header + managed ? QByteArray("fake-example-key") : QByteArray());
                issue = error;
                body = doc;
                finished = true;
            });
            QTRY_VERIFY(server.hasPendingConnections());
            auto* client = server.nextPendingConnection();
            QTRY_VERIFY(client->canReadLine());
            const auto request = client->readAll().toLower();
            QVERIFY(request.startsWith("get /v1/config "));
            QVERIFY(request.contains("x-kol-managed-key: 1"));
            QVERIFY(request.contains("x-kol-features: 1"));
            QVERIFY(!request.contains("authorization:"));
            QVERIFY(!request.contains("cookie:"));
            client->write(packet);
            client->disconnectFromHost();
            QTRY_VERIFY(finished);
            QCOMPARE(issue.isEmpty(), packet == header + valid || packet == header + managed);
            QCOMPARE(body, issue.isEmpty() ? example() : QJsonObject{});
            QVERIFY(!server.hasPendingConnections());
        }
    }
};
QTEST_GUILESS_MAIN(OrganizationTest)
#include "organization_test.moc"
