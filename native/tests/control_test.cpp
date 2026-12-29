#include "core/history.h"
#include "core/profiles.h"
#include "core/settings.h"
#include "desktop/control.h"
#include "desktop/control_settings.h"
#include "ipc/channel.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace kol;
class ControlTest final : public QObject {
    Q_OBJECT
  private slots:
    void coverage() {
        const auto schema = controlSchema();
        const auto keys = settingsSchema()["keys"].toObject();
        const auto base = defaults();
        QCOMPARE(keys.keys(), base.keys());
        for (auto i = keys.begin(); i != keys.end(); ++i) {
            const auto field = i.value().toObject();
            QCOMPARE(field["default"], base[i.key()]);
            QVERIFY2(field["mutable"].isBool() && field["available"].isBool(), qPrintable(i.key()));
            QVERIFY2(!field["scope"].toString().isEmpty() && !field["type"].toString().isEmpty(),
                     qPrintable(i.key()));
            if (field.contains("enum"))
                QVERIFY2(field["enum"].toArray().contains(base[i.key()]), qPrintable(i.key()));
        }
        const auto actions = schema["operations"].toObject();
        QVERIFY(actions.contains("stats.reliability"));
        QCOMPARE(operations().value("history.archive").route, QString("history.archive"));
        QCOMPARE(operations().value("devices.forget").route, QString("microphone.forget"));
        for (auto it = actions.begin(); it != actions.end(); ++it) {
            const auto info = it.value().toObject();
            const auto route = operations().value(it.key()).route;
            QVERIFY2(!route.isEmpty() && !route.startsWith("window.") && route != "init" &&
                         route != "control",
                     qPrintable(it.key()));
            const auto flags = info["effects"].toArray();
            if (flags.contains("upload") || flags.contains("delete") || flags.contains("share") ||
                flags.contains("permission"))
                QVERIFY2(info["requiresApply"].toBool() && info["requiresConfirmation"].toBool(),
                         qPrintable(it.key()));
        }
        QVERIFY(!validateControl("window.attach", {}).isEmpty());
        QVERIFY(!validateControl("auth.save",
                                 {{"apply", true},
                                  {"confirm", true},
                                  {"params", QJsonObject{{"key", "dummy"}, {"provider", "openai"}}}})
                     .isEmpty());
    }
    void readAndValidate() {
        QTemporaryDir root;
        auto run = [&](QStringList args) {
            return runControl(args, root.path()).value_or(QJsonObject{});
        };
        QVERIFY(run({"settings"}).isEmpty());
        QVERIFY(run({"doctor"}).isEmpty());
        QVERIFY(run({"history", "show", newId()}).isEmpty());
        QVERIFY(run({"recording", "status", "--json"}).isEmpty());
        QCOMPARE(run({"settings", "list"})["data"].toObject(), settingsSchema());
        QVERIFY(run({"doctor", "--json"})["ok"].toBool());
        for (const auto* tab : {"report", "latency", "reliability", "models", "words", "cost", "saved",
                                "tokens", "speaking", "dictations"}) {
            const auto response = run({"stats", tab});
            QVERIFY2(response["ok"].toBool(), qPrintable(response["error"].toString()));
            const auto data = response["data"].toObject();
            QCOMPARE(data["days"].toArray().size(), 30);
            QVERIFY(data["totals"].toObject()["cost"].isNull());
            QVERIFY(data["totals"].toObject()["tokens"].isNull());
        }
        QVERIFY(!QFileInfo::exists(root.filePath("dictations.sqlite3")));
        QVERIFY(
            run({"settings", "get", "theme"})["data"].toObject()["values"].toObject().contains("theme"));
        for (const auto& command : QStringList{
                 "stats typing-speed --wpm --apply 55", "settings get --profile --content foo",
                 "stats typing-speed --wpm 55 --apply --apply", "stats --days bogus", "stats --from bad",
                 "settings get tyop", "settings reset", "settings reset timer --preview --apply",
                 "settings get --apply", "settings get --bad", "agent window.attach",
                 "auth save --key dummy", "library read x --source history", "history delete foo",
                 "queue resolve --id abc --action skip", "forms file --apply",
                 "stats sharing --provider a --enabled --apply", "stats typing-speed --wpm 0 --apply"}) {
            const auto response = run(command.split(' '));
            QVERIFY2(response["ok"] == false && response.contains("error"), qPrintable(command));
        }
        QVERIFY(run({"stats", "typing-speed", "--wpm", "62", "--apply"})["ok"].toBool());
        QCOMPARE(run({"stats"})["data"].toObject()["wpm"].toInt(), 62);
    }
    void shortcutAndClipboardSettings() {
        QTemporaryDir root;
        Settings settings(root.path());
        auto patch = [&](const QJsonObject& changes) {
            return settingsCommand(settings, "patch", {{"patch", changes}, {"apply", true}},
                                  [&](const QJsonObject& values) { return settings.update(values); }, false);
        };
        const QJsonObject bindings{{"start", QJsonArray{"F3"}}, {"cancel", QJsonArray{"Esc"}}};
        const QJsonObject times{{"F3", 150}, {"Esc", 600}};
        QVERIFY(patch({{"shortcutBindings", bindings}, {"shortcutHoldMs", times},
                       {"keepTranscriptOnClipboard", false}})["ok"].toBool());
        Settings saved(root.path());
        QVERIFY(saved.load().isEmpty());
        QCOMPARE(saved.values()["shortcutHoldMs"].toObject(), times);
        QCOMPARE(saved.effective()["keepTranscriptOnClipboard"], QJsonValue(false));
        QVERIFY(!patch({{"shortcutHoldMs", QJsonObject{{"Esc", -20}}}})["ok"].toBool());
        QVERIFY(patch({{"shortcutBindings", QJsonObject{}}})["ok"].toBool());
        QCOMPARE(settings.values()["shortcutHoldMs"].toObject(), (QJsonObject{{"F3", 150}}));
        QVERIFY(patch({{"toggle", "F8"}})["ok"].toBool());
        QVERIFY(settings.values()["shortcutHoldMs"].toObject().isEmpty());
    }
    void preferencesRoundTrip() {
        QTemporaryDir root;
        const auto work = newId();
        Settings settings(root.path());
        const QJsonArray profiles{QJsonObject{
            {"id", work}, {"name", "Private label"}, {"values", QJsonObject{{"language", "he"}}}}};
        QCOMPARE(settings.update(
                     {{"profiles", profiles},
                      {"activeProfile", work},
                      {"cleanupPrompt", "private prompt"},
                      {"featureRules", true},
                      {"appRules", QJsonArray{QJsonObject{{"app", "editor"}, {"language", "fr"}}}}}),
                 QString{});
        auto command = [&](const QString& action, QJsonObject options = QJsonObject{}) {
            return settingsCommand(
                settings, action, options,
                [&](const QJsonObject& patch) { return settings.update(patch); }, false);
        };
        const auto initial = command("get");
        QVERIFY(!frame(initial).contains("private prompt"));
        QVERIFY(!frame(initial).contains("Private label"));
        const auto revision = initial["data"].toObject().value("revision");
        QJsonObject change{{"patch", QJsonObject{{"language", "de"}}}, {"ifRevision", revision}};
        QVERIFY(command("patch", change)["ok"].toBool());
        QCOMPARE(settings.effective()["language"].toString(), "he");
        change["apply"] = true;
        const auto result = command("patch", change);
        QVERIFY2(result["ok"].toBool(), qPrintable(result["error"].toString()));
        QVERIFY(!command("patch", change)["ok"].toBool());
        Settings view(root.path());
        QVERIFY(view.load().isEmpty());
        QCOMPARE(view.effective()["language"].toString(), "de");
        QCOMPARE(view.values()["language"].toString(), "auto");
        const auto trace = command("explain", {{"app", "editor"}})["data"].toObject();
        QCOMPARE(trace["values"].toObject()["language"].toString(), "fr");
        QVERIFY(trace["resolution"].toObject()["appRule"].toBool());
        QVERIFY(command("inherit", {{"keys", QJsonArray{"language"}}, {"apply", true}})["ok"].toBool());
        QCOMPARE(settings.effective()["language"].toString(), "auto");
        QJsonObject ui{{"language", "es"}};
        QVERIFY(editSettings(settings.values(), ui).isEmpty());
        QVERIFY(settings.update(ui).isEmpty());
        QCOMPARE(runControl({"settings", "get", "language"}, root.path())
                     ->value("data")
                     .toObject()["values"]
                     .toObject()["language"]
                     .toString(),
                 "es");
        auto patch = [&](const QJsonObject& values) {
            return command("patch", {{"patch", values}, {"apply", true}})["ok"].toBool();
        };
        QVERIFY(!patch({{"onboarded", true}}));
        QVERIFY(!patch({{"timerDelaySeconds", -1}, {"language", "it"}}));
        QVERIFY(!patch({{"keepText", false}}));
        const QJsonObject removeRules{{"global", true},
                                      {"patch", QJsonObject{{"appRules", QJsonArray{}}}}};
        QVERIFY(command("patch", removeRules)["data"].toObject()["requiresConfirmation"].toBool());
        auto changeRules = removeRules;
        changeRules["apply"] = true;
        QVERIFY(!command("patch", changeRules)["ok"].toBool());
        QVERIFY(!patch({{"language", true}}));
        QCOMPARE(settings.effective()["language"].toString(), "es");
        QVERIFY(command("patch", {{"global", true},
                                  {"patch", QJsonObject{{"linkOverlayTimer", true}, {"timer", true}}},
                                  {"apply", true}})["ok"]
                    .toBool());
        QVERIFY(settings.values()["loadingTimer"].toBool());
        QVERIFY(command("reset", {{"keys", QJsonArray{"timer"}}, {"apply", true}})["ok"].toBool());
        QCOMPARE(settings.values()["timer"], settings.values()["loadingTimer"]);
    }
    void historyAndReports() {
        QTemporaryDir root;
        const auto now = QDateTime::currentMSecsSinceEpoch() - 1000;
        History writer(root.path());
        QVERIFY(writer.open());
        const auto request = requestSnapshot(defaults());
        QString id;
        for (int i = 1; i <= 52; i++) {
            id = newId();
            QVERIFY(writer.start(id, request, now));
            QVERIFY(writer.transition(id, "transcribing", 32000));
            QVERIFY(writer.setRaw(id, "private raw"));
            QVERIFY(writer.finish(id, "private clean"));
            QVERIFY(writer.edit(id, "private edit"));
            QVERIFY(writer.recordLatency(id, {{"version", 1}, {"stop", 0}, {"dispatch", i}}));
            writer.recordUsage(id, false, request["model"].toString(), 1, 2, 3, .01);
        }
        const auto cmd = [&](QStringList args) {
            return runControl(args, root.path()).value_or(QJsonObject{});
        };
        const auto done = cmd({"queue", "result", id});
        QVERIFY(done["ok"].toBool());
        QVERIFY(done["data"].toObject()["finished"].toBool());
        QVERIFY(!frame(done).contains("private"));
        const auto list =
            cmd({"library", "list", "--source", "history", "--limit", "51", "--search", "private"});
        QVERIFY2(list["ok"].toBool(), qPrintable(list["error"].toString()));
        QVERIFY(!frame(list).contains("private"));
        auto page = list["data"].toObject();
        QCOMPARE(page["items"].toArray().size(), 51);
        const auto next = QString::fromUtf8(frame(page["next"].toObject()));
        const auto last =
            cmd({"library", "list", "--source", "history", "--before", next})["data"].toObject();
        QCOMPARE(last["items"].toArray().size(), 1);
        QVERIFY(!page["items"].toArray().contains(last["items"].toArray().first()));
        const auto oldest =
            cmd({"library", "list", "--source", "history", "--order", "oldest", "--limit", "1"});
        QCOMPARE(oldest["data"].toObject()["items"], last["items"]);
        for (const auto* field : {"raw", "cleaned", "edited", "text"}) {
            const auto read =
                cmd({"library", "read", id, "--source", "history", "--content", "--field", field});
            QVERIFY2(read["ok"].toBool(), qPrintable(read["error"].toString()));
            QCOMPARE(read["data"].toObject()["text"].toString(), QString(field) == "raw" ? "private raw"
                                                                 : QString(field) == "cleaned"
                                                                     ? "private clean"
                                                                     : "private edit");
        }
        const auto path = root.filePath("snippet.txt");
        const QStringList save{"library",   "export",   id,         "--source", "history",
                               "--content", "--apply",  "--search", "edit",     "--limit",
                               "3",         "--output", path};
        QVERIFY(cmd(save)["ok"].toBool());
        QVERIFY(!cmd(save)["ok"].toBool());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("edi"));
        const auto info = cmd({"history", "info", id});
        QVERIFY(!frame(info).contains("private"));
        QCOMPARE(info["data"].toObject()["timing"].toObject()["dispatch"].toInt(), 52);
        const auto stats =
            cmd({"stats", "latency", "--wpm", "60", "--model", request["model"].toString()});
        QVERIFY(!frame(stats).contains("private"));
        const auto report = stats["data"].toObject(), totals = report["totals"].toObject();
        QCOMPARE(totals["count"].toInt(), 52);
        QCOMPARE(totals["words"].toInt(), 104);
        QCOMPARE(totals["tokens"].toInt(), 156);
        QCOMPARE(totals["cost"].toDouble(), .52);
        QCOMPARE(totals["saved"].toInt(), 52);
        QCOMPARE(report["latency"], writer.stats(now, {{"days", 30}})["latency"]);
    }
};
QTEST_GUILESS_MAIN(ControlTest)
#include "control_test.moc"
