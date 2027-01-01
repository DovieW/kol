// Opt-in only. This test uses the real desktop and clipboard of a disposable
// Windows runner. The target is a second process so Qt must cross Win32's
// clipboard boundary, just as it does when pasting into another application.
#include "core/dictation_queue.h"
#include "core/history.h"
#include "core/settings.h"
#include "desktop/runtime.h"
#include "platform/windows_input.h"
#include "platform/shortcuts.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QImage>
#include <QProcess>
#include <QScopeGuard>
#include <QSemaphore>
#include <QtTest>
#include <thread>
#include <windows.h>

namespace {
// Keep capture and the provider offline. Delivery uses the real queue,
// foreground window, clipboard and keyboard path.
class FixtureProvider final : public kol::Provider {
  public:
    void start(quint64 token, kol::Submission) override {
        QTimer::singleShot(0, this, [this, token] { emit completed(token, {"Kol test 123", {}}); });
    }
};
UINT WINAPI rejectInput(UINT, LPINPUT, int) { return 0; }
constexpr UINT stats = WM_APP + 7;
constexpr UINT delayClipboard = WM_APP + 8;
int readDelay = 0;
constexpr auto sample = L"Kol test 123";
WNDPROC original = nullptr;
int pastes = 0, enters = 0;
bool terminal = false, anonymousReader = false;
LRESULT CALLBACK receive(HWND window, UINT message, WPARAM key, LPARAM data) {
    if (message == stats)
        return pastes + 100 * enters;
    if (message == delayClipboard) {
        readDelay = int(key);
        anonymousReader = data != 0;
        SetWindowTextW(window, L"");
        return 0;
    }
    if (message == WM_KEYDOWN && key == VK_RETURN)
        ++enters;
    if (message == WM_KEYDOWN && key == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) {
        ++pastes;
        if (terminal) {
            // No edit control, UI Automation provider, text range or readback.
            if (readDelay < 0)
                return 0;
            if (readDelay)
                Sleep(DWORD(readDelay));
            if (OpenClipboard(anonymousReader ? nullptr : window)) {
                auto handle = GetClipboardData(CF_UNICODETEXT);
                if (auto* text = static_cast<wchar_t*>(GlobalLock(handle))) {
                    SetWindowTextW(window, text);
                    GlobalUnlock(handle);
                }
                CloseClipboard();
            }
            return 0;
        }
    }
    if (message == WM_DESTROY)
        PostQuitMessage(0);
    return CallWindowProcW(original, window, message, key, data);
}

int runTarget(bool console) {
    terminal = console;
    const auto window = CreateWindowExW(0, console ? L"STATIC" : L"EDIT", L"",
        WS_OVERLAPPEDWINDOW | (console ? 0 : ES_MULTILINE), 20, 20, 480, 200,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window)
        return 2;
    original = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC,
                                                            reinterpret_cast<LONG_PTR>(receive)));
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(window);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}

HWND focusedTarget(qint64 pid) {
    DWORD actual = 0;
    const auto window = GetForegroundWindow();
    if (!window || !GetWindowThreadProcessId(window, &actual) || actual != pid)
        return nullptr;
    return window;
}

QString received(HWND window) {
    wchar_t text[128]{};
    SendMessageW(window, WM_GETTEXT, 128, reinterpret_cast<LPARAM>(text));
    return QString::fromWCharArray(text);
}

class WindowsPaste : public QObject {
    Q_OBJECT
    QProcess target;
    HWND window = nullptr;
  private slots:
    void cleanup() {
        if (window && window == focusedTarget(target.processId()))
            PostMessageW(window, WM_CLOSE, 0, 0);
        if (target.state() != QProcess::NotRunning && !target.waitForFinished(800)) {
            target.kill();
            target.waitForFinished();
        }
        window = nullptr;
    }
    void sendOnce_data() {
        QTest::addColumn<bool>("console");
        QTest::addColumn<bool>("screenshot");
        QTest::addColumn<bool>("held");
        QTest::addRow("editor") << false << false << false;
        QTest::addRow("terminal") << true << false << false;
        QTest::addRow("editor-image") << false << true << false;
        QTest::addRow("terminal-image") << true << true << false;
        QTest::addRow("shortcut-release") << true << false << true;
    }
    void sendOnce() {
        QFETCH(bool, console);
        QFETCH(bool, screenshot);
        QFETCH(bool, held);
        target.start(QCoreApplication::applicationFilePath(), {console ? "--terminal" : "--editor"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        auto* clipboard = QGuiApplication::clipboard();
        QImage picture;
        if (screenshot) {
            picture = QImage(3840, 2160, QImage::Format_RGB32);
            picture.fill(QColor("#235483"));
            picture.setPixelColor(8, 9, QColor("#562838"));
            clipboard->setImage(picture);
        } else {
            clipboard->setText("prior text");
        }
        kol::Insertion insertion;
        insertion.mode("standard", false, true, false);
        insertion.mark(false);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        QVERIFY(focusedTarget(target.processId()) == window);
        QVERIFY(!kol::kolForeground(0, false)); // tray only
        QVERIFY(!kol::kolForeground(GetCurrentProcessId(), true)); // stale library activation
        QVERIFY(kol::kolForeground(target.processId(), false)); // library in front
        if (held) {
            INPUT modifier{};
            modifier.type = INPUT_KEYBOARD;
            modifier.ki.wVk = VK_SHIFT;
            QVERIFY(SendInput(1, &modifier, sizeof(INPUT)) == 1);
            modifier.ki.dwFlags = KEYEVENTF_KEYUP;
            QTimer::singleShot(60, this, [modifier]() mutable { SendInput(1, &modifier, sizeof(INPUT)); });
        }
        insertion.paste(1, QString::fromWCharArray(sample), false);
        if (held)
            QTest::qWait(100);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
        const auto error = finished[0][1].toString();
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(received(window), QString::fromWCharArray(sample), 1000);
        QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(1));
        QTRY_VERIFY_WITH_TIMEOUT(!insertion.status()["clipboardRestorePending"].toBool(), 2400);
        if (screenshot)
            QCOMPARE(clipboard->image().convertToFormat(QImage::Format_RGB32), picture);
        else
            QCOMPARE(clipboard->text(), QString("prior text"));
    }
    void emptyClipboard_data() {
        using Failure = kol::DesktopInput::Failure;
        QTest::addColumn<QStringList>("formats");
        QTest::addColumn<Failure>("expected");
        const QStringList ole{"DataObject", "Ole Private Data"};
        QTest::newRow("empty") << QStringList{} << Failure::NoFailure;
        QTest::newRow("cleared-by-ole") << ole << Failure::NoFailure;
        QTest::newRow("virtual-file") << (ole + QStringList{"FileContents"}) << Failure::NoFailure;
        QTest::newRow("virtual-protected") << (ole + QStringList{"FileContents", "ExcludeClipboardContentFromMonitorProcessing"})
                                            << Failure::ClipboardProtected;
        QTest::newRow("protected") << (ole + QStringList{"ExcludeClipboardContentFromMonitorProcessing"})
                                   << Failure::ClipboardProtected;
    }
    void emptyClipboard() {
        using Failure = kol::DesktopInput::Failure;
        QFETCH(QStringList, formats);
        QFETCH(Failure, expected);
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        const HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                           nullptr, GetModuleHandleW(nullptr), nullptr);
        QVERIFY(owner);
        const auto destroy = qScopeGuard([owner] { DestroyWindow(owner); });
        {
            QVERIFY(OpenClipboard(owner));
            const auto release = qScopeGuard([] { CloseClipboard(); });
            QVERIFY(EmptyClipboard());
            for (const auto& name : formats) {
                const auto id = RegisterClipboardFormatW(name.toStdWString().c_str());
                QVERIFY(id);
                // Advertise owner-only formats without fabricating COM data.
                SetClipboardData(id, nullptr);
                QVERIFY(IsClipboardFormatAvailable(id));
            }
        }
        const auto sequence = GetClipboardSequenceNumber();
        kol::Insertion insertion;
        insertion.mode("standard", false, true, false);
        insertion.mark(false);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        insertion.paste(1, QString::fromWCharArray(sample), false);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
        QCOMPARE(insertion.failure(), expected);
        if (expected == Failure::NoFailure) {
            QTRY_VERIFY_WITH_TIMEOUT(!insertion.status()["clipboardRestorePending"].toBool(), 2400);
            QCOMPARE(received(window), QString::fromWCharArray(sample));
            QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(1));
            if (formats.contains("FileContents"))
                QCOMPARE(QGuiApplication::clipboard()->text(), QString::fromWCharArray(sample));
            else
                QCOMPARE(CountClipboardFormats(), 0);
        } else {
            QCOMPARE(GetClipboardSequenceNumber(), sequence);
            QCOMPARE(GetClipboardOwner(), owner);
            QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(0));
        }
    }
    void openShortcutRaisesExistingLibrary() {
        // Exercise the actual tray/window IPC split on the disposable desktop.
        // A successful registration and a painted frame alone do not prove focus.
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QFile settings(root.filePath("settings.json"));
        QVERIFY(settings.open(QIODevice::WriteOnly));
        const QByteArray config = R"({"onboarded":true,"autoUpdate":false,"autoCatalog":false,
            "startAtLogin":false,"warmSeconds":0,"featureMods":false,"featureBrowser":false,
            "shortcutBindings":{"open":["Ctrl+F3"]}})";
        QCOMPARE(settings.write(config), config.size());
        settings.close();
        QFile mic(root.filePath("microphones.ini"));
        QVERIFY(mic.open(QIODevice::WriteOnly));
        mic.write("[General]\nsetupShown=true\n");
        mic.close();
        kol::Events log(root.path());
        const auto metrics = [&](const QString& name) {
            QList<int> values;
            const auto entries = log.diagnostics()["events"].toArray();
            for (const auto& entry : entries)
                if (entry.toObject()["event"] == name)
                    values.append(entry.toObject()["metric"].toInt());
            return values;
        };
        QProcess tray;
        kol::stripCredentials(tray);
        auto env = tray.processEnvironment();
        env.insert("KOL_HOME", root.path());
        env.insert("QT_QPA_PLATFORM", "windows");
        tray.setProcessEnvironment(env);
        tray.start(kol::sibling("kol-desktop"), {"desktop"});
        QVERIFY(tray.waitForStarted());
        auto close = qScopeGuard([&] {
            tray.kill();
            tray.waitForFinished(3000);
        });
        QTRY_VERIFY_WITH_TIMEOUT(!metrics("WindowForegroundAtFrame").isEmpty(), 15000);
        QCOMPARE(metrics("Shortcuts"), QList<int>{1});
        target.start(QCoreApplication::applicationFilePath(), {"--editor"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        INPUT keys[4]{};
        keys[0].ki.wVk = keys[3].ki.wVk = VK_CONTROL;
        keys[1].ki.wVk = keys[2].ki.wVk = VK_F3;
        for (auto& input : keys)
            input.type = INPUT_KEYBOARD;
        keys[2].ki.dwFlags = keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
        QCOMPARE(SendInput(4, keys, sizeof(INPUT)), UINT(4));
        QTRY_COMPARE_WITH_TIMEOUT(metrics("WindowShortcut").size(), 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(metrics("WindowForegroundAtFrame").size(), 2, 5000);
        QCOMPARE(metrics("WindowForegroundAtFrame").last(), 1);
        QVERIFY(!focusedTarget(target.processId()));
    }
    void delayedHotKey() {
        kol::Shortcuts keys;
        auto prefs = kol::defaults();
        prefs["shortcutBindings"] = QJsonObject{{"open", QJsonArray{"Ctrl+F19"}}};
        prefs["shortcutHoldMs"] = QJsonObject{{"Ctrl+F19", 110}};
        QVERIFY(keys.update(prefs).isEmpty());
        QVERIFY(keys.status()["assigned"].toObject().contains("open"));
        QSignalSpy pressed(&keys, &kol::Shortcuts::pressed);
        const auto key = [](WORD code, bool down) {
            INPUT event{};
            event.type = INPUT_KEYBOARD;
            event.ki.wVk = code;
            event.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
            return SendInput(1, &event, sizeof(INPUT)) == 1;
        };
        const auto release = qScopeGuard([&] {
            key(VK_F19, false);
            key(VK_CONTROL, false);
        });
        QVERIFY(key(VK_CONTROL, true) && key(VK_F19, true));
        QTest::qWait(25);
        QVERIFY(key(VK_CONTROL, false));
        QTest::qWait(150);
        QVERIFY(pressed.isEmpty());
        QVERIFY(key(VK_F19, false));
        QVERIFY(key(VK_CONTROL, true) && key(VK_F19, true));
        QTRY_COMPARE_WITH_TIMEOUT(pressed.size(), 1, 800);
        QCOMPARE(pressed.first()[1].toString(), "Ctrl+F19");
        QTest::qWait(150);
        QCOMPARE(pressed.size(), 1);
    }
    void repeatedF3Delivery() {
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        kol::Shortcuts keys;
        auto prefs = kol::defaults();
        prefs["shortcutBindings"] = QJsonObject{{"start", QJsonArray{"F3"}}, {"stop", QJsonArray{"F3"}}};
        QCOMPARE(keys.update(prefs), QString());
        QSignalSpy pressed(&keys, &kol::Shortcuts::pressed);
        kol::Insertion insertion;
        insertion.mode("standard", false, true, false);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        auto* clipboard = QGuiApplication::clipboard();
        INPUT keysF3[2]{};
        for (auto& input : keysF3) {
            input.type = INPUT_KEYBOARD;
            input.ki.wVk = VK_F3;
        }
        keysF3[1].ki.dwFlags = KEYEVENTF_KEYUP;
        int count = 0;
        for (int delay : {0, 440, 75, 940, 350}) {
            QVERIFY(window == focusedTarget(target.processId()));
            SendMessageW(window, delayClipboard, delay, 0);
            clipboard->setText("previous");
            for (const auto* action : {"start", "stop"}) {
                QCOMPARE(SendInput(2, keysF3, sizeof(INPUT)), UINT(2));
                QTRY_COMPARE_WITH_TIMEOUT(pressed.size(), 1, 1500);
                QCOMPARE(pressed.takeFirst().first().toString(), QString::fromLatin1(action));
                keys.recording(QString::fromLatin1(action) == "start");
            }
            const auto text = QString("Fixture %1").arg(++count);
            insertion.deliver(count, text, false, false, [] { return false; }, {});
            if (delay == 940) {
                // An unrelated reader must not shorten the target's window.
                QTest::qWait(90);
                QCOMPARE(clipboard->text(), text);
            }
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), count, 3200);
            QCOMPARE(finished.last()[1].toString(), QString());
            if (delay == 940) {
                QCOMPARE(insertion.status()["clipboardRead"].toString(), QString("unknown"));
                QVERIFY(insertion.status()["clipboardWaitMs"].toInteger() < 1200);
                QVERIFY(insertion.status()["clipboardRestorePending"].toBool());
            }
            QTRY_VERIFY_WITH_TIMEOUT(!insertion.status()["clipboardRestorePending"].toBool(), 2400);
            QCOMPARE(clipboard->text(), delay == 940 ? text : QString("previous"));
            QCOMPARE(received(window), text);
            QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(count));
            if (insertion.status()["clipboardRead"] == "target")
                QVERIFY(insertion.status()["clipboardWaitMs"].toInteger() >= delay);
            qInfo() << "F3 target delay" << delay << "ms" << insertion.status();
        }
    }
    void anonymousReader_data() {
        QTest::addColumn<bool>("retain");
        QTest::newRow("keep") << true;
        QTest::newRow("restore") << false;
    }
    void anonymousReader() {
        QFETCH(bool, retain);
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        SendMessageW(window, delayClipboard, 0, 1);
        auto* clipboard = QGuiApplication::clipboard();
        clipboard->setText("prior");
        kol::Insertion insertion;
        insertion.mode("standard", false, true, retain);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        QSignalSpy restored(&insertion, &kol::Insertion::deferredRestored);
        const auto deliver = [&](int index, const QString& text) {
            insertion.deliver(index, text, false, false, [] { return false; }, {}, 0, QString::number(index));
        };
        deliver(1, "first");
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 1200);
        QCOMPARE(received(window), QString("first"));
        QCOMPARE(insertion.status()["clipboardRead"].toString(), QString("unknown"));
        QVERIFY(insertion.status()["clipboardOfferPending"].toBool());
        QCOMPARE(insertion.status()["clipboardRestorePending"].toBool(), !retain);
        deliver(2, "cancelled");
        QVERIFY(insertion.busy());
        insertion.cancel();
        deliver(3, "next");
        QVERIFY(insertion.busy());
        QCOMPARE(clipboard->text(), QString("first"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 3200);
        QCOMPARE(received(window), QString("next"));
        QTRY_VERIFY_WITH_TIMEOUT(!insertion.status()["clipboardOfferPending"].toBool(), 2400);
        QCOMPARE(clipboard->text(), QString("next"));
        QCOMPARE(restored.size(), 0);
        deliver(4, "last");
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 3, 1200);
        QCOMPARE(received(window), QString("last"));
        QVERIFY(insertion.status()["clipboardOfferPending"].toBool());
        clipboard->setText("new copy");
        QTRY_VERIFY_WITH_TIMEOUT(!insertion.status()["clipboardOfferPending"].toBool(), 2400);
        QCOMPARE(clipboard->text(), QString("new copy"));
        QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(3));
    }
    void unreadDoesNotBlock() {
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        SendMessageW(window, delayClipboard, WPARAM(-1), 0);
        auto* clipboard = QGuiApplication::clipboard();
        clipboard->setText("preserved");
        kol::Insertion insertion;
        insertion.mode("standard", false);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        insertion.deliver(1, "ignored", false, false, [] { return false; }, {});
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 1200);
        QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(1));
        QCOMPARE(received(window), QString());
        QCOMPARE(finished.first()[1].toString(), QString());
        QCOMPARE(insertion.failure(), kol::DesktopInput::Failure::NoFailure);
        QVERIFY(!insertion.status()["clipboardRestorePending"].toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!insertion.status()["clipboardOfferPending"].toBool(), 2400);
        QCOMPARE(clipboard->text(), QString("ignored"));
    }
    void listenerLocksAfterOffer_data() {
        QTest::addColumn<bool>("send");
        QTest::addColumn<bool>("guard");
        QTest::newRow("paste") << false << false;
        QTest::newRow("timed-send") << true << false;
        QTest::newRow("guarded-send") << true << true;
    }
    void listenerLocksAfterOffer() {
        QFETCH(bool, send);
        QFETCH(bool, guard);
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        auto* clipboard = QGuiApplication::clipboard();
        clipboard->setText("original");
        kol::Insertion insertion;
        insertion.mode("standard", false, guard);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        insertion.deliver(1, "once", send, false, [] { return false; }, {});
        {
            // A listener without a window holds the clipboard during the
            // first dispatch attempt. No key should reach the terminal yet.
            // Hold the lock on a dedicated thread without returning to a
            // window message loop. Release it even if an assertion fails.
            QSemaphore ready, release;
            bool locked = false;
            std::jthread listener([&] {
                locked = OpenClipboard(nullptr) != FALSE;
                ready.release();
                if (locked) {
                    release.acquire();
                    CloseClipboard();
                }
            });
            const auto unlock = qScopeGuard([&] { release.release(); });
            QVERIFY(ready.tryAcquire(1, 1000));
            QVERIFY(locked);
            QTRY_VERIFY_WITH_TIMEOUT(insertion.status()["clipboardBusyRetries"].toInt() >= 2, 350);
            QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(0));
        }
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
        QCOMPARE(received(window), QString("once"));
        QTRY_COMPARE_WITH_TIMEOUT(SendMessageW(window, stats, 0, 0), LRESULT(send ? 101 : 1), 1000);
        QCOMPARE(clipboard->text(), QString("once"));
    }
    void replacedBeforeSend() {
        auto* clipboard = QGuiApplication::clipboard();
        kol::Insertion insertion;
        insertion.mode("standard", false);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        insertion.deliver(1, "stale", false, false, [] { return false; }, {});
        clipboard->setText("new copy");
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 2200);
        QCOMPARE(insertion.failure(), kol::DesktopInput::Failure::ClipboardChanged);
        QCOMPARE(clipboard->text(), QString("new copy"));
    }
    void replacedBeforeRead() {
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        SendMessageW(window, delayClipboard, WPARAM(-1), 0);
        auto* clipboard = QGuiApplication::clipboard();
        clipboard->setText("preserved");
        kol::Insertion insertion;
        insertion.mode("standard", false);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        insertion.deliver(1, "unread", false, false, [] { return false; }, {});
        QTRY_COMPARE_WITH_TIMEOUT(SendMessageW(window, stats, 0, 0), LRESULT(1), 1000);
        clipboard->setText("new copy");
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 2200);
        QCOMPARE(received(window), QString());
        QCOMPARE(clipboard->text(), QString("new copy"));
        QCOMPARE(insertion.failure(), kol::DesktopInput::Failure::NoFailure);
        QCOMPARE(finished.first()[1].toString(), QString());
    }
    void autoSendRead_data() {
        QTest::addColumn<int>("delay");
        QTest::addColumn<bool>("anonymous");
        QTest::addColumn<bool>("replace");
        QTest::addColumn<bool>("guard");
        QTest::addColumn<bool>("probe");
        QTest::newRow("guard-without-probe") << -1 << false << false << true << false;
        QTest::newRow("slow-target") << 600 << false << false << true << true;
        QTest::newRow("no-reader") << -1 << false << false << true << true;
        QTest::newRow("unknown-reader") << 0 << true << false << true << true;
        QTest::newRow("new-copy") << -1 << false << true << true << true;
        QTest::newRow("opt-out") << -1 << false << false << false << true;
    }
    void autoSendRead() {
        QFETCH(int, delay);
        QFETCH(bool, anonymous);
        QFETCH(bool, replace);
        QFETCH(bool, guard);
        QFETCH(bool, probe);
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        SendMessageW(window, delayClipboard, WPARAM(delay), anonymous);
        auto* clipboard = QGuiApplication::clipboard();
        clipboard->setText("prior");
        kol::Insertion insertion;
        insertion.mode("standard", false, guard, true, probe);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        insertion.deliver(1, "sample", true, false, [] { return false; }, {});
        if (replace) {
            QTRY_COMPARE_WITH_TIMEOUT(SendMessageW(window, stats, 0, 0), LRESULT(1), 1000);
            clipboard->setText("new copy");
        }
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
        const bool skipped = guard && (delay < 0 || anonymous);
        QCOMPARE(finished.first()[2].toBool(), skipped);
        if (skipped)
            QCOMPARE(insertion.failure(), kol::DesktopInput::Failure::ClipboardUnread);
        QTRY_COMPARE_WITH_TIMEOUT(SendMessageW(window, stats, 0, 0), LRESULT(skipped ? 1 : 101), 1000);
        QCOMPARE(clipboard->text(), QString(replace ? "new copy" : "sample"));
    }
    void ruleEnterWithoutTextRange() {
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        QGuiApplication::clipboard()->setText("prior");
        kol::Insertion insertion;
        insertion.mode("standard");
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        insertion.deliver(1, "rule test", true, true, [] { return false; }, [] { return true; });
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
        QCOMPARE(finished[0][1].toString(), QString{});
        QCOMPARE(received(window), QString("rule test"));
        // The fixture reports 100 per Enter and one per paste.
        QTRY_COMPARE_WITH_TIMEOUT(SendMessageW(window, stats, 0, 0), LRESULT(101), 1000);
    }
    void recoveryAndUserCopy() {
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        auto* clipboard = QGuiApplication::clipboard();
        clipboard->setText("original");
        kol::Insertion insertion;
        insertion.mode("standard", false);
        QSignalSpy finished(&insertion, &kol::Insertion::finished);
        {
            QVERIFY(OpenClipboard(nullptr));
            const auto release = qScopeGuard([] { CloseClipboard(); });
            insertion.mark(false);
            insertion.paste(1, "must not arrive", false);
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 2000);
            QCOMPARE(insertion.failure(), kol::DesktopInput::Failure::ClipboardBusy);
            QVERIFY(insertion.status()["clipboardBusyRetries"].toInt() >= 2);
        }
        QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(0));
        QCOMPARE(clipboard->text(), QString("original"));
        QVERIFY(window == focusedTarget(target.processId()));
        insertion.mark(false);
        insertion.paste(2, "retry once", false);
        QTRY_COMPARE_WITH_TIMEOUT(received(window), QString("retry once"), 1000);
        clipboard->setText("user copied this");
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 1500);
        QCOMPARE(finished[1][1].toString(), QString{});
        QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(1));
        QCOMPARE(clipboard->text(), QString("user copied this"));
        insertion.mode("standard", true);
        insertion.mark(false);
        insertion.contextValid = [] { return false; };
        insertion.paste(3, "protected", true, true);
        QCOMPARE(insertion.failure(), kol::DesktopInput::Failure::DestinationChanged);
        QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(1));
    }
    void automaticDelivery_data() {
        QTest::addColumn<QString>("scenario");
        for (const auto* name : {"tray", "behind", "foreground", "switch-during-keyup", "blocked"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }
    void automaticDelivery() {
        QFETCH(QString, scenario);
        using Failure = kol::DesktopInput::Failure;
        using State = kol::Dictation::State;
        target.start(QCoreApplication::applicationFilePath(), {"--terminal"});
        QVERIFY(target.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT((window = focusedTarget(target.processId())) != nullptr, 4000);
        auto* clipboard = QGuiApplication::clipboard();
        clipboard->setText("original");
        QTemporaryDir dir;
        kol::History history(dir.path());
        QVERIFY(history.open());
        kol::DictationQueue queue(history, [] { return new FixtureProvider; });
        kol::Insertion insertion(kol::windowsInput(scenario == "blocked" ? &rejectInput : &SendInput));
        insertion.mode("standard", false);
        // Assign the foreground fixture the library role when testing Kol's
        // own window. Behind simulates an out-of-date activation notification.
        qint64 library = scenario == "foreground" ? target.processId() : 0;
        const bool late = scenario == "switch-during-keyup";
        const bool behind = scenario == "behind";
        int attempts = 0;
        connect(&queue, &kol::DictationQueue::insert, &insertion,
                [&](quint64 token, const QString& text, bool send) {
            ++attempts;
            insertion.deliver(token, text, send, queue.front()->automaticEnter(),
                              [&] { return kol::kolForeground(library, behind); }, {});
        });
        connect(&insertion, &kol::Insertion::finished, &queue, &kol::DictationQueue::inserted);
        QSignalSpy capture(&queue, &kol::DictationQueue::beginCapture);
        auto prefs = kol::defaults();
        prefs["plasmaPaste"] = "standard";
        prefs["paste"] = true;
        prefs["cleanup"] = false;
        prefs["minimumDictationMs"] = 0;
        QVERIFY(queue.start(prefs).isEmpty());
        QCOMPARE(capture.count(), 1);
        QVERIFY(queue.stop().isEmpty());
        kol::WaveWriter writer;
        QVERIFY(writer.open(capture.first()[2].toString()));
        QVERIFY(writer.append(QByteArray(8192, 'x')));
        QVERIFY(writer.finish());
        INPUT shift{};
        shift.type = INPUT_KEYBOARD;
        shift.ki.wVk = VK_SHIFT;
        bool held = false;
        auto release = qScopeGuard([&] {
            if (held) {
                shift.ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(1, &shift, sizeof(INPUT));
            }
        });
        if (late) {
            QVERIFY(SendInput(1, &shift, sizeof(INPUT)) == 1);
            held = true;
        }
        queue.captured(capture.first()[0].toULongLong(), 8192, {});
        QTRY_COMPARE_WITH_TIMEOUT(attempts, 1, 1200);
        if (late) {
            QVERIFY(insertion.busy());
            library = target.processId();
            shift.ki.dwFlags = KEYEVENTF_KEYUP;
            QVERIFY(SendInput(1, &shift, sizeof(INPUT)) == 1);
            held = false;
        }
        if (library || scenario == "blocked") {
            QTRY_COMPARE_WITH_TIMEOUT(queue.state(), State::NeedsAttention, 2500);
            QCOMPARE(insertion.failure(), library ? Failure::KolFocused : Failure::InputBlocked);
            QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(0));
            QCOMPARE(clipboard->text(), library ? QString("original") : QString::fromWCharArray(sample));
            if (!library) {
                QVERIFY(queue.resolve(queue.id(), "skip").isEmpty());
                return;
            }
            library = 0;
            QVERIFY(queue.resolve(queue.id(), "retry").isEmpty());
        }
        QTRY_COMPARE_WITH_TIMEOUT(queue.state(), State::Idle, 3000);
        QCOMPARE(attempts, scenario == "foreground" || late ? 2 : 1);
        QCOMPARE(received(window), QString::fromWCharArray(sample));
        QCOMPARE(SendMessageW(window, stats, 0, 0), LRESULT(1));
        QCOMPARE(clipboard->text(), QString::fromWCharArray(sample));
    }
};
} // namespace

int main(int argc, char** argv) {
    if (!qEnvironmentVariableIsSet("KOL_TEST_WINDOWS_DESKTOP"))
        return 2;
    if (argc == 2 && QByteArray(argv[1]) == "--terminal")
        return runTarget(true);
    if (argc == 2 && QByteArray(argv[1]) == "--editor")
        return runTarget(false);
    QGuiApplication app(argc, argv);
    WindowsPaste test;
    return QTest::qExec(&test, argc, argv);
}
#include "windows_paste_test.moc"
