#include "core/settings.h"
#include "platform/shortcuts.h"
#include <QtTest>
using namespace kol;

class FakeShortcuts final : public ShortcutBackend {
  public:
    Bindings requested;
    int calls = 0;
    bool escape = false;
    bool modifiers = false;
    bool held = true;
    mutable int holdChecks = 0;
    bool stillHeld(const QKeySequence&) const override {
        ++holdChecks;
        return held;
    }
    bool modifiersDown() const override { return modifiers; }
    QString name() const override { return "Fake"; }
    void bind(const Bindings& keys) override {
        requested = keys;
        ++calls;
    }
    void armEscape(bool value) override { escape = value; }
};
class ShortcutTest final : public QObject {
    Q_OBJECT
  private slots:
    void editingDoesNotTriggerActionsOrDiscardSystemGrants() {
        auto* platform = new FakeShortcuts;
        Shortcuts s{std::unique_ptr<ShortcutBackend>(platform)};
        QSignalSpy taken(&s, &Shortcuts::taken), pressed(&s, &Shortcuts::pressed),
            released(&s, &Shortcuts::released);
        s.update(defaults());
        s.setEditing(true);
        emit platform->key("toggle", true);
        QCOMPARE(taken.count(), 1);
        QCOMPARE(taken.first().first().toString(), "toggle");
        s.setEditing(false);
        emit platform->key("toggle", true);
        emit platform->key("toggle", false);
        QVERIFY(pressed.isEmpty() && released.isEmpty());
        emit platform->key("toggle", true);
        emit platform->key("toggle", false);
        QCOMPARE(pressed.count(), 1);
        QCOMPARE(released.count(), 1);
        QCOMPARE(platform->calls, 1);
    }
    void openWithSharedFunctionKey() {
        auto* backend = new FakeShortcuts;
        Shortcuts keys{std::unique_ptr<ShortcutBackend>(backend)};
        auto prefs = defaults();
        prefs["shortcutBindings"] = QJsonObject{{"start", QJsonArray{"F4", "F3"}},
                                                {"send", QJsonArray{"F4"}},
                                                {"ruleStop", QJsonArray{"F3"}},
                                                {"open", QJsonArray{"Ctrl+F3"}}};
        QVERIFY(keys.update(prefs).isEmpty());
        QCOMPARE(backend->requested["open"], QKeySequence("Ctrl+F3"));
        QCOMPARE(backend->requested["start-ruleStop"], QKeySequence("F3"));
        QSignalSpy pressed(&keys, &Shortcuts::pressed);
        for (const bool recording : {false, true, false}) {
            keys.recording(recording);
            emit backend->key("open", true);
            emit backend->key("open", false);
            QCOMPARE(pressed.count(), 1);
            const auto args = pressed.takeFirst();
            QCOMPARE(args.at(0).toString(), "open");
            QCOMPARE(args.at(1).toString(), "Ctrl+F3");
        }
    }
    void escapeModeChangesWithoutRebinding() {
        auto* backend = new FakeShortcuts;
        Shortcuts keys{std::unique_ptr<ShortcutBackend>(backend)};
        QSignalSpy pressed(&keys, &Shortcuts::pressed);
        auto prefs = defaults();
        auto actions = shortcutActions(prefs);
        for (const bool tap : {false, true, false}) {
            actions["cancel"] = tap ? QJsonArray{"Esc"} : QJsonArray{};
            prefs["shortcutBindings"] = actions;
            QVERIFY(keys.update(prefs).isEmpty());
            QCOMPARE(backend->calls, 1);
            QVERIFY(!backend->escape);
            keys.recording(true);
            QCOMPARE(backend->escape, tap);
            emit backend->key("escape", true);
            emit backend->key("escape", false);
            QCOMPARE(pressed.count(), tap ? 1 : 0);
            if (tap)
                QCOMPARE(pressed.takeFirst().first().toString(), "cancel");
            keys.recording(false);
        }
    }
    void toggleEnterWithoutStopping() {
        auto* backend = new FakeShortcuts;
        Shortcuts shortcuts{std::unique_ptr<ShortcutBackend>(backend)};
        auto prefs = defaults();
        prefs["shortcutBindings"] = QJsonObject{{"start", QJsonArray{"F19"}},
                                                {"toggleEnter", QJsonArray{"F19", "F24"}}};
        QVERIFY(shortcuts.update(prefs).isEmpty());
        QSignalSpy pressed(&shortcuts, &Shortcuts::pressed);
        const auto tap = [&](const QString& key) {
            const auto id = backend->requested.key(QKeySequence(key));
            emit backend->key(id, true);
            emit backend->key(id, false);
        };
        tap("F24");
        QVERIFY(pressed.isEmpty());
        shortcuts.recording(true);
        tap("F24");
        tap("F24");
        shortcuts.recording(false);
        shortcuts.loadingEnter("job");
        tap("F19");
        QCOMPARE(pressed.size(), 3);
        for (const auto& args : pressed)
            QCOMPARE(args.first().toString(), "toggleEnter");
        shortcuts.loadingEnter({});
        tap("F19");
        QCOMPARE(pressed.last().first().toString(), "start");
    }
    void reverseRuleShortcut() {
        auto* backend = new FakeShortcuts;
        Shortcuts shortcuts{std::unique_ptr<ShortcutBackend>(backend)};
        auto prefs = defaults();
        prefs["shortcutBindings"] = QJsonObject{{"start", QJsonArray{"F19"}},
                                                {"reverseRule", QJsonArray{"F19", "F24"}}};
        QVERIFY(shortcuts.update(prefs).isEmpty());
        QSignalSpy pressed(&shortcuts, &Shortcuts::pressed);
        const auto paired = backend->requested.key(QKeySequence("F19"));
        emit backend->key(paired, true);
        emit backend->key(paired, false);
        QCOMPARE(pressed.takeFirst()[0].toString(), "ruleStart");
        shortcuts.recording(true);
        emit backend->key(paired, true);
        emit backend->key(paired, false);
        QCOMPARE(pressed.takeFirst()[0].toString(), "reverseRule");
        emit backend->key(backend->requested.key(QKeySequence("F24")), true);
        QCOMPARE(pressed.takeFirst()[0].toString(), "reverseRule");
    }
#ifdef Q_OS_WIN
    void sideKeys() {
        auto prefs = defaults();
        prefs["shortcutBindings"] = QJsonObject{{"hold", QJsonArray{"Left Alt","Right Alt","Right Ctrl","Right Shift","Right Win","Num+7","F24"}}};
        QVERIFY(validateShortcuts(prefs).isEmpty());
        const auto keys = shortcutsFor(prefs);
        QCOMPARE(keys.size(), 7);
        for (const auto& key : keys)
            QVERIFY(platformShortcutSupported(key));
        QCOMPARE(modifierSide(keys["hold"]), "Left Alt");
        auto* backend = new FakeShortcuts;
        Shortcuts shortcuts{std::unique_ptr<ShortcutBackend>(backend)};
        QVERIFY(shortcuts.update(prefs).isEmpty());
        QVERIFY(shortcuts.status()["requested"].toObject().toVariantMap().values().contains(QStringLiteral("Right Alt")));
    }
#endif
    void ruleShortcut() {
        auto* backend = new FakeShortcuts;
        Shortcuts shortcuts{std::unique_ptr<ShortcutBackend>(backend)};
        auto prefs = defaults();
        auto actions = shortcutActions(prefs);
        QVERIFY(actions["ruleStop"].toArray().isEmpty());
        actions["start"] = QJsonArray{"F3", "F9"};
        actions["ruleStop"] = QJsonArray{"F9"};
        prefs["shortcutBindings"] = actions;
        QVERIFY(validate(prefs).isEmpty());
        QVERIFY(shortcuts.update(prefs).isEmpty());
        QSignalSpy pressed(&shortcuts, &Shortcuts::pressed);
        const auto id = backend->requested.key(QKeySequence("F9"));
        emit backend->key(id, true);
        emit backend->key(id, false);
        QCOMPARE(pressed.takeFirst().first().toString(), "ruleStart");
        shortcuts.recording(true);
        emit backend->key(id, true);
        emit backend->key(id, false);
        QCOMPARE(pressed.first().at(1).toString(), "F9");
        QCOMPARE(pressed.takeFirst().first().toString(), "ruleStop");
    }
    void separateStartStopAndSend() {
        auto* platform = new FakeShortcuts;
        Shortcuts hotkeys{std::unique_ptr<ShortcutBackend>(platform)};
        QSignalSpy pressed(&hotkeys, &Shortcuts::pressed), released(&hotkeys, &Shortcuts::released);
        auto prefs = defaults();
        auto bindings = shortcutActions(prefs);
        QCOMPARE(bindings["start"], bindings["stop"]);
        bindings["start"] = QJsonArray{"F3", "Ctrl+K", "F6"};
        bindings["stop"] = QJsonArray{"Ctrl+K", "F5"};
        bindings["send"] = QJsonArray{"F3", "F4"};
        bindings["quick"] = QJsonArray{"F7"};
        bindings["cancel"] = QJsonArray{"F7"};
        bindings["hold"] = QJsonArray{"F8", "F9"};
        prefs["shortcutBindings"] = bindings;
        QVERIFY(validate(prefs).isEmpty());
        QVERIFY(hotkeys.update(prefs).isEmpty());
        QCOMPARE(platform->requested.size(), 8);
        auto key = [&](const QString& shortcut, bool down) {
            const auto id = platform->requested.key(QKeySequence(shortcut));
            QVERIFY(!id.isEmpty());
            emit platform->key(id, down);
        };
        key("F4", true);
        key("F4", false);
        QVERIFY(pressed.isEmpty());
        key("F3", true);
        QCOMPARE(pressed.last().first().toString(), "start");
        hotkeys.recording(true);
        key("F3", true);
        key("F3", false);
        QCOMPARE(pressed.size(), 1);
        QCOMPARE(released.last().first().toString(), "start");
        key("F3", true);
        key("F3", false);
        QCOMPARE(pressed.last().first().toString(), "send");
        key("Ctrl+K", true);
        key("Ctrl+K", false);
        QCOMPARE(pressed.last().first().toString(), "stop");
        key("F7", true);
        key("F7", false);
        QCOMPARE(pressed.last().first().toString(), "cancel");
        hotkeys.recording(false);
        key("F7", true);
        key("F7", false);
        QCOMPARE(pressed.last().first().toString(), "quick");
        key("F9", true);
        hotkeys.recording(true);
        key("F9", false);
        QCOMPARE(released.last().first().toString(), "hold");
        bindings["stop"] = QJsonArray{"F3"};
        prefs["shortcutBindings"] = bindings;
        QVERIFY(!validate(prefs).isEmpty());
        QVERIFY(!hotkeys.update(prefs).isEmpty());
        QCOMPARE(platform->calls, 1);
        for (auto action : {"unknown", "open", "start"}) {
            prefs["shortcutBindings"] =
                QJsonObject{{action, QJsonArray{"F3"}}, {"hold", QJsonArray{"F3"}}};
            QVERIFY(!validate(prefs).isEmpty());
        }
    }
    void trigger() {
        for (const auto* key : {"Tab", "Backspace", "Del", "Home", "End", "Right", "Left", "Up", "Down",
                                "PgUp", "PgDown", "Return"}) {
            const auto sequence =
                QKeySequence::fromString(QString("Alt+") + key, QKeySequence::PortableText);
            QVERIFY2(platformShortcutSupported(sequence), key);
        }
        QCOMPARE(portalTrigger(QKeySequence("Ctrl+PgUp")), "CTRL+Page_Up");
        QCOMPARE(portalTrigger(QKeySequence("Alt+Del")), "ALT+Delete");
        QCOMPARE(portalTrigger(QKeySequence("F3")), "F3");
        QCOMPARE(portalTrigger(QKeySequence("Alt+Shift+F3")), "ALT+SHIFT+F3");
        QCOMPARE(portalTrigger(QKeySequence("Ctrl+Shift+Space")), "CTRL+SHIFT+space");
        QCOMPARE(portalTrigger(QKeySequence("Meta+G")), "LOGO+g");
    }
    void kdeReassign() {
        auto* platform = new FakeShortcuts;
        Shortcuts s{std::unique_ptr<ShortcutBackend>(platform)};
        QSignalSpy pressed(&s, &Shortcuts::pressed);
        s.update(defaults());
        QCOMPARE(platform->requested.size(), 2);
        emit platform->assignment({{"send", "F4"}}, "Unassigned");
        QVERIFY(!s.status()["assigned"].toObject().contains("toggle"));
        emit platform->key("toggle", true);
        emit platform->key("toggle", true);
        QCOMPARE(pressed.size(), 1);
        emit platform->key("toggle", false);
        emit platform->assignment({{"toggle", "F5"}, {"send", "F4"}}, {});
        QCOMPARE(s.status()["assigned"].toObject()["toggle"].toString(), "F5");
        emit platform->key("toggle", true);
        emit platform->key("unrequested", true);
        QCOMPARE(pressed.size(), 2);
        auto prefs = defaults();
        prefs["theme"] = "light";
        s.update(prefs);
        QCOMPARE(platform->calls, 1);
        prefs["toggle"] = "";
        s.update(prefs);
        emit platform->key("toggle", true);
        QCOMPARE(pressed.size(), 2);
        QCOMPARE(platform->calls, 2);
    }
    void pasteWaitsForRelease() {
        auto* platform = new FakeShortcuts;
        Shortcuts keys{std::unique_ptr<ShortcutBackend>(platform)};
        auto prefs = defaults();
        prefs["pasteLast"] = "Ctrl+Alt+P";
        QVERIFY(keys.update(prefs).isEmpty());
        QSignalSpy pressed(&keys, &Shortcuts::pressed), released(&keys, &Shortcuts::released);
        platform->modifiers = true;
        emit platform->key("pasteLast", true);
        QTest::qWait(35);
        QVERIFY(pressed.isEmpty());
        emit platform->key("pasteLast", false);
        QTest::qWait(60);
        QVERIFY(pressed.isEmpty() && released.isEmpty());
        platform->modifiers = false;
        QTRY_COMPARE(pressed.size(), 1);
        QCOMPARE(pressed.first().first().toString(), "pasteLast");
        QCOMPARE(pressed.first().at(1).toString(), "Ctrl+Alt+P");
        QCOMPARE(released.size(), 1);
        emit platform->key("pasteLast", true);
        emit platform->key("pasteLast", false);
        keys.setEditing(true);
        QTest::qWait(40);
        QCOMPARE(pressed.size(), 1);
        prefs["paste"] = false;
        QVERIFY(keys.update(prefs).isEmpty());
        QVERIFY(!platform->requested.contains("pasteLast"));
        keys.setEditing(false);
        emit platform->key("pasteLast", true);
        emit platform->key("pasteLast", false);
        QTest::qWait(40);
        QCOMPARE(pressed.size(), 1);
    }
    void pickerOnlyBorrowsEscape() {
        auto* platform = new FakeShortcuts;
        Shortcuts keys{std::unique_ptr<ShortcutBackend>(platform)};
        auto prefs = defaults();
        auto actions = shortcutActions(prefs);
        actions["cancel"] = QJsonArray{"Esc"};
        prefs["shortcutBindings"] = actions;
        QVERIFY(keys.update(prefs).isEmpty());
        QSignalSpy pressed(&keys, &Shortcuts::pressed);
        keys.recording(true);
        QVERIFY(platform->escape);
        keys.recording(true, false);
        QVERIFY(!platform->escape);
        emit platform->key("toggle", true);
        emit platform->key("toggle", false);
        QCOMPARE(pressed.size(), 1);
        QCOMPARE(pressed.first().first().toString(), "stop");
        keys.recording(true);
        QVERIFY(platform->escape);
        keys.recording(false);
        emit platform->key("toggle", true);
        QCOMPARE(pressed.last().first().toString(), "start");
    }
    void escapeBindings() {
        auto* platform = new FakeShortcuts;
        Shortcuts keys{std::unique_ptr<ShortcutBackend>(platform)};
        QSignalSpy pressed(&keys, &Shortcuts::pressed);
        auto prefs = defaults();
        prefs["shortcutBindings"] = QJsonObject{{"cancel", QJsonArray{"Esc", "Ctrl+Esc"}}};
        QCOMPARE(keys.update(prefs), QString{});
        QCOMPARE(platform->requested.size(), 1);
        QCOMPARE(platform->requested["discard"], QKeySequence("Ctrl+Esc"));
        keys.recording(true);
        emit platform->key("escape", true);
        emit platform->key("discard", true);
        QCOMPARE(pressed.count(), 2);
        QCOMPARE(pressed.last().first().toString(), "cancel");
        keys.recording(false);
        prefs["shortcutBindings"] = QJsonObject{{"stop", QJsonArray{"Esc"}}};
        QVERIFY(keys.update(prefs).isEmpty());
        keys.recording(true);
        emit platform->key("escape", true);
        QCOMPARE(pressed.last().first().toString(), "stop");
        QCOMPARE(pressed.last()[1].toString(), "Esc");
        prefs["shortcutBindings"] = QJsonObject{{"open", QJsonArray{"Esc"}}};
        QVERIFY(!validateShortcuts(prefs).isEmpty());
    }
    void escapeDisabledByDefault() {
        auto* backend = new FakeShortcuts;
        Shortcuts keys{std::unique_ptr<ShortcutBackend>(backend)};
        QSignalSpy pressed(&keys, &Shortcuts::pressed);
        QVERIFY(keys.update(defaults()).isEmpty());
        keys.recording(true);
        QVERIFY(!backend->escape);
        emit backend->key("escape", true);
        QTest::qWait(650);
        emit backend->key("escape", false);
        QVERIFY(pressed.isEmpty());
    }
    void holdTimesValidate() {
        auto prefs = defaults();
        for (const QJsonValue& value : QJsonArray{-1, 0.5, 60001, "100", true, QJsonValue::Null}) {
            prefs["shortcutHoldMs"] = QJsonObject{{"F3", value}};
            QVERIFY(!validateShortcuts(prefs).isEmpty());
        }
        prefs["shortcutHoldMs"] = QJsonObject{{"Esc", 50}};
        QVERIFY(!validateShortcuts(prefs).isEmpty());
        prefs["shortcutHoldMs"] = QJsonObject{{"F3", 0}, {"F4", 60000}};
        QVERIFY(validateShortcuts(prefs).isEmpty());
    }
    void perKeyHold() {
        auto* backend = new FakeShortcuts;
        Shortcuts keys{std::unique_ptr<ShortcutBackend>(backend)};
        auto prefs = defaults();
        prefs["shortcutBindings"] = QJsonObject{{"start", QJsonArray{"F3", "F4"}},
                                                {"stop", QJsonArray{"F3"}}, {"open", QJsonArray{"Ctrl+F3"}}};
        prefs["shortcutHoldMs"] = QJsonObject{{"F3", 55}, {"Ctrl+F3", 80}};
        QVERIFY(keys.update(prefs).isEmpty());
        QSignalSpy pressed(&keys, &Shortcuts::pressed), released(&keys, &Shortcuts::released);
        emit backend->key("toggle", true);
        emit backend->key("toggle", false);
        QTest::qWait(90);
        QVERIFY(pressed.isEmpty() && released.isEmpty());
        emit backend->key("open", true);
        emit backend->key("start", true);
        emit backend->key("start", false);
        QCOMPARE(pressed.count(), 1);
        QCOMPARE(pressed.takeFirst().at(1).toString(), "F4");
        QTRY_COMPARE_WITH_TIMEOUT(pressed.size(), 1, 400);
        QCOMPARE(pressed.takeFirst().at(0).toString(), "open");
        emit backend->key("open", false);
        for (const bool recording : {false, true}) {
            keys.recording(recording);
            emit backend->key("toggle", true);
            emit backend->key("toggle", true);
            QVERIFY(pressed.isEmpty());
            QTRY_COMPARE_WITH_TIMEOUT(pressed.size(), 1, 400);
            emit backend->key("toggle", true);
            emit backend->key("toggle", false);
            QCOMPARE(pressed.count(), 1);
            QCOMPARE(pressed.takeFirst().at(0).toString(), recording ? "stop" : "start");
        }
        prefs["shortcutHoldMs"] = QJsonObject{};
        QVERIFY(keys.update(prefs).isEmpty());
        QCOMPARE(backend->calls, 1);
        emit backend->key("toggle", true);
        QCOMPARE(pressed.count(), 1);
    }
    void pendingHoldCannotFireAfterActionChanges() {
        auto* backend = new FakeShortcuts;
        Shortcuts keys{std::unique_ptr<ShortcutBackend>(backend)};
        auto prefs = defaults();
        prefs["shortcutBindings"] = QJsonObject{{"open", QJsonArray{"Ctrl+F3"}}};
        prefs["shortcutHoldMs"] = QJsonObject{{"Ctrl+F3", 35}};
        QVERIFY(keys.update(prefs).isEmpty());
        QSignalSpy pressed(&keys, &Shortcuts::pressed);
        // Keep the chord physically down past its deadline in each case.
        auto canceled = [&] {
            QTest::qWait(70);
            emit backend->key("open", false);
            return pressed.isEmpty();
        };
        emit backend->key("open", true);
        keys.recording(true);
        QVERIFY(canceled());
        keys.recording(false);
        emit backend->key("open", true);
        keys.setEditing(true);
        keys.setEditing(false);
        QVERIFY(canceled());
        emit backend->key("open", true);
        prefs["shortcutHoldMs"] = QJsonObject{};
        QVERIFY(keys.update(prefs).isEmpty());
        QVERIFY(canceled());
        emit backend->key("open", true);
        QCOMPARE(pressed.size(), 1);
    }
    void pendingHoldsCancelSafely() {
        auto* backend = new FakeShortcuts;
        Shortcuts keys{std::unique_ptr<ShortcutBackend>(backend)};
        auto prefs = defaults();
        prefs["hold"] = "Ctrl+G";
        prefs["pasteLast"] = "Ctrl+J";
        prefs["shortcutHoldMs"] = QJsonObject{{"Ctrl+G", 40}, {"Ctrl+J", 40}};
        QVERIFY(keys.update(prefs).isEmpty());
        QSignalSpy pressed(&keys, &Shortcuts::pressed), released(&keys, &Shortcuts::released),
            interrupted(&keys, &Shortcuts::interrupted);
        emit backend->key("hold", true);
        emit backend->lost();
        emit backend->key("hold", true);
        keys.setEditing(true);
        keys.setEditing(false);
        emit backend->key("hold", false);
        emit backend->key("hold", true);
        keys.recording(true);
        keys.recording(false);
        emit backend->key("hold", false);
        emit backend->key("pasteLast", true);
        emit backend->key("pasteLast", false);
        backend->held = false;
        emit backend->key("hold", true);
        QTest::qWait(100);
        emit backend->key("hold", false);
        QVERIFY(pressed.isEmpty() && released.isEmpty() && interrupted.isEmpty());
        backend->held = true;
        emit backend->key("hold", true);
        QTRY_COMPARE_WITH_TIMEOUT(pressed.size(), 1, 400);
        keys.recording(true);
        emit backend->key("hold", false);
        QCOMPARE(released.last().first().toString(), "hold");
        keys.recording(false);
        const int beforePaste = backend->holdChecks;
        emit backend->key("pasteLast", true);
        // Wait for the hold timer to run before simulating release on a busy runner.
        QTRY_VERIFY(backend->holdChecks > beforePaste);
        QCOMPARE(pressed.count(), 1);
        emit backend->key("pasteLast", false);
        QTRY_COMPARE_WITH_TIMEOUT(pressed.size(), 2, 400);
        QCOMPARE(pressed.last().first().toString(), "pasteLast");
    }
    void holdAndEscape() {
        auto* platform = new FakeShortcuts;
        Shortcuts s{std::unique_ptr<ShortcutBackend>(platform)};
        auto prefs = defaults();
        prefs["shortcutBindings"] = QJsonObject{{"hold", QJsonArray{"Ctrl+G"}}, {"cancel", QJsonArray{"Esc"}}};
        prefs["shortcutHoldMs"] = QJsonObject{{"Esc", 65}};
        QVERIFY(s.update(prefs).isEmpty());
        QSignalSpy interrupted(&s, &Shortcuts::interrupted);
        QSignalSpy released(&s, &Shortcuts::released);
        QSignalSpy pressed(&s, &Shortcuts::pressed);
        emit platform->key("hold", true);
        emit platform->lost();
        QCOMPARE(interrupted.size(), 1);
        emit platform->key("hold", false);
        QVERIFY(released.isEmpty());
        s.recording(true);
        QVERIFY(platform->escape);
        emit platform->key("escape", true);
        emit platform->key("escape", false);
        QCOMPARE(pressed.size(), 1);
        emit platform->key("escape", true);
        QTRY_COMPARE_WITH_TIMEOUT(pressed.size(), 2, 1500);
        QCOMPARE(pressed.last().first().toString(), "cancel");
        s.recording(false);
        QVERIFY(!platform->escape);
    }
};
QTEST_GUILESS_MAIN(ShortcutTest)
#include "shortcut_test.moc"
