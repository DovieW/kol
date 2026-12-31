#include "core/profiles.h"
#include "core/settings.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace kol;

class ProfileTest final : public QObject {
    Q_OBJECT
    const QString work = newId(), code = newId(), prose = newId(), writer = newId();
    QJsonObject sample() const {
        auto p = defaults();
        p["profiles"] =
            QJsonArray{QJsonObject{{"id", work},
                                   {"name", "Work"},
                                   {"values", QJsonObject{{"language", "he"}, {"timer", true}}}},
                       QJsonObject{{"id", code},
                                   {"name", "Code"},
                                   {"parent", work},
                                   {"values", QJsonObject{{"cleanup", false}}}},
                       QJsonObject{{"id", prose},
                                   {"name", "Prose"},
                                   {"values", QJsonObject{{"cleanup", true},
                                                          {"cleanupProfile", writer},
                                                          {"overlayPreset", "orbit"}}}}};
        p["activeProfile"] = code;
        p["cleanupProfiles"] = QJsonArray{QJsonObject{
            {"id", writer},
            {"name", "Writer"},
            {"values", QJsonObject{{"cleanupPrompt", "Edit prose."}, {"screenMode", "window"}}}}};
        p["appRules"] = QJsonArray{QJsonObject{{"app", "editor"}, {"language", "fr"}},
                                   QJsonObject{{"app", "org.test.editor"},
                                               {"profile", prose},
                                               {"timer", true},
                                               {"delivery", "copy"},
                                               {"autoEnter", true}}};
        return p;
    }
  private slots:
    void reverseRuleOnce() {
        Destination app;
        app.apps = QStringList{"editor.exe"};
        for (bool baseline : {false, true}) {
            Resolution route;
            route.enter = baseline;
            route.values["enterOverrideSeconds"] = 1;
            EnterRules rules;
            rules.begin(app, route, false, 0);
            rules.reverseOnce();
            QCOMPARE(rules.enabled(), !baseline);
            rules.remember(1);
            rules.begin(app, route, true, 2);
            QCOMPARE(rules.enabled(), baseline);
            rules.toggle(10);
            rules.reverseOnce();
            QCOMPARE(rules.enabled(), baseline);
            rules.remember(900);
            rules.begin(app, route, true, 950);
            QCOMPARE(rules.enabled(), !baseline);
            rules.begin(app, route, true, 1010);
            QCOMPARE(rules.enabled(), baseline);
        }
    }
    void enterOverrides() {
        auto prefs = defaults();
        QVERIFY(prefs["autoSpace"].toBool());
        QCOMPARE(prefs["autoSpaceSeconds"].toInt(), 60);
        QVERIFY(prefs["allowCrossAppEnter"].toBool());
        Destination first, second;
        first.apps = QStringList{"first.exe"};
        second.apps = QStringList{"second.exe"};
        auto route = resolveDestination(prefs, first);
        QVERIFY(!route.enter);
        EnterRules rules;
        rules.begin(first, route, true, 0);
        rules.toggle(100);
        rules.remember(100);
        rules.begin(second, route, true, 200);
        QVERIFY(!rules.enabled());
        rules.begin(first, route, true, 300000);
        QVERIFY(rules.enabled());
        rules.remember(310000);
        rules.begin(first, route, true, 600000);
        QVERIFY(rules.enabled());
        rules.begin(first, route, true, 610000);
        QVERIFY(!rules.enabled());
        prefs["featureRules"] = true;
        prefs["ruleEnterDefault"] = true;
        prefs["appRules"] = QJsonArray{QJsonObject{{"app", "first.exe"}, {"autoEnter", false}}};
        QVERIFY(!resolveDestination(prefs, first).enter);
        QVERIFY(resolveDestination(prefs, second).enter);
    }
    void enterExpiryNotice() {
        Destination editor, chat;
        editor.apps = QStringList{"editor.exe"};
        chat.apps = QStringList{"chat.exe"};
        Resolution route;
        route.values["enterOverrideSeconds"] = 30;
        for (bool baseline : {false, true}) {
            route.enter = baseline;
            EnterRules rules;
            rules.begin(editor, route, true, 0);
            QVERIFY(!rules.takeExpiryNotice());
            rules.toggle(1);
            rules.begin(editor, route, true, 30000);
            QVERIFY(!rules.takeExpiryNotice());
            rules.begin(chat, route, true, 30001);
            QVERIFY(!rules.takeExpiryNotice());
            rules.begin(editor, route, false, 30002);
            QVERIFY(!rules.takeExpiryNotice());
            rules.begin(editor, route, true, 30003);
            QCOMPARE(rules.enabled(), baseline);
            QVERIFY(rules.takeExpiryNotice());
            QVERIFY(!rules.takeExpiryNotice());
            rules.begin(editor, route, true, 30004);
            QVERIFY(!rules.takeExpiryNotice());
            rules.toggle(30005);
            rules.toggle(30006);
            rules.begin(editor, route, true, 70000);
            QVERIFY(!rules.takeExpiryNotice());
        }
    }
    void loadingClicksUseRecordingRules() {
        Destination first, second;
        first.apps = QStringList{"editor.exe"};
        second.apps = QStringList{"chat.exe"};
        auto route = resolveDestination(defaults(), first);
        route.values["enterOverrideSeconds"] = 30;
        for (bool baseline : {false, true}) {
            route.enter = baseline;
            EnterRules rules;
            rules.begin(first, route, true, 0);
            rules.stopped("a", 10);
            rules.begin(second, route, true, 20);
            rules.loadingClick("a", !baseline, 100);
            QCOMPARE(rules.enabled(), baseline);
            rules.begin(second, route, true, 101);
            QCOMPARE(rules.enabled(), baseline);
            rules.begin(first, route, true, 30099);
            QCOMPARE(rules.enabled(), !baseline);
            rules.begin(first, route, true, 30100);
            QCOMPARE(rules.enabled(), baseline);
            rules.loadingClick("a", !baseline, 30101);
            rules.loadingClick("a", baseline, 30102);
            rules.ended("a");
            rules.loadingClick("a", !baseline, 30103);
            rules.begin(first, route, true, 30104);
            QCOMPARE(rules.enabled(), baseline);
        }
    }
    void enterClickResetsTimerImmediately() {
        Destination app;
        app.apps = QStringList{"editor.exe"};
        for (bool baseline : {false, true}) {
            auto route = resolveDestination(defaults(), app);
            route.enter = baseline;
            EnterRules rules;
            rules.begin(app, route, true, 0);
            rules.toggle(1);
            rules.begin(app, route, true, 2); // Cancel without a normal stop.
            QCOMPARE(rules.enabled(), !baseline);
            rules.toggle(3);
            rules.begin(app, route, true, 4);
            QCOMPARE(rules.enabled(), baseline);
            rules.toggle(5);
            rules.clear();
            rules.remember(6);
            rules.begin(app, route, true, 7);
            QCOMPARE(rules.enabled(), baseline);
            route.values["enterOverrideSeconds"] = 0;
            rules.begin(app, route, true, 8);
            rules.toggle(9);
            rules.begin(app, route, true, 10);
            QCOMPARE(rules.enabled(), baseline);
        }
    }
    void enterOverrideScope() {
        auto prefs = defaults();
        Destination chat{{"browser.exe"}, "window", true,
                         {{"token", "one"}, {"rule", QJsonObject{}},
                          {"matches", QJsonArray{"https://example.test/chat"}}}};
        EnterRules rules;
        auto begin = [&](bool usingRules) {
            rules.begin(chat, resolveDestination(prefs, chat), usingRules, 100);
        };
        begin(true);
        rules.toggle(100);
        rules.remember(100);
        chat.context["token"] = "two";
        begin(true);
        QVERIFY(rules.enabled());
        chat.context["matches"] = QJsonArray{"https://other.test"};
        begin(true);
        QVERIFY(!rules.enabled());
        prefs["enterOverrideSeconds"] = 0;
        rules.toggle(100);
        rules.remember(100);
        begin(true);
        QVERIFY(!rules.enabled());
        prefs["ruleEnterDefault"] = true;
        begin(false);
        QVERIFY(!rules.usingRules());
        rules.toggle(100);
        QVERIFY(rules.enabled());
    }
    void localSitesMatchAppsAndOverrideBrowserRules() {
        auto p = sample();
        const QString home = "https://example.test", chat = home + "/Chat";
        p["siteRules"] = QJsonArray{
            QJsonObject{{"pattern", chat + "/"}, {"profile", prose}, {"device", "desk"},
                        {"language", "de"}, {"delivery", "paste"}, {"autoEnter", false},
                        {"screenMode", "window"}},
            QJsonObject{{"pattern", home}, {"provider", "groq"}, {"model", "whisper-large-v3"},
                        {"language", "it"}, {"autoEnter", true}}};
        QCOMPARE(validate(p), QString{});
        Destination tab{{"editor"}, "window", true,
                        {{"token", "opaque"}, {"rule", QJsonObject{{"cleanup", false}}},
                         {"matches", QJsonArray{chat, home, "https://unknown.test"}}}};
        const auto local = resolveDestination(p, tab);
        QCOMPARE(local.error, QString{});
        QVERIFY(local.site);
        QCOMPARE(local.app, "editor");
        QCOMPARE(local.values["language"].toString(), "de");
        QCOMPARE(local.sources["language"].toString(), "Site rule");
        QCOMPARE(local.values["provider"].toString(), "groq");
        QCOMPARE(local.values["model"].toString(), "whisper-large-v3");
        QCOMPARE(local.values["device"].toString(), "desk");
        QCOMPARE(local.values["delivery"].toString(), "paste");
        QCOMPARE(local.values["style"].toString(), "fireflies");
        QCOMPARE(local.values["cleanupPrompt"].toString(), "Edit prose.");
        QVERIFY(local.values["cleanup"].toBool());
        QVERIFY(!local.enter);
        QVERIFY(local.explicitScreen);
        QVERIFY(!local.values["screenEnabled"].toBool());
        tab.context["matches"] = QJsonArray{home};
        const auto parent = resolveDestination(p, tab);
        QCOMPARE(parent.values["language"].toString(), "it");
        QVERIFY(parent.enter);
        QVERIFY(!parent.explicitScreen);
        QVERIFY(!parent.values["cleanup"].toBool());
        tab.context.remove("token");
        const auto disconnected = resolveDestination(p, tab);
        QVERIFY(!disconnected.site && !disconnected.enter);
        QCOMPARE(disconnected.values["language"].toString(), "fr");
        tab.context["token"] = "opaque";
        p["featureRules"] = false;
        const auto disabled = resolveDestination(p, tab);
        QVERIFY(!disabled.site && !disabled.enter);
        QCOMPARE(disabled.values["language"].toString(), "he");
    }
    void desktopSiteValidationAndStorage() {
        QCOMPARE(sitePattern(" HTTPS://Example.test:443/one/../Chat/// "), "https://example.test/Chat");
        QCOMPARE(sitePattern("http://example.test:8000/"), "http://example.test:8000");
        for (const QString address : {"file:///tmp", "localhost", "https://", "https://u:p@example.test",
                                      "https://example.test?q=1", "https://example.test/#id",
                                      "https://example.test\\foo"})
            QVERIFY2(sitePattern(address).isEmpty(), qPrintable(address));
        QTemporaryDir dir;
        Settings settings(dir.path());
        const QJsonObject rule{{"pattern", "https://EXAMPLE.test:443/Chat"}, {"delivery", "paste"}};
        const QJsonArray rules{rule};
        QCOMPARE(settings.update({{"siteRules", rules}, {"delivery", "copy"}, {"plasmaPaste", "copy"}}),
                 QString{});
        Settings restored(dir.path());
        QCOMPARE(restored.load(), QString{});
        QCOMPARE(restored.values()["siteRules"].toArray(), rules);
        QVERIFY(needsPasteAccess(restored.effective()));
        auto duplicate = rule;
        duplicate["pattern"] = "https://example.test/Chat/";
        QVERIFY(!restored.update({{"siteRules", QJsonArray{rule, duplicate}}}).isEmpty());
        duplicate["pattern"] = "https://example.test/chat";
        QCOMPARE(restored.update({{"siteRules", QJsonArray{rule, duplicate}}}), QString{});
        duplicate["screenEnabled"] = true;
        QVERIFY(!restored.update({{"siteRules", QJsonArray{duplicate}}}).isEmpty());
    }
    void loadingOverridesFollowAppPreset() {
        auto p = defaults();
        QCOMPARE(loadingValues(p)["overlayBorder"].toString(), "#ff785f");
        p["loadingOverrides"] = QJsonObject{};
        QCOMPARE(loadingValues(p), p);
        const auto preset = newId();
        const QJsonObject loading{{"overlaySpeed", 225}, {"overlayHeight", 150},
                                  {"overlay", "topLeft"}, {"borderWidth", 3}, {"preview", true}};
        const QJsonObject settings{{"loadingOverrides", loading}, {"loadingSpinner", true},
                                   {"overlaySpeed", 75}, {"scale", 125}};
        p["overlayPresets"] = QJsonArray{QJsonObject{{"id", preset}, {"name", "Custom"}, {"values", settings}}};
        p["appRules"] = QJsonArray{QJsonObject{{"app", "editor"}, {"overlayPreset", preset}}};
        QCOMPARE(validate(p), QString{});
        const auto recording = resolveSettings(p, {"editor"}).values;
        const auto processing = loadingValues(recording);
        QCOMPARE(recording["overlaySpeed"].toInt(), 75);
        QCOMPARE(processing["overlaySpeed"].toInt(), 225);
        QCOMPARE(processing["scale"].toInt(), 125);
        QCOMPARE(processing["overlayHeight"].toInt(), 150);
        QCOMPARE(processing["overlay"].toString(), QString("topLeft"));
        QVERIFY(!recording["preview"].toBool());
        QVERIFY(processing["preview"].toBool());
        QVERIFY(processing["loadingSpinner"].toBool());
        QVERIFY(!resolveSettings(p, {"different"}).values["loadingSpinner"].toBool());
        for (const auto& invalid : {QJsonObject{{"delivery", "copy"}}, QJsonObject{{"scale", false}},
                                    QJsonObject{{"overlaySpeed", 0}}, QJsonObject{{"overlayBackground", "bad"}},
                                    QJsonObject{{"statusStages", QJsonArray{"other"}}},
                                    QJsonObject{{"loadingOverrides", loading}}}) {
            auto bad = p;
            bad["loadingOverrides"] = invalid;
            QVERIFY(!validate(bad).isEmpty());
        }
    }
    void linkedOverlayPairsAndLegacySettings() {
        QTemporaryDir dir;
        Settings settings(dir.path());
        auto change = [&](QJsonObject edit) {
            auto error = editSettings(settings.values(), edit);
            return error.isEmpty() ? settings.update(edit) : error;
        };
        QCOMPARE(change({{"timer", true}, {"loadingSpinner", true}, {"meter", false}}), QString{});
        QVERIFY(settings.effective()["loadingTimer"].toBool());
        QVERIFY(settings.effective()["recordingDot"].toBool());
        QVERIFY(!settings.effective()["loadingMeter"].toBool());
        QCOMPARE(change({{"linkOverlayMotion", true}, {"loadingReactive", true}}), QString{});
        QVERIFY(!settings.effective()["recordingLoop"].toBool());
        QCOMPARE(change({{"recordingLoop", true}}), QString{});
        QVERIFY(!settings.effective()["loadingReactive"].toBool());
        QCOMPARE(change({{"linkOverlayTimer", false}, {"loadingTimer", false}}), QString{});
        Settings restored(dir.path());
        QCOMPARE(restored.load(), QString{});
        QCOMPARE(restored.effective(), settings.effective());

        auto old = sample();
        for (const auto* name : {"linkOverlayMeter", "linkOverlayTimer", "linkOverlayIndicator",
                                 "linkOverlayMotion"})
            old.remove(name);
        old["meter"] = false;
        old["overlayPresets"] = QJsonArray{QJsonObject{
            {"id", newId()}, {"name", "Quiet"}, {"values", QJsonObject{{"loadingSpinner", true}}}}};
        QFile file(dir.filePath("settings.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write(QJsonDocument(old).toJson()) > 0);
        file.close();
        QCOMPARE(restored.load(), QString{});
        QVERIFY(!restored.values()["linkOverlayMeter"].toBool());
        QVERIFY(restored.values()["loadingMeter"].toBool());
        QVERIFY(restored.values()["linkOverlayTimer"].toBool());
        QVERIFY(!restored.effective()["linkOverlayTimer"].toBool());
        QVERIFY(restored.effective()["timer"].toBool());
        const auto preset = restored.values()["overlayPresets"].toArray().first().toObject()["values"].toObject();
        QCOMPARE(preset.value("linkOverlayIndicator"), QJsonValue(false));
        QVERIFY(preset["loadingSpinner"].toBool());
        QCOMPARE(restored.update({{"scale", 110}}), QString{});
        const auto saved = restored.values();
        QCOMPARE(restored.load(), QString{});
        QCOMPARE(restored.values(), saved);
    }
    void optionalStyleAndColorLinksBelongToOnePreset() {
        QTemporaryDir dir;
        Settings settings(dir.path());
        auto change = [&](QJsonObject edit) {
            auto error = editSettings(settings.values(), edit);
            return error.isEmpty() ? settings.update(edit) : error;
        };
        QCOMPARE(change({{"overlayPreset", "orbit"}}), QString{});
        QCOMPARE(change({{"style", "peaks"}, {"loadingStyle", "comets"},
                         {"loadingOverrides", QJsonObject{{"borderWidth", 3}}}}), QString{});
        const auto preset = settings.effective()["overlayPreset"].toString();
        QVERIFY(validId(preset));
        QCOMPARE(settings.effective()["style"].toString(), "peaks");
        QCOMPARE(settings.effective()["loadingStyle"].toString(), "comets");
        QCOMPARE(change({{"linkOverlayStyle", true}, {"loadingStyle", "comets"},
                         {"linkOverlayColor", true}, {"recordingColor", "#ffffff"}}), QString{});
        QCOMPARE(settings.effective()["style"].toString(), "comets");
        QCOMPARE(settings.effective()["loadingColor"].toString(), "#ffffff");
        QCOMPARE(change({{"style","studio"}, {"loadingColor","#336699"}}), QString{});
        Settings restored(dir.path());
        QCOMPARE(restored.load(), QString{});
        QCOMPARE(restored.effective()["loadingStyle"].toString(), "studio");
        QCOMPARE(restored.effective()["recordingColor"].toString(), "#336699");
        QCOMPARE(loadingValues(restored.effective())["borderWidth"].toInt(), 3);
        QCOMPARE(change({{"overlayPreset", "minimal"}}), QString{});
        QVERIFY(!settings.effective()["linkOverlayStyle"].toBool());
        QVERIFY(!settings.effective()["linkOverlayColor"].toBool());
        QCOMPARE(change({{"overlayPreset", preset}}), QString{});
        QVERIFY(settings.effective()["linkOverlayStyle"].toBool());
        QCOMPARE(change({{"linkOverlayStyle",false}, {"linkOverlayColor",false}}), QString{});
        QCOMPARE(settings.effective()["style"],settings.effective()["loadingStyle"]);
        QCOMPARE(change({{"loadingStyle", "peaks"}, {"loadingColor","#ffffff"}}), QString{});
        QCOMPARE(settings.effective()["style"].toString(),"studio");
        QCOMPARE(settings.effective()["recordingColor"].toString(),"#336699");
    }
    void sharedVocabulary() {
        auto p = defaults();
        QJsonArray words, rules;
        const QStringList models{"gpt-transcribe", "gpt-live-transcribe", "gpt-realtime-whisper",
                                 "custom-voice"};
        for (int i = 0; i < 1000; ++i)
            words.append(QJsonObject{{"word", QString("w%1").arg(i)}, {"model", models[i % 4]}});
        for (int i = 0; i < 100; ++i)
            rules.append(QJsonObject{{"app", QString("editor-%1").arg(i)}, {"language", "de"}});
        p["vocabulary"] = words;
        p["appRules"] = rules;
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(validate(p), QString{});
        const auto saveUs = timer.nsecsElapsed() / 1000;
        timer.restart();
        const auto local = resolveSettings(p, {"editor-99"});
        QCOMPARE(local.error, QString{});
        QCOMPARE(local.values["language"].toString(), QString("de"));
        QCOMPARE(validateValues(local.values), QString{});
        const auto request = requestSnapshot(local.values);
        qInfo() << "100 rules / 1000 words, validate (us)" << saveUs << "route and snapshot (us)"
                << timer.nsecsElapsed() / 1000;
        QVERIFY(request["hint"].toString().contains("w996"));
        QVERIFY(!request["hint"].toString().contains("w997"));
        words.append(QJsonObject{{"word", "overflow"}, {"model", ""}});
        rules.replace(99, QJsonObject{{"app", "editor-99"}, {"vocabulary", words}});
        p["appRules"] = rules;
        QVERIFY(!validate(p).isEmpty());
    }
    void routeSpecificCleanupBudget() {
        auto p = defaults();
        QJsonArray words;
        for (int i = 0; i < 130; ++i)
            words.append(QJsonObject{{"word", QString(124, 'x') + QString::number(i)},
                                     {"model", "gpt-realtime-whisper"}});
        p["vocabulary"] = words;
        p["featureCleanup"] = true;
        QCOMPARE(validate(p), QString{});
        p["appRules"] = QJsonArray{QJsonObject{{"app", "editor"},
                                               {"provider", "openai"},
                                               {"model", "gpt-realtime-whisper"}}};
        QVERIFY(validate(p).contains("Shorten cleanup instructions"));
    }
    void composition() {
        auto p = sample();
        QCOMPARE(validate(p), QString{});
        auto local = resolveSettings(p, {"ORG.test.editor", "editor"});
        QCOMPARE(local.error, QString{});
        QCOMPARE(local.app, QString("org.test.editor"));
        QCOMPARE(local.values["language"].toString(), QString("he"));
        QCOMPARE(local.sources["language"].toString(), QString("Work"));
        QCOMPARE(local.values["timer"].toBool(), true);
        QCOMPARE(local.sources["timer"].toString(), QString("App rule"));
        QCOMPARE(local.values["style"].toString(), QString("fireflies"));
        QCOMPARE(local.values["cleanupPrompt"].toString(), QString("Edit prose."));
        QVERIFY(local.enter);
        QVERIFY(local.values["cleanup"].toBool());
        QVERIFY(!local.values["screenEnabled"].toBool());
        QCOMPARE(resolveSettings(p, {"editor"}).values["language"].toString(), QString("fr"));
        p["featureRules"] = false;
        QCOMPARE(resolveSettings(p, {"editor"}).values["language"].toString(), QString("he"));
    }
    void microphonePreferences() {
        auto p = sample();
        QJsonObject patch{{"nativeInput", true}, {"readySound", true}};
        QCOMPARE(editSettings(p, patch), QString{});
        for (auto it = patch.begin(); it != patch.end(); ++it)
            p.insert(it.key(), it.value());
        QVERIFY(!p["nativeInput"].toBool());
        QVERIFY(!p["readySound"].toBool());
        p["appRules"] = QJsonArray{QJsonObject{{"app", "editor"}, {"readySound", false}}};
        QCOMPARE(validate(p), QString{});
        QVERIFY(resolveSettings(p).values["readySound"].toBool());
        const auto local = resolveSettings(p, {"editor"});
        QVERIFY(!local.values["readySound"].toBool());
        QVERIFY(local.values["nativeInput"].toBool());
    }
    void pinPasteAcrossDefaultChanges() {
        auto p = sample();
        p["plasmaPaste"] = "copy";
        p["delivery"] = "copy";
        p["pasteRevoked"] = true;
        p["appRules"] = QJsonArray{QJsonObject{{"app", "editor"}, {"delivery", "paste"}}};
        for (bool global : {true, false}) {
            p["paste"] = global;
            QCOMPARE(validate(p), QString{});
            QVERIFY(needsPasteAccess(resolveSettings(p).values));
            auto local = resolveSettings(p, {"editor"}).values;
            selectDelivery(local, "standard");
            QVERIFY(local["paste"].toBool());
            QCOMPARE(local["plasmaPaste"].toString(), QString("standard"));
            QVERIFY(local["pasteRevoked"].toBool());
            auto other = resolveSettings(p, {"chat"}).values;
            selectDelivery(other, "standard");
            QCOMPARE(other["paste"].toBool(), global);
            QCOMPARE(other["plasmaPaste"].toString(), QString("copy"));
        }
        bool enter = false;
        QVERIFY(!applySiteOverride(p, enter, {{"delivery", "paste"}}).isEmpty());
        p["featureRules"] = false;
        QVERIFY(!needsPasteAccess(resolveSettings(p).values));
        p["featureRules"] = true;
        p["activeProfile"] = "";
        p["profiles"] = QJsonArray{
            QJsonObject{{"id", work}, {"name", "Work"}, {"values", QJsonObject{{"delivery", "paste"}}}},
            QJsonObject{{"id", code}, {"name", "Code"}, {"parent", work}, {"values", QJsonObject{}}}};
        p["appRules"] = QJsonArray{QJsonObject{{"app", "editor"}, {"profile", code}}};
        QCOMPARE(validate(p), QString{});
        QVERIFY(needsPasteAccess(resolveSettings(p).values));
        p["appRules"] = QJsonArray{
            QJsonObject{{"app", "editor"}, {"profile", code}, {"delivery", "history"}}};
        QVERIFY(!needsPasteAccess(resolveSettings(p).values));
        p["appRules"] = QJsonArray{};
        QVERIFY(!needsPasteAccess(resolveSettings(p).values));
        p["activeProfile"] = code;
        QVERIFY(needsPasteAccess(resolveSettings(p).values));
    }
    void restrictOverrides() {
        auto p = sample();
        for (const auto* key : {"screenEnabled", "keepAudio", "openaiSource", "paste", "warmSeconds",
                                "startAtLogin", "shortcutBindings"}) {
            auto test = p;
            test["appRules"] = QJsonArray{QJsonObject{{"app", "test"}, {key, p[key]}}};
            QVERIFY2(!validate(test).isEmpty(), key);
        }
        bool enter = false;
        QVERIFY(!applySiteOverride(p, enter, {{"profile", prose}}).isEmpty());
        QVERIFY(!applySiteOverride(p, enter, {{"cleanupProfile", writer}}).isEmpty());
        QVERIFY(!applySiteOverride(p, enter, {{"device", "something"}}).isEmpty());
        QCOMPARE(p, sample());
        p["cleanupProfiles"] = QJsonArray{};
        QVERIFY(!validate(p).isEmpty());
        p = sample();
        p["profiles"] = QJsonArray{
            QJsonObject{{"id", code}, {"name", "Code"}, {"parent", code}, {"values", QJsonObject{}}}};
        QVERIFY(validate(p).contains("itself"));
        p = sample();
        p["appRules"] = QJsonArray{QJsonObject{{"app", "editor"}, {"delivery", "history"}}};
        p["keepText"] = false;
        QVERIFY(!validate(p).isEmpty());
    }
    void inheritanceAndPresets() {
        QTemporaryDir dir;
        Settings settings(dir.path());
        QCOMPARE(settings.update(sample()), QString{});
        auto change = [&](QJsonObject edit) {
            auto error = editSettings(settings.values(), edit);
            return error.isEmpty() ? settings.update(edit) : error;
        };
        QCOMPARE(change({{"language", "de"}}), QString{});
        QCOMPARE(settings.effective()["language"].toString(), QString("de"));
        QCOMPARE(settings.values()["language"].toString(), QString("auto"));
        QCOMPARE(change({{"inherit", QJsonArray{"language"}}}), QString{});
        QCOMPARE(settings.effective()["language"].toString(), QString("he"));
        QCOMPARE(change({{"activeProfile", prose}}), QString{});
        QVERIFY(!change({{"profileScope", code}, {"timer", true}}).isEmpty());
        QCOMPARE(change({{"visualSmoothness", 85}, {"cleanupPrompt", "Hello."}}), QString{});
        QVERIFY(validId(settings.effective()["overlayPreset"].toString()));
        QCOMPARE(settings.values()["overlayPresets"].toArray().size(), 1);
        QCOMPARE(change({{"scale", 135}, {"loadingOverrides", QJsonObject{{"scale", 90}}}}), QString{});
        Settings reloaded(dir.path());
        QCOMPARE(reloaded.load(), QString{});
        QCOMPARE(reloaded.effective(), settings.effective());
        QCOMPARE(reloaded.effective()["scale"].toInt(), 135);
        QCOMPARE(loadingValues(reloaded.effective())["scale"].toInt(), 90);
        QCOMPARE(reloaded.effective()["visualSmoothness"].toInt(), 85);
        QCOMPARE(reloaded.effective()["cleanupPrompt"].toString(), QString("Hello."));
        QCOMPARE(reloaded.values()["overlayPresets"].toArray().size(), 1);
        QCOMPARE(change({{"overlayPreset", "orbit"}}), QString{});
        QVERIFY(settings.effective()["loadingOverrides"].toObject().isEmpty());
        QCOMPARE(settings.effective()["visualSmoothness"].toInt(), 35);
    }
};

QTEST_GUILESS_MAIN(ProfileTest)
#include "profile_test.moc"
