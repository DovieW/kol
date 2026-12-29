#include "core/settings.h"
#include "desktop/overlay.h"
#include "platform/insertion.h"
#include "platform/screen_grab.h"
#include "platform/shortcuts.h"
#include <QApplication>
#include <QClipboard>
#include <QLineEdit>
#include <QMimeData>
#include <QProcess>
#include <QtTest>
#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <iostream>

using namespace kol;
class X11Test final : public QObject {
    Q_OBJECT
  private slots:
    void windowDisappearsBeforeCapture() {
        auto* x = XOpenDisplay(nullptr);
        QVERIFY(x);
        const auto window = XCreateSimpleWindow(x, DefaultRootWindow(x), 0, 0, 200, 200, 0, 0, 0);
        XDestroyWindow(x, window);
        XSync(x, False);
        int replies = 0;
        grabScreen(this, QGuiApplication::primaryScreen(), QByteArray::number(qulonglong(window)),
                   [&](QImage img, QString error) {
                       ++replies;
                       QVERIFY(img.isNull());
                       QVERIFY(!error.isEmpty());
                   });
        QTRY_COMPARE(replies, 1);
        XCloseDisplay(x);
    }
    void globalKeys() {
        QLineEdit editor;
        editor.show();
        editor.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&editor));
        Shortcuts keys;
        keys.update(defaults());
        QCOMPARE(keys.status()["backend"].toString(), "X11");
        QCOMPARE(keys.status()["assigned"].toObject().size(), 2);
        connect(&keys, &Shortcuts::pressed, &keys, [&](const QString& action) {
            if (action == "start")
                keys.recording(true);
        });
        QSignalSpy received(&keys, &Shortcuts::pressed);
        QSignalSpy released(&keys, &Shortcuts::released);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        auto* x = XOpenDisplay(nullptr);
        QVERIFY(x);
        for (const auto symbol : {XK_F3, XK_F4}) {
            const auto code = XKeysymToKeycode(x, symbol);
            QVERIFY(XTestFakeKeyEvent(x, code, True, CurrentTime));
            QVERIFY(XTestFakeKeyEvent(x, code, False, CurrentTime));
        }
        XSync(x, False);
        XCloseDisplay(x);
        QTRY_COMPARE_WITH_TIMEOUT(received.count(), 2, 1000);
        QCOMPARE(released.count(), 2);
        QCOMPARE(received.first()[0].toString(), "start");
        QCOMPARE(received.last()[0].toString(), "send");
        Shortcuts conflict;
        conflict.update(defaults());
        QVERIFY(!conflict.status()["error"].toString().isEmpty());
        QVERIFY(conflict.status()["assigned"].toObject().isEmpty());
    }
    void shortcutReassignment() {
        Shortcuts keys;
        auto prefs = defaults();
        prefs["hold"] = "F7";
        QVERIFY(keys.update(prefs).isEmpty());
        QCOMPARE(keys.status()["assigned"].toObject()["hold"].toString(), "F7");
        prefs["hold"] = "Ctrl+,";
        QVERIFY(keys.update(prefs).contains("not supported"));
        QCOMPARE(keys.status()["assigned"].toObject()["hold"].toString(), "F7");
        Shortcuts other;
        other.update({{"hold", "F8"}});
        prefs["hold"] = "F8";
        QVERIFY(keys.update(prefs).contains("in use"));
        QCOMPARE(keys.status()["assigned"].toObject()["hold"].toString(), "F7");
        QSignalSpy received(&keys, &Shortcuts::pressed);
        auto* x = XOpenDisplay(nullptr);
        QVERIFY(x);
        const auto code = XKeysymToKeycode(x, XK_F7);
        XTestFakeKeyEvent(x, code, True, CurrentTime);
        XTestFakeKeyEvent(x, code, False, CurrentTime);
        XSync(x, False);
        XCloseDisplay(x);
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.first()[0].toString(), "hold");
    }
    void pasteOnRelease() {
        Insertion input;
        input.enable(true);
        Shortcuts keys;
        QSignalSpy result(&input, &Insertion::finished);
        connect(&keys, &Shortcuts::pressed, this, [&](const QString& action) {
            QCOMPARE(action, "pasteLast");
            input.mark();
            input.paste(1, "next", false);
        });
        QProcess editor;
        QByteArray events;
        connect(&editor, &QProcess::readyReadStandardOutput, &editor,
                [&] { events += editor.readAllStandardOutput(); });
        editor.start(QCoreApplication::applicationFilePath(), {"--editor"});
        QTRY_VERIFY_WITH_TIMEOUT(events.contains("READY"), 4000);
        QTest::qWait(500);
        auto* x = XOpenDisplay(nullptr);
        QVERIFY(x);
        const auto key = [&](KeySym sym, bool down) {
            XTestFakeKeyEvent(x, XKeysymToKeycode(x, sym), down, CurrentTime);
            XSync(x, False);
        };
        for (const bool modified : {false, true}) {
            auto prefs = defaults();
            prefs["pasteLast"] = modified ? "Ctrl+Alt+P" : "F7";
            QVERIFY(keys.update(prefs).isEmpty());
            if (modified) {
                key(XK_Control_L, true);
                key(XK_Alt_L, true);
            }
            const auto code = modified ? XK_p : XK_F7;
            events.clear();
            key(code, true);
            QTest::qWait(130);
            QVERIFY(result.isEmpty());
            key(code, false);
            if (modified) {
                QTest::qWait(100);
                QVERIFY(result.isEmpty());
                key(XK_Alt_L, false);
                key(XK_Control_L, false);
            }
            QTRY_COMPARE(result.size(), 1);
            QVERIFY(result.takeFirst()[1].toString().isEmpty());
            QTRY_VERIFY(events.contains("EDIT"));
            QVERIFY(!events.contains("SENT"));
            prefs["paste"] = false;
            QVERIFY(keys.update(prefs).isEmpty());
            QVERIFY(!keys.status()["assigned"].toObject().contains("pasteLast"));
        }
        XCloseDisplay(x);
        editor.terminate();
        QVERIFY(editor.waitForFinished(2000));
    }
    void transcriptReadyBeforeStopKeyRelease() {
        Shortcuts keys;
        auto prefs = defaults();
        prefs["shortcutBindings"] = QJsonObject{{"stop", QJsonArray{"F3", "Esc"}}};
        prefs["shortcutHoldMs"] = QJsonObject{{"F3", 40}, {"Esc", 40}};
        QVERIFY(keys.update(prefs).isEmpty());
        Insertion input;
        input.enable(true);
        input.setShortcutGrabCheck([&] { return keys.keyboardGrabbed(); });
        QSignalSpy result(&input, &Insertion::finished);
        QProcess editor;
        QByteArray events;
        connect(&editor, &QProcess::readyReadStandardOutput, &editor,
                [&] { events += editor.readAllStandardOutput(); });
        editor.start(QCoreApplication::applicationFilePath(), {"--editor"});
        QTRY_VERIFY_WITH_TIMEOUT(events.contains("READY"), 4000);
        QTest::qWait(500);
        auto* x = XOpenDisplay(nullptr);
        QVERIFY(x);
        auto* clipboard = QGuiApplication::clipboard();
        connect(&keys, &Shortcuts::pressed, this, [&](const QString& action) {
            QCOMPARE(action, "stop");
            keys.recording(false);
            input.mark();
            input.paste(1, "fast", true);
        });
        enum Scenario { Release, ReleaseEscape, NewCopy, Timeout, ChangedWindow };
        for (const auto scenario : {Release, ReleaseEscape, NewCopy, Timeout, ChangedWindow}) {
            const auto sym = scenario == ReleaseEscape ? XK_Escape : XK_F3;
            events.clear();
            clipboard->setText("initial");
            keys.recording(true);
            const auto code = XKeysymToKeycode(x, sym);
            QVERIFY(XTestFakeKeyEvent(x, code, true, CurrentTime));
            XSync(x, False);
            QTRY_COMPARE(clipboard->text(), "fast");
            QVERIFY(keys.keyboardGrabbed());
            if (scenario == NewCopy)
                clipboard->setText("newer");
            if (scenario == ChangedWindow) {
                XSetInputFocus(x, DefaultRootWindow(x), RevertToParent, CurrentTime);
                XSync(x, False);
            }
            QTest::qWait(320);
            QVERIFY(events.isEmpty());
            QVERIFY(result.isEmpty());
            if (scenario == Timeout)
                QTRY_COMPARE_WITH_TIMEOUT(result.count(), 1, 4000);
            QVERIFY(XTestFakeKeyEvent(x, code, false, CurrentTime));
            XSync(x, False);
            QTRY_COMPARE(result.count(), 1);
            const bool pasted = scenario == Release || scenario == ReleaseEscape;
            QCOMPARE(result.takeFirst()[1].toString().isEmpty(), pasted);
            QCOMPARE(clipboard->text(), scenario == NewCopy ? "newer" :
                     scenario == ChangedWindow ? "initial" : "fast");
            QTRY_VERIFY(!keys.keyboardGrabbed());
            if (pasted)
                QTRY_COMPARE(events, QByteArray("EDIT\nSENT\n"));
            else
                QVERIFY(events.isEmpty());
        }
        XCloseDisplay(x);
        editor.terminate();
        QVERIFY(editor.waitForFinished(2000));
    }
    void releaseModifierBeforeDeadline() {
        Shortcuts keys;
        auto prefs = defaults();
        prefs["open"] = "Ctrl+F3";
        prefs["shortcutHoldMs"] = QJsonObject{{"Ctrl+F3", 90}};
        QVERIFY(keys.update(prefs).isEmpty());
        QSignalSpy received(&keys, &Shortcuts::pressed);
        auto* x = XOpenDisplay(nullptr);
        QVERIFY(x);
        auto key = [&](KeySym symbol, bool down) {
            QVERIFY(XTestFakeKeyEvent(x, XKeysymToKeycode(x, symbol), down, CurrentTime));
            XSync(x, False);
        };
        key(XK_Control_L, true);
        key(XK_F3, true);
        key(XK_Control_L, false);
        QTest::qWait(155);
        key(XK_F3, false);
        QVERIFY(received.isEmpty());
        key(XK_Control_L, true);
        key(XK_F3, true);
        QTRY_COMPARE_WITH_TIMEOUT(received.count(), 1, 1000);
        key(XK_F3, false);
        key(XK_Control_L, false);
        QCOMPARE(received.last()[0].toString(), "open");
        XCloseDisplay(x);
    }
    void cancelAfterToggle() {
        QLineEdit editor;
        editor.show();
        editor.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&editor));
        Shortcuts keys;
        auto prefs = defaults();
        auto actions = shortcutActions(prefs);
        actions["cancel"] = QJsonArray{"Esc"};
        prefs["shortcutBindings"] = actions;
        prefs["shortcutHoldMs"] = QJsonObject{{"Esc", 80}};
        QVERIFY(keys.update(prefs).isEmpty());
        connect(&keys, &Shortcuts::pressed, &keys, [&](const QString& action) {
            if (action == "start")
                keys.recording(true);
        });
        QSignalSpy received(&keys, &Shortcuts::pressed);
        auto* x = XOpenDisplay(nullptr);
        QVERIFY(x);
        auto press = [&](KeySym symbol, bool down) {
            QVERIFY(XTestFakeKeyEvent(x, XKeysymToKeycode(x, symbol), down, CurrentTime));
            XSync(x, False);
        };
        press(XK_F3, true);
        press(XK_F3, false);
        QTRY_COMPARE_WITH_TIMEOUT(received.count(), 1, 1000);
        press(XK_Escape, true);
        press(XK_Escape, false);
        QTest::qWait(150);
        QCOMPARE(received.count(), 1);
        press(XK_Escape, true);
        QTRY_COMPARE_WITH_TIMEOUT(received.count(), 2, 1500);
        QCOMPARE(received.last()[0].toString(), "cancel");
        press(XK_Escape, false);
        XCloseDisplay(x);
    }
    void paste() {
        Insertion input;
        input.enable(true);
        QSignalSpy inserted(&input, &Insertion::finished);
        QProcess editor;
        QByteArray events;
        connect(&editor, &QProcess::readyReadStandardOutput, &editor,
                [&] { events += editor.readAllStandardOutput(); });
        editor.start(QCoreApplication::applicationFilePath(), {"--editor"});
        QTRY_VERIFY_WITH_TIMEOUT(events.contains("READY"), 4000);
        // The editor reports X focus before AT-SPI delivers its focus event.
        // Drain the independent accessibility bus before marking the test target.
        QTest::qWait(500);
        auto* clipboard = QGuiApplication::clipboard();
        clipboard->setText("retain");
        input.mark();
        Overlay overlay;
        overlay.state(Dictation::State::Recording);
        QVERIFY(QTest::qWaitForWindowExposed(&overlay));
        QVERIFY(!overlay.isActive());
        input.paste(1, "Test טקסט", true);
        QTRY_COMPARE(inserted.count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(events.contains("PASTED"), 2000);
        QCOMPARE(clipboard->text(), "Test טקסט");
        overlay.state(Dictation::State::Idle);
        QVERIFY(inserted.first()[1].toString().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(events.contains("SENT"), 2000);
        auto* special = new QMimeData;
        special->setData("application/x-test", "retain");
        clipboard->setMimeData(special);
        input.mark();
        input.paste(2, "unwanted", false);
        QTRY_COMPARE(inserted.count(), 2);
        QVERIFY(!inserted.last()[1].toString().isEmpty());
        QCOMPARE(clipboard->mimeData()->data("application/x-test"), "retain");
        clipboard->setText("original");
        input.mark();
        input.paste(3, "next", false);
        clipboard->setText("new");
        QTRY_COMPARE(inserted.count(), 3);
        QCOMPARE(clipboard->text(), "new");
        input.mode("standard", false, true, false);
        input.mark();
        input.paste(4, "temporary", false);
        QCOMPARE(clipboard->text(), "temporary");
        QTRY_COMPARE(inserted.count(), 4);
        QCOMPARE(clipboard->text(), "new");
        editor.terminate();
        QVERIFY(editor.waitForFinished(2000));
    }
};
int main(int argc, char** argv) {
    if (!qEnvironmentVariableIsSet("KOL_TEST_X11"))
        return 1;
    QApplication app(argc, argv);
    if (app.arguments().contains("--editor")) {
        QLineEdit field;
        field.setWindowTitle("Kol test editor");
        QObject::connect(&field, &QLineEdit::textChanged, [](const QString& value) {
            if (value == "Test טקסט")
                std::cout << "PASTED" << std::endl;
            else if (value == "recovered")
                std::cout << "RECOVERED" << std::endl;
            else if (value == "12345")
                std::cout << "ORDERED" << std::endl;
            else
                std::cout << "EDIT" << std::endl;
        });
        QObject::connect(&field, &QLineEdit::returnPressed, [] { std::cout << "SENT" << std::endl; });
        field.show();
        field.activateWindow();
        field.setFocus();
        if (!QTest::qWaitForWindowActive(&field, 3000))
            return 1;
        std::cout << "READY" << std::endl;
        return app.exec();
    }
    X11Test test;
    return QTest::qExec(&test, argc, argv);
}
#include "x11_test.moc"
