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
        QCOMPARE(change({{"scale", 135}}), QString{});
        Settings reloaded(dir.path());
        QCOMPARE(reloaded.load(), QString{});
        QCOMPARE(reloaded.effective(), settings.effective());
        QCOMPARE(reloaded.effective()["scale"].toInt(), 135);
        QCOMPARE(reloaded.effective()["visualSmoothness"].toInt(), 85);
        QCOMPARE(reloaded.effective()["cleanupPrompt"].toString(), QString("Hello."));
        QCOMPARE(reloaded.values()["overlayPresets"].toArray().size(), 1);
        QCOMPARE(change({{"overlayPreset", "orbit"}}), QString{});
        QCOMPARE(settings.effective()["visualSmoothness"].toInt(), 50);
    }
};

QTEST_GUILESS_MAIN(ProfileTest)
#include "profile_test.moc"
