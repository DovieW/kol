#include "audio/wave.h"
#include "core/settings.h"
#include "core/history.h"
#include <QTemporaryDir>
#include <QDateTime>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QtTest>
using namespace kol;

class LibraryTest final : public QObject {
    Q_OBJECT
  private slots:
    void microphoneUsageAndPrivacy() {
        QTemporaryDir dir;
        Settings settings(dir.path());
        QCOMPARE(settings.values()["warmSeconds"].toInt(),0);
        for (int ms : {0, 750, 5000})
            QVERIFY(settings.update({{"minimumDictationMs", ms}}).isEmpty());
        for (double ms : {-1.0, 0.5, 5001.0})
            QVERIFY(!settings.update({{"minimumDictationMs", ms}}).isEmpty());
        QVERIFY(!settings.values()["readySound"].toBool());
        QVERIFY(!settings.update({{"preRoll",true}}).isEmpty());
        for (int seconds : {300, 600, 1800})
            QVERIFY(settings.update({{"warmSeconds",seconds}}).isEmpty());
        QVERIFY(!settings.update({{"warmSeconds",1801}}).isEmpty());
        QVERIFY(settings.update({{"warmSeconds",60},{"preRoll",true}}).isEmpty());
        {
            History history(dir.path());
            QVERIFY(history.open());
            QVERIFY(history.countMicrophone("one"));
            QVERIFY(history.countMicrophone("one"));
            QVERIFY(history.countMicrophone("two"));
        }
        History history(dir.path());
        QVERIFY(history.open());
        const auto rows = history.withUsage({QJsonObject{{"id","two"}}, QJsonObject{{"id","one"}},
                                             QJsonObject{{"id","unused"}}});
        QCOMPARE(rows.at(0).toObject()["uses"].toInt(),1);
        QCOMPARE(rows.at(1).toObject()["uses"].toInt(),2);
        QCOMPARE(rows.at(2).toObject()["uses"].toInt(),0);
    }
    void appearanceMigrationAndFeatures() {
        QTemporaryDir dir;
        Settings fresh(dir.path());
        QVERIFY(fresh.load().isEmpty());
        QCOMPARE(fresh.values()["theme"].toString(), "dark");
        QCOMPARE(fresh.values()["style"].toString(), "ribbon");
        QCOMPARE(fresh.values()["loadingStyle"].toString(), "ribbon");
        QCOMPARE(fresh.values()["accentColor"].toString(), "#48bc78");
        QCOMPARE(fresh.values()["recordingColor"].toString(), "#48bc78");
        QCOMPARE(fresh.values()["loadingColor"].toString(), "#ff785f");
        QVERIFY(fresh.values()["allowQueue"].toBool());
        QVERIFY(!fresh.values()["screenEnabled"].toBool());
        QVERIFY(!fresh.values()["showDictate"].toBool());
        QCOMPARE(fresh.values()["protectPasteFocus"], QJsonValue(false));
        QCOMPARE(fresh.values()["checkClipboardAvailability"], QJsonValue(true));
        QCOMPARE(fresh.values()["requireClipboardRead"], QJsonValue(false));
        QCOMPARE(fresh.values()["keepTranscriptOnClipboard"], QJsonValue(true));
        QCOMPARE(fresh.values()["shortcutHoldMs"].toObject(), QJsonObject{});
        for (const auto* key : {"featureFiles", "featureYouTube", "featureMeetings"})
            QCOMPARE(fresh.values()[key], QJsonValue(false));
        for (const auto* key : {"featureShared", "featureCleanup", "featureRules"})
            QCOMPARE(fresh.values()[key], QJsonValue(true));
        QVERIFY(fresh.update({{"featureFiles", true}}).isEmpty());
        Settings reopened(dir.path());
        QVERIFY(reopened.load().isEmpty());
        QCOMPARE(reopened.values(), fresh.values());
        QVERIFY(reopened.values()["featureFiles"].toBool());
        QVERIFY(!reopened.values()["featureYouTube"].toBool());
        QFile old(dir.filePath("settings.json"));
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write(R"({"version":1,"style":"dots","recordingColor":""})");
        old.close();
        Settings existing(dir.path());
        QVERIFY(existing.load().isEmpty());
        for (const auto* key : {"featureFiles", "featureMeetings", "featureYouTube", "featureCli"})
            QVERIFY(!existing.values()[key].toBool());
        QCOMPARE(existing.values()["theme"].toString(), "system");
        QCOMPARE(existing.values()["style"].toString(), "dots");
        QCOMPARE(existing.values()["loadingStyle"].toString(), "sine");
        QCOMPARE(existing.values()["accentColor"].toString(), "#58a6ff");
        QVERIFY(existing.values()["recordingColor"].toString().isEmpty());
        QVERIFY(existing.values()["loadingColor"].toString().isEmpty());
        QVERIFY(existing
                    .update({{"screenMode", "areaAfter"},
                             {"featureFiles", false},
                             {"microphones", QJsonArray{QJsonObject{
                                                 {"id", "usb"}, {"name", "Desk"}, {"enabled", true}}}}})
                    .isEmpty());
        QVERIFY(!existing.update({{"screenMode", "invalid"}}).isEmpty());
        QVERIFY(!existing.update({{"microphones", QJsonArray{QJsonObject{}}}}).isEmpty());
        Settings loaded(dir.path());
        QVERIFY(loaded.load().isEmpty());
        QCOMPARE(loaded.values(), existing.values());
    }
    void replacements() {
        auto p=defaults();
        QJsonArray rules{QJsonObject{{"from","new"},{"to","old"}},
                         QJsonObject{{"from","new york"},{"to","new city"}}};
        p["replacements"]=rules;
        QCOMPARE(validate(p),QString{});
        QCOMPARE(replaceTerms("new york, newer New new!", rules),QString("new city, newer New old!"));
        rules.append(rules.at(0));
        p["replacements"]=rules;
        QVERIFY(!validate(p).isEmpty());
    }
    void loadFileCatalog() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto prev = qgetenv("KOL_HOME");
        qputenv("KOL_HOME", dir.path().toUtf8());
        const auto restore = qScopeGuard([prev] {
            if (prev.isNull())
                qunsetenv("KOL_HOME");
            else
                qputenv("KOL_HOME", prev);
        });
        QFile file(dir.filePath("update.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"([{"id":"gpt-6.9-luna","efforts":["low"]}])");
        file.close();
        QString result = "pending";
        auto loadFile = [&] {
            refreshCatalog(this, file.fileName(), false, [&](QString error) { result = error; });
        };
        loadFile();
        QCOMPARE(result, QString{});
        QCOMPARE(writingModel("gpt-6.9-luna")["tiers"].toArray(), QJsonArray{"default"});
        auto saved = diskModels();
        QCOMPARE(saved, writingModels());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("not JSON");
        file.close();
        loadFile();
        QVERIFY(!result.isEmpty());
        QCOMPARE(diskModels(), saved);
    }
    void siteRulesCannotActivateOrRedirectScreenshots() {
        auto prefs = defaults();
        bool enter = false;
        prefs["screenEnabled"] = true;
        prefs["screenMode"] = "window";
        QVERIFY(
            applySiteOverride(prefs, enter, {{"cleanup", true}, {"screenMode", "display"}}).isEmpty());
        QVERIFY(prefs["cleanup"].toBool());
        QCOMPARE(prefs["screenMode"].toString(), "off");
        prefs["screenMode"] = "areaDuring";
        QVERIFY(
            applySiteOverride(prefs, enter, {{"autoEnter", true}, {"screenMode", "display"}}).isEmpty());
        QVERIFY(enter);
        QCOMPARE(prefs["screenMode"].toString(), "areaDuring");
        QVERIFY(applySiteOverride(prefs, enter,
                                  {{"cleanupProvider", "openai"}, {"cleanupModel", "gpt-6.3-astra"}})
                    .isEmpty());
        QCOMPARE(prefs["screenMode"].toString(), "off");
        QCOMPARE(prefs["cleanupModel"].toString(), "gpt-6.3-astra");
    }
    void rules() {
        auto prefs = defaults();
        bool enter = false;
        QJsonObject app{{"provider", "groq"}, {"model", "whisper-large-v3"}, {"autoEnter", true}};
        QVERIFY(applyOverride(prefs, enter, app).isEmpty());
        QVERIFY(enter);
        QVERIFY(applyOverride(prefs, enter, {{"autoEnter", false}, {"cleanup", true}}).isEmpty());
        QVERIFY(!enter);
        QCOMPARE(prefs["provider"].toString(), "groq");
        QVERIFY(prefs["cleanup"].toBool());
        QVERIFY(!applyOverride(prefs, enter, {{"groqSource", "mods"}}).isEmpty());
        QVERIFY(!applyOverride(prefs, enter, {{"model", "gpt-transcribe"}}).isEmpty());
        app["app"] = "Notes";
        prefs["appRules"] = QJsonArray{app};
        QVERIFY(validate(prefs).isEmpty());
        app["app"] = "notes";
        auto rows = prefs["appRules"].toArray();
        rows.append(app);
        prefs["appRules"] = rows;
        QVERIFY(!validate(prefs).isEmpty());
    }
    void compatible() {
        QVERIFY(customId("http://example.com").isEmpty());
        QVERIFY(customId("https://a:b@example.org").isEmpty());
        const QString base="http://127.0.0.1:8000/v1";
        auto id=customId(base);
        QVERIFY(!id.isEmpty() && id!=customId(base+"2"));
        auto p=defaults();
        QJsonObject row{{"id",id},{"base",base},{"source","local"},{"name","Local"},{"speech","whisper-1"},{"text","small"}};
        p["customProviders"]=QJsonArray{row};
        p["provider"]=id;
        p["model"]="whisper-1";
        p["cleanup"]=true;
        p["cleanupProvider"]=id;
        p["cleanupModel"]="small";
        p["vocabulary"]=QJsonArray{QJsonObject{{"word","Kol"},{"model",""}}};
        QCOMPARE(validate(p),QString{});
        auto request=requestSnapshot(p);
        QCOMPARE(request[id+"Base"].toString(),base);
        QVERIFY(request["cleanupPrompt"].toString().contains("Kol"));
        QVERIFY(request["hint"].toString().isEmpty());
        row["base"]="https://other.example";
        p["customProviders"]=QJsonArray{row};
        QVERIFY(!validate(p).isEmpty());
    }
    void managedSelectionsSurviveReload() {
        QTemporaryDir dir;
        Settings s(dir.path());
        QCOMPARE(s.load(), QString{});
        QJsonObject rule{{"app", "editor"}, {"cleanupProvider", "openai"}, {"cleanupModel", "other/text"}};
        QCOMPARE(s.update({{"openaiSource", "mods"}, {"model", "whisper-1"},
                           {"cleanupProvider", "openai"}, {"cleanupModel", "vendor/קול"},
                           {"appRules", QJsonArray{rule}}}), QString{});
        Settings reopened(dir.path());
        QCOMPARE(reopened.load(), QString{});
        QCOMPARE(reopened.values(), s.values());
    }
    void settings() {
        QTemporaryDir dir;
        Settings s(dir.path());
        QCOMPARE(s.load(), QString{});
        QVERIFY(validate(s.values()).isEmpty());
        QVERIFY(s.values()["keepText"].toBool() && s.values()["keepAudio"].toBool());
        QCOMPARE(dictationModels().size(), 5);
        QVERIFY(modelInfo("openai", "gpt-live-transcribe")["live"].toBool());
        QVERIFY(modelInfo("openai", "gpt-realtime-whisper")["live"].toBool());
        QVERIFY(modelInfo("openai", "whisper-1").isEmpty());
        QVERIFY(writingModel("gpt-6.2-astra")["tiers"].toArray().contains("ultrafast"));
        QVERIFY(!writingModel("gpt-6.3-astra")["tiers"].toArray().contains("ultrafast"));
        QVERIFY(
            parseCatalog(R"([{"id":"gpt-6.3-astra","tiers":["default","ultrafast"],"efforts":["low"]}])")
                .isEmpty());
        QVERIFY(
            !parseCatalog(
                 R"({"openai":{"models":{"gpt-6.2-sol":{"id":"gpt-6.2-sol","reasoning_options":[{"type":"effort","values":["low"]}]}}}})")
                 .isEmpty());
        QVERIFY(!modelInfo("openai", "gpt-transcribe").isEmpty());
        QVERIFY(modelInfo("groq", "gpt-transcribe").isEmpty());
        QVERIFY(!s.update({{"provider", "groq"}}).isEmpty());
        QVERIFY(!s.update({{"apiKey", "never persist"}}).isEmpty());
        QVERIFY(!s.update({{"hold", "f3"}}).isEmpty());
        QVERIFY(!s.update({{"audioDays", 1.25}}).isEmpty());
        QVERIFY(!s.update({{"language", "none"}}).isEmpty());
        const QJsonArray words{QJsonObject{{"word", "Kol"}, {"model", ""}},
                               QJsonObject{{"word", "מילים"}, {"model", "gpt-transcribe"}}};
        QCOMPARE(s.update({{"language", "he"}, {"vocabulary", words}, {"audioDays", 5}}), QString{});
        const auto previous = requestSnapshot(s.values());
        QCOMPARE(previous["hint"].toString(), "Kol, מילים");
        QVERIFY(s.update({{"provider", "groq"}, {"model", "whisper-large-v3"}}).isEmpty());
        Settings other(dir.path());
        QCOMPARE(other.load(), QString{});
        QCOMPARE(other.values(), s.values());
        QCOMPARE(spellingHint(other.values()), "Kol");
        QCOMPARE(previous["provider"].toString(), "openai");
        QFile file(dir.filePath("settings.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("invalid");
        file.close();
        QVERIFY(!other.load().isEmpty());
        QCOMPARE(other.values(), s.values());
    }
    void archiveDictation() {
        QTemporaryDir dir;
        History history(dir.path());
        QVERIFY(history.open());
        const auto id = newId();
        const auto now = QDateTime::currentMSecsSinceEpoch();
        QVERIFY(history.start(id, requestSnapshot(defaults()), now));
        QVERIFY(!history.setArchived(id, true));
        QVERIFY(history.transition(id, "transcribing", BytesPerSecond));
        QVERIFY(history.setRaw(id, "needle"));
        QVERIFY(history.finish(id, "needle"));
        QVERIFY(history.setArchived(id, true));
        QVERIFY(history.lastText().isEmpty());
        QVERIFY(history.page("", 0, 10).isEmpty());
        History reader(dir.path());
        QVERIFY(reader.openReadOnly({{"textDays", 30}}, now));
        QVERIFY(reader.page("needle", 0, 10).isEmpty());
        const QJsonObject options{{"filters", QJsonObject{{"showArchived", true}}}};
        const auto rows = reader.page("needle", 0, 10, options);
        QCOMPARE(rows.size(), 1);
        QVERIFY(rows.first().toObject()["archived"].toInt());
        QVERIFY(reader.get(id)["archived"].toBool());
        QVERIFY(history.setArchived(id, false));
        QCOMPARE(history.lastText(), "needle");
        QCOMPARE(reader.page("needle", 0, 10).size(), 1);
    }
    void legacyModelLookupIsReadOnly() {
        QTemporaryDir dir;
        History history(dir.path());
        QVERIFY(history.open());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const auto id = newId();
        auto snapshot = requestSnapshot(defaults());
        snapshot["provider"] = "Kolboo";
        snapshot["model"] = "Imported";
        QVERIFY(history.start(id, snapshot, now));
        QVERIFY(history.transition(id, "transcribing", BytesPerSecond));
        QVERIFY(history.setRaw(id, "test"));
        QVERIFY(history.finish(id, "test"));
        const QJsonObject imported{{"source", 2}};
        const auto data = history.stats(now, imported, {{id, "legacy-voice"}});
        QCOMPARE(data["choices"].toArray().first().toString(), QString("legacy-voice"));
        QCOMPARE(data["active"].toInt(), 1);
        QCOMPARE(history.stats(now, imported)["choices"].toArray().first().toString(),
                 QString("Unknown model (Kolboo)"));
    }
    void allTimeAndUsage() {
        QTemporaryDir dir;
        History history(dir.path());
        QVERIFY(history.open());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const auto older = now - 200 * 86400000LL;
        const auto id = newId();
        auto snapshot = requestSnapshot(defaults());
        snapshot["model"] = "voice";
        QVERIFY(history.start(id, snapshot, older));
        QVERIFY(history.transition(id, "transcribing", 60 * BytesPerSecond));
        history.recordUsage(id, false, "voice", 12, 3, 15, .125);
        history.recordUsage(id, false, "voice", -1, -1, -1, -1);
        history.recordUsage(id, true, "clean", 4, 2, 6, 0);
        QVERIFY(history.setRaw(id, "one two three"));
        QVERIFY(history.finish(id, "one two"));
        QCOMPARE(history.stats(now)["active"].toInt(), 0);
        const QJsonObject all{{"days", 0}};
        const auto data = history.stats(now, all);
        const auto days = data["days"].toArray();
        QVERIFY(!days.isEmpty() && days.size() <= 90);
        QCOMPARE(data["models"].toArray().size(), 2);
        const auto first = days.first().toObject();
        QCOMPARE(first["count"].toInt(), 1);
        QCOMPARE(first["tokens"].toInt(), 21);
        QCOMPARE(first["cost"].toDouble(), .125);
        QCOMPARE(first["calls"].toInt(), 3);
        QCOMPARE(first["withCost"].toInt(), 2);
        QCOMPARE(first["withTokens"].toInt(), 2);
        QCOMPARE(history.stats(now, {{"days", 0}, {"model", "other"}})["active"].toInt(), 0);
        QCOMPARE(history.stats(now, {{"days", 0}, {"source", 2}})["active"].toInt(), 0);
        const auto date = QDateTime::fromMSecsSinceEpoch(older).date().toString(Qt::ISODate);
        QCOMPARE(history.stats(now, {{"from", date}, {"to", date}, {"length", 2}})["active"].toInt(), 1);
        QVERIFY(history.erase(id));
        QVERIFY(history.stats(now, all)["models"].toArray().isEmpty());
    }
    void speechCostFallback() {
        QTemporaryDir dir;
        History history(dir.path());
        QVERIFY(history.open());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        auto id = newId();
        QVERIFY(history.start(id, requestSnapshot(defaults()), now));
        QVERIFY(history.transition(id, "transcribing", 120 * BytesPerSecond));
        QVERIFY(history.setRaw(id, "example"));
        QVERIFY(history.finish(id, {}));
        auto today = [&] { return history.stats(now)["days"].toArray().last().toObject(); };
        QCOMPARE(today()["cost"].toDouble(), 0.009);
        QCOMPARE(today()["estimated"].toInt(), 1);
        history.recordUsage(id, true, "editor", 5, 2, 7, 0.01);
        QCOMPARE(today()["cost"].toDouble(), 0.019);
        history.recordUsage(id, false, "gpt-transcribe", -1, -1, -1, 0);
        QCOMPARE(today()["estimated"].toInt(), 0);
        QCOMPARE(today()["cost"].toDouble(), 0.01);
    }
    void latencyPercentiles() {
        QTemporaryDir dir;
        History history(dir.path());
        QVERIFY(history.open());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const auto request = requestSnapshot(defaults());
        QString id;
        for (int i = 1; i <= 20; ++i) {
            id = newId();
            QVERIFY(history.start(id, request, now - (i == 20 ? 86400000 : 0)));
            QVERIFY(history.transition(id, "transcribing", BytesPerSecond));
            QVERIFY(history.setRaw(id, "one two"));
            QVERIFY(history.finish(id, {}));
            QVERIFY(history.recordLatency(id, {{"version", 1}, {"stop", 100}, {"dispatch", 100+i}}));
        }
        const auto data = history.stats(now);
        const auto today = data["days"].toArray().last().toObject();
        QCOMPARE(today["timedWords"].toInt(), 38);
        QCOMPARE(today["timedCount"].toInt(), 19);
        const auto rows = data["latency"].toObject()["rows"].toArray();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.first().toObject()["label"].toString(), "Stop to paste dispatch");
        QCOMPARE(rows.last().toObject()["p95"].toInt(), 119);
        QCOMPARE(rows.first().toObject()["p50"].toDouble(), 10.5);
        QCOMPARE(rows.first().toObject()["p95"].toInt(), 19);
        QCOMPARE(history.stats(now, {{"source", 2}})["latency"].toObject()["count"].toInt(), 0);
        history.recordDeferredRestore(id, 1500);
        const auto extra = history.stats(now)["latency"].toObject()["rows"].toArray();
        QCOMPARE(extra.size(), 3);
        QCOMPARE(extra.last().toObject()["p95"].toInt(), 1500);
        QVERIFY(history.erase(id));
        QCOMPARE(history.stats(now)["latency"].toObject()["count"].toInt(), 19);
    }
    void dailyStats() {
        QTemporaryDir dir;
        History h(dir.path());
        QVERIFY(h.open());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        for (int age : {0, 3, 100}) {
            const auto id = newId();
            QVERIFY(h.start(id, requestSnapshot(defaults()), now - age * 86400000LL));
            QVERIFY(h.transition(id, "transcribing", 2 * BytesPerSecond));
            QVERIFY(h.setRaw(id, "private original text"));
            QVERIFY(h.finish(id, "Two words"));
        }
        QVERIFY(h.start(newId(), requestSnapshot(defaults()), now));
        History reader(dir.path());
        QVERIFY(reader.openReadOnly({{"textDays", 1}}, now));
        const auto report = reader.stats(now);
        const auto days = report["days"].toArray();
        QCOMPARE(days.size(), 90);
        QCOMPARE(days.last().toObject()["words"].toInt(), 2);
        QCOMPARE(days.last().toObject()["seconds"].toDouble(), 2.0);
        int count = 0;
        for (const auto& day : days)
            count += day.toObject()["count"].toInt();
        QCOMPARE(count, 1);
        QVERIFY(!QJsonDocument(report).toJson().contains("private"));
    }
    void history() {
        QTemporaryDir dir;
        History h(dir.path());
        QVERIFY(h.open());
        const auto id = newId();
        QVERIFY(h.audioPath("../../outside").isEmpty());
        QVERIFY(!h.start("bad", {}, 1));
        QVERIFY(h.start(id, requestSnapshot(defaults()), 1));
        QVERIFY(!h.start(id, {}, 1));
        QVERIFY(h.transition(id, "transcribing", 200));
        QVERIFY(!h.checkpoint(id, 1, "out of order"));
        QVERIFY(h.checkpoint(id, 0, "original"));
        QVERIFY(!h.checkpoint(id, 0, "duplicate"));
        QCOMPARE(h.parts(id), QStringList{"original"});
        QVERIFY(h.setRaw(id, "original"));
        QVERIFY(h.transition(id, "cleaning", 200));
        QVERIFY(h.finish(id, "Cleaned"));
        QVERIFY(!h.finish(id, "stale"));
        QCOMPARE(h.lastText(), "Cleaned");
        const auto usage=h.usage(1,86400002LL);
        QCOMPARE(usage["bytes"].toInteger(),200);
        QCOMPARE(usage["textDays"].toInt(),1);
        QCOMPARE(usage["audioDays"].toInt(),1);
        QCOMPARE(h.usage(0,86400002LL)["textDays"].toInt(),0);
        QVERIFY(h.edit(id, "Edited 100%"));
        QCOMPARE(h.parts(id).size(), 0);
        QCOMPARE(h.get(id)["raw"].toString(), "original");
        QCOMPARE(h.get(id)["cleaned"].toString(), "Cleaned");
        QCOMPARE(h.lastText(), "Edited 100%");
        QCOMPARE(h.page().size(), 1);
        QCOMPARE(h.page("original").size(), 1);
        QCOMPARE(h.page("100%").size(), 1);
        QCOMPARE(h.page("%%").size(), 0);
        QCOMPARE(h.page({}, 1).size(), 0);
        QVERIFY(h.edit(id, QString::fromUtf8("ÉTÉ Berlin МИР ΑΘΗΝΑ Café")));
        for (const auto* term : {"été", "мир", "αθηνα", "cafe\xcc\x81"}) {
            const auto matches = h.page(QString::fromUtf8(term));
            QCOMPARE(matches.size(), 1);
            QVERIFY(!matches.first().toObject().contains("content"));
            QVERIFY(h.page(QString::fromUtf8(term), 1).isEmpty());
        }
        QVERIFY(h.erase(id));
        QVERIFY(h.page().isEmpty());
        QVERIFY(h.lastText().isEmpty());
    }
    void feedCursorAndFilters() {
        QTemporaryDir dir;
        History h(dir.path());
        QVERIFY(h.open());
        auto prefs=defaults();
        prefs["activeProfile"]="profile";
        auto stored=requestSnapshot(prefs);
        stored["matchedApp"]="Paint";
        const auto add=[&](qint64 time) {
            const auto id=newId();
            QVERIFY(h.start(id,stored,time));
            QVERIFY(h.transition(id,"transcribing",32000));
            QVERIFY(h.setRaw(id,"one two three"));
            QVERIFY(h.finish(id,"أهلا there ... 123"));
        };
        for(int i=0;i<60;++i) add(200);
        QJsonObject filters{{"app","paIN"},{"profile","profile"},{"status","completed"},
                            {"from",200},{"until",201},{"wordsMin",3},{"wordsMax",3},
                            {"bytesMin",32000},{"secondsMax",1},{"hasAudio",false}};
        QJsonObject options{{"feed",true},{"filters",filters}};
        auto rows=h.page("",0,50,options);
        QCOMPARE(rows.size(),50);
        for(const auto& item:rows) {
            const auto row=item.toObject();
            QCOMPARE(row["words"].toInt(),3);
            QCOMPARE(row["seconds"].toDouble(),1.);
            QVERIFY(!row.contains("transcript") && !row.contains("request"));
        }
        add(201);
        options["before"]=rows.last();
        filters.remove("until");
        options["filters"]=filters;
        const auto rest=h.page("three",0,50,options);
        QCOMPARE(rest.size(),10);
        for(const auto& item:rest) QVERIFY(!rows.contains(item));
        filters["hasAudio"]=true;
        options["filters"]=filters;
        QVERIFY(h.page("",0,50,options).isEmpty());
    }
    void interrupted() {
        QTemporaryDir dir;
        const auto id = newId(), failed = newId();
        {
            History h(dir.path());
            QVERIFY(h.open());
            for (const auto& key : {id, failed}) {
                QVERIFY(h.start(key, requestSnapshot(defaults()), 1));
                WaveWriter w;
                QVERIFY(w.open(h.audioPath(key)));
                QVERIFY(w.append(QByteArray(10000, 'a')));
                if (key == failed) {
                    QVERIFY(w.finish());
                    QVERIFY(h.transition(key, "transcribing", 10000));
                    QVERIFY(h.checkpoint(key, 0, "done"));
                }
            }
        }
        History h(dir.path());
        QVERIFY(h.open());
        QVERIFY(h.recover());
        QCOMPARE(h.get(id)["status"].toString(), "interrupted");
        QVERIFY(h.get(id)["hasAudio"].toBool());
        QCOMPARE(h.get(id)["bytes"].toInt(), 10000);
        QCOMPARE(h.parts(failed), QStringList{"done"});
        QVERIFY(h.retry(failed, requestSnapshot(defaults())));
        QVERIFY(!h.retry(failed, requestSnapshot(defaults())));
        QVERIFY(h.setRaw(failed, "done"));
        QVERIFY(h.finish(failed, {}));
        QVERIFY(!h.retry(failed, requestSnapshot(defaults())));
        QVERIFY(h.prune({{"textDays", 1}}, 86400001LL * 2));
        QVERIFY(h.get(failed)["raw"].isNull());
        QVERIFY(h.get(failed)["hasAudio"].toBool());
        QVERIFY(h.prune({{"audioDays", 1}}, 86400001LL * 2));
        QVERIFY(h.get(failed).isEmpty());
        QVERIFY(!QFile::exists(h.audioPath(failed)));
        QVERIFY(h.get(id)["hasAudio"].toBool());
    }
    void largeTextHistory() {
        QTemporaryDir dir;
        History writer(dir.path());
        QVERIFY(writer.open());
        const auto connection=newId();
        {
            auto db=QSqlDatabase::addDatabase("QSQLITE",connection);
            db.setDatabaseName(dir.filePath("dictations.sqlite3"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec(R"(WITH RECURSIVE seq(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM seq WHERE i<10000)
                INSERT INTO dictations(id,created,status,request,provider,model,bytes,keepAudio,keepText,raw)
                SELECT printf('%032x',i),i,'completed','{}','example','fast',4096,0,1,'Text only '||i FROM seq)"));
        }
        QSqlDatabase::removeDatabase(connection);
        const auto wav=writer.audioPath(QString(31,'0')+'1');
        // Simulate a crash between completing a text-only row and removing its audio.
        QFile orphan(wav);
        QVERIFY(orphan.open(QIODevice::WriteOnly));
        orphan.close();
        QElapsedTimer timer;
        timer.start();
        QVERIFY(writer.recover());
        QVERIFY(!QFile::exists(wav));
        const auto recover=timer.restart();
        const auto first=writer.page({},0,50,{{"feed",true}});
        QCOMPARE(first.size(),50);
        QCOMPARE(first.first().toObject()["words"].toInt(),3);
        const auto page=timer.restart();
        QVERIFY(writer.page({},0,50,{{"filters",QJsonObject{{"status","failed"}}}}).isEmpty());
        const auto filter=timer.restart();
        QVERIFY(writer.prune({{"textDays",1}},86400000LL + 1001));
        QCOMPARE(writer.page("Text only 9999").size(),1);
        QCOMPARE(writer.page("",8999).size(),1);
        qInfo()<<"10k rows in ms, recovery"<<recover<<"first 50"<<page<<"filter"<<filter
               <<"expire 1k and verify"<<timer.elapsed();
    }
    void offlineRetentionAndPaging() {
        QTemporaryDir dir;
        History writer(dir.path());
        QVERIFY(writer.open());
        const QJsonObject prefs{{"textDays", 1}, {"audioDays", 2}};
        constexpr qint64 day = 86400000;
        const auto snapshot = requestSnapshot(defaults());
        QString first;
        for (int n = 1; n <= 58; ++n) {
            const auto id = newId();
            if (n == 1)
                first = id;
            QVERIFY(writer.start(id, snapshot, n));
            QVERIFY(writer.transition(id, "transcribing", 100));
            QVERIFY(writer.setRaw(id, "private passage"));
            QVERIFY(writer.finish(id, QString::number(n)));
        }
        QCOMPARE(writer.nextExpiry(prefs), day + 2);
        QCOMPARE(writer.page().size(), 50);
        QCOMPARE(writer.page("passage", 50).size(), 8);
        QCOMPARE(writer.page({}, 57, 1).at(0).toObject()["id"].toString(), first);
        History offline(dir.path());
        QVERIFY(offline.openReadOnly(prefs, day + 3));
        QVERIFY(offline.get(first)["text"].toString().isEmpty());
        QVERIFY(offline.get(first)["raw"].isNull());
        QCOMPARE(offline.get(first)["keepAudio"].toInt(), 1);
        QCOMPARE(offline.page({}, 50).size(), 8);
        QCOMPARE(offline.page("passage", 50).size(), 6);
        History expired(dir.path());
        QVERIFY(expired.openReadOnly(prefs, day * 3));
        QVERIFY(expired.get(first).isEmpty());
        QVERIFY(expired.page().isEmpty());
        QCOMPARE(writer.get(first)["raw"].toString(), "private passage");
        QVERIFY(writer.prune(prefs, day + 3));
        QCOMPARE(writer.nextExpiry(prefs), day + 4);
        QCOMPARE(writer.page("passage", 50).size(), 6);
    }
    void privacy() {
        QTemporaryDir dir;
        History h(dir.path());
        QVERIFY(h.open());
        auto snapshot = requestSnapshot(defaults());
        snapshot["keepAudio"] = snapshot["keepText"] = false;
        snapshot["hint"] = "private";
        auto id = newId();
        QVERIFY(h.start(id, snapshot, 1));
        WaveWriter w;
        QVERIFY(w.open(h.audioPath(id)));
        QVERIFY(w.append("xx"));
        QVERIFY(w.finish());
        QVERIFY(h.transition(id, "transcribing", 2));
        QVERIFY(!h.checkpoint(id, 0, "example"));
        QVERIFY(h.setRaw(id, "test"));
        QVERIFY(!h.get(id)["request"].toObject().contains("hint"));
        QVERIFY(h.get(id)["raw"].isNull());
        QVERIFY(h.finish(id, {}));
        QVERIFY(h.page().isEmpty());
        QVERIFY(!QFileInfo::exists(h.audioPath(id)));
    }
};
QTEST_GUILESS_MAIN(LibraryTest)
#include "library_test.moc"
