#include "platform/shortcuts.h"
#include "core/settings.h"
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
    void trigger() {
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
