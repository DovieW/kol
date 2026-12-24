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
        prefs["toggle"] = "F3";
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
        emit platform->key("cancel", true);
        emit platform->key("discard", true);
        QCOMPARE(pressed.count(), 2);
        QCOMPARE(pressed.last().first().toString(), "cancel");
        prefs["shortcutBindings"] = QJsonObject{{"open", QJsonArray{"Esc"}}};
        QVERIFY(!validateShortcuts(prefs).isEmpty());
    }
    void holdAndEscape() {
        auto* platform = new FakeShortcuts;
        Shortcuts s{std::unique_ptr<ShortcutBackend>(platform)};
        auto prefs = defaults();
        prefs["hold"] = "Ctrl+G";
        s.update(prefs);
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
        emit platform->key("cancel", true);
        emit platform->key("cancel", false);
        QCOMPARE(pressed.size(), 1);
        emit platform->key("cancel", true);
        QTRY_COMPARE_WITH_TIMEOUT(pressed.size(), 2, 1500);
        QCOMPARE(pressed.last().first().toString(), "cancel");
        s.recording(false);
        QVERIFY(!platform->escape);
    }
};
QTEST_GUILESS_MAIN(ShortcutTest)
#include "shortcut_test.moc"
