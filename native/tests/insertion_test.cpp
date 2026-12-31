#include "platform/insertion.h"
#include <QtTest>

using namespace kol;
class TestInput final : public DesktopInput {
  public:
    int field = 0;
    std::function<bool()> spacingCheck() const override {
        return [this, before = field] { return field == before; };
    }
    bool allowFocused = false;
    int focused = 0;
    bool pasteFocused(const QString& text) override {
        if (!allowFocused) return false;
        ++focused;
        value = text;
        return true;
    }
    Failure reason = Failure::Unknown;
    Failure failure() const override { return reason; }
    bool target = true;
    int enters = 0;
    bool enabled = false, restore = false;
    void enable(bool active, bool keyboard) override {
        enabled = active;
        restore = keyboard;
    }
    bool copied = false;
    bool simplePaste(const QString& text, bool only, bool protectFocus) override {
        copied = only || (protectFocus && !target);
        value = text;
        emit pasted(true, {});
        return true;
    }
    QString value;
    void mark() override { target = true; }
    bool sameTarget() const override { return target; }
    bool verifyRequested = false;
    void paste(const QString& text, bool verify) override {
        value = text;
        verifyRequested = verify;
    }
    bool enter() override {
        ++enters;
        return true;
    }
    void cancel() override {}
    QJsonObject status() const override { return {}; }
};
class InsertionTest final : public QObject {
    Q_OBJECT
  private slots:
    void autoSendDefaultsToTimedPaste() {
        auto* editor = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(editor)};
        input.mode("standard");
        QVERIFY(editor->checkClipboardAvailability);
        input.paste(1, "hello", true);
        QVERIFY(!editor->waitForClipboardRead);
        QVERIFY(editor->keepTranscriptOnClipboard);
        emit editor->pasted(true, {});
        QCOMPARE(editor->enters, 1);
    }
    void autoSendReadPolicy() {
        auto* editor = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(editor)};
        QSignalSpy done(&input, &Insertion::finished);
        input.mode("standard", false, true, true, false);
        QVERIFY(!editor->checkClipboardAvailability);
        input.paste(1, "hello", true);
        QVERIFY(editor->keepTranscriptOnClipboard);
        QVERIFY(editor->waitForClipboardRead);
        QVERIFY(!editor->verifyRequested);
        editor->reason = DesktopInput::Failure::ClipboardUnread;
        emit editor->pasted(false, {});
        QCOMPARE(editor->enters, 0);
        QCOMPARE(input.failure(), DesktopInput::Failure::ClipboardUnread);
        QCOMPARE(done.size(), 1);
        QVERIFY(done.first()[1].toString().contains("Enter skipped"));
        QVERIFY(done.first()[2].toBool());
        QVERIFY(!input.busy());

        editor->reason = DesktopInput::Failure::NoFailure;
        input.mode("standard", false, false, false);
        QVERIFY(!editor->keepTranscriptOnClipboard);
        input.paste(2, "compatibility", true);
        QVERIFY(!editor->waitForClipboardRead);
        emit editor->pasted(true, {});
        QCOMPARE(editor->enters, 1);
        input.mode("standard", true);
        input.paste(3, "protected", true);
        QVERIFY(editor->keepTranscriptOnClipboard);
        QVERIFY(editor->verifyRequested);
        QVERIFY(!editor->waitForClipboardRead);
        emit editor->pasted(false, {});
        QCOMPARE(editor->enters, 1);
    }
    void continuationSpacing() {
        auto* editor = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(editor)};
        input.mode("simple");
        auto deliver = [&](QString value, bool send = false, int seconds = 120) {
            input.deliver(1, value, send, false, {}, {}, seconds);
            return editor->value;
        };
        QCOMPARE(deliver("One"), "One");
        QCOMPARE(deliver("two"), " two");
        QCOMPARE(deliver(", three"), ", three");
        QCOMPARE(deliver(" four"), " four");
        ++editor->field;
        QCOMPARE(deliver("Five"), "Five");
        QCOMPARE(deliver("six", true), " six");
        QCOMPARE(deliver("Seven "), "Seven ");
        QCOMPARE(deliver("eight"), "eight");
        QCOMPARE(deliver("nine", false, 0), "nine");
        QCOMPARE(deliver("ten"), "ten");
        input.mode("copy");
        QCOMPARE(deliver("eleven"), "eleven");
    }
    void spacingStartsOnCompletionAndResetsAfterFailure() {
        auto* editor = new TestInput;
        editor->allowFocused = true;
        Insertion input{std::unique_ptr<DesktopInput>(editor)};
        input.mode("standard");
        auto start = [&](int token) {
            input.deliver(token, "word", false, false, {}, {}, 1);
            return editor->value;
        };
        QCOMPARE(start(1), "word");
        QTest::qWait(1050);
        emit editor->pasted(true, {});
        QCOMPARE(start(2), " word");
        emit editor->pasted(false, "Busy");
        QCOMPARE(start(3), "word");
        emit editor->pasted(true, {});
        QTest::qWait(1050);
        QCOMPARE(start(4), "word");
        emit editor->pasted(true, {});
    }
    void currentCursorWithoutAccessibleElement() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        platform->allowFocused = true;
        QSignalSpy done(&input, &Insertion::finished);
        for (bool protect : {false, true}) {
            input.mode("standard", protect);
            input.mark(false);
            platform->target = false;
            input.paste(1, "two\nlines", false, false);
            if (!protect) {
                QCOMPARE(platform->focused, 1);
                QCOMPARE(platform->value, "two\nlines");
                emit platform->pasted(true, {});
                QVERIFY(done.last()[1].toString().isEmpty());
            } else {
                QCOMPARE(input.failure(), DesktopInput::Failure::DestinationChanged);
                QCOMPARE(platform->focused, 1);
            }
            QCOMPARE(platform->enters, 0);
            QVERIFY(!input.busy());
        }
    }
    void automaticDelivery() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        input.mode("standard");
        platform->allowFocused = true;
        QSignalSpy done(&input, &Insertion::finished);
        QSignalSpy skipped(&input, &Insertion::automaticEnterSkipped);
        input.deliver(1, "first", false, false, [] { return true; }, {});
        QCOMPARE(input.failure(), DesktopInput::Failure::KolFocused);
        QCOMPARE(platform->focused, 0);
        QCOMPARE(done.count(), 1);
        QVERIFY(!input.busy());
        input.deliver(2, "second", true, true, [] { return false; }, [] { return false; });
        QCOMPARE(skipped.count(), 1);
        QCOMPARE(input.status()["targetCheck"].toString(), "context");
        QCOMPARE(platform->focused, 1);
        emit platform->pasted(true, {});
        QCOMPARE(platform->enters, 0);
        QVERIFY(done.last()[1].toString().isEmpty());
        input.mode("standard", true);
        input.deliver(3, "third", false, false, [] { return false; }, [] { return false; });
        QCOMPARE(input.failure(), DesktopInput::Failure::DestinationChanged);
        QCOMPARE(platform->focused, 1);
        QCOMPARE(done.count(), 3);
    }
    void failedSendCheckCanOnlyFallBackBeforeDispatch() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        input.mode("standard", false);
        platform->allowFocused = true;
        QSignalSpy done(&input, &Insertion::finished);
        QSignalSpy skipped(&input, &Insertion::automaticEnterSkipped);
        input.deliver(1, "draft", true, false, {}, {});
        emit platform->milestone("clipboard");
        platform->reason = DesktopInput::Failure::DestinationChanged;
        emit platform->pasted(false, "Cannot verify field");
        QCOMPARE(skipped.size(), 1);
        QCOMPARE(platform->focused, 1);
        QCOMPARE(done.size(), 0);
        emit platform->pasted(true, {});
        QCOMPARE(done.size(), 1);
        QCOMPARE(platform->enters, 0);
        input.deliver(2, "already dispatched", true, true, {}, [] { return true; });
        emit platform->milestone("dispatch");
        emit platform->pasted(false, "Cannot verify field");
        QCOMPARE(platform->focused, 1);
        QCOMPARE(done.size(), 2);
        input.mode("standard", true);
        input.deliver(3, "protected", true, false, {}, {});
        emit platform->pasted(false, "Cannot verify field");
        QCOMPARE(platform->focused, 1);
        QCOMPARE(done.size(), 3);
    }
    void ordinaryPasteWithoutAccessibleField() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        QSignalSpy done(&input, &Insertion::finished);
        platform->allowFocused = true;
        platform->target = false;
        input.mode("standard");
        input.paste(1, "terminal", false);
        QCOMPARE(platform->focused, 1);
        emit platform->pasted(false, "Paste was blocked by Windows.");
        QVERIFY(!done.last()[1].toString().isEmpty());
        input.paste(2, "send", true, true);
        QCOMPARE(platform->focused, 2);
        emit platform->pasted(true, {});
        input.mode("standard", true);
        input.paste(3, "protected", false);
        QCOMPARE(platform->focused, 2);
        QCOMPARE(platform->enters, 0);
        QCOMPARE(done.size(), 3);
        platform->target = true;
        input.paste(4, "editor", false);
        QCOMPARE(platform->value, "editor");
        QCOMPARE(platform->focused, 2);
    }
    void revokeStopsPendingAndFutureDelivery() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        QSignalSpy done(&input, &Insertion::finished);
        input.mode("standard");
        input.enable(true);
        input.paste(1, "in flight", true);
        QVERIFY(input.busy());
        input.revoke();
        QVERIFY(!input.busy());
        QCOMPARE(done.size(), 1);
        QVERIFY(!done.last()[1].toString().isEmpty());
        emit platform->pasted(true, {});
        QCOMPARE(platform->enters, 0);
        QCOMPARE(done.size(), 1);
        for (const auto* mode : {"simple", "standard"}) {
            input.mode(mode);
            input.enable(true, true);
            QVERIFY(!platform->enabled && !platform->restore);
            input.paste(2, "blocked", true);
            QCOMPARE(platform->value, "in flight");
            QVERIFY(!input.retryEnter());
            QVERIFY(!done.last()[1].toString().isEmpty());
        }
        input.mode("copy");
        input.enable(true, true);
        QVERIFY(platform->enabled && !platform->restore);
        input.paste(3, "explicit copy", true);
        QVERIFY(platform->copied);
        QCOMPARE(platform->enters, 0);
        input.mode("simple");
        input.enable(true, false);
        QVERIFY(platform->enabled && platform->restore);
        input.paste(4, "approved", true);
        QCOMPARE(platform->enters, 1);
    }
    void simplePasteFollowsFocusByDefault() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        input.mode("simple");
        input.mark();
        platform->target = false;
        input.contextValid = [] { return false; };
        input.paste(1, "changed window", false);
        QVERIFY(!platform->copied);
        QCOMPARE(platform->value, "changed window");
        QCOMPARE(platform->enters, 0);
        input.paste(2, "changed tab", true);
        QVERIFY(!platform->copied);
        QCOMPARE(platform->value, "changed tab");
        QCOMPARE(platform->enters, 1);
    }
    void simpleSendRequiresStableTarget() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        QSignalSpy done(&input, &Insertion::finished);
        input.mode("simple", true);
        input.mark();
        input.paste(1, "terminal", false);
        QCOMPARE(platform->enters, 0);
        input.mark();
        input.paste(5, "terminal", true);
        QCOMPARE(platform->enters, 1);
        QCOMPARE(platform->value, "terminal");
        QVERIFY(!platform->copied);
        input.mark();
        input.contextValid = [] { return false; };
        input.paste(2, "changed tab", true);
        QVERIFY(platform->copied);
        input.mark();
        platform->target = false;
        input.paste(3, "changed window", true);
        QVERIFY(platform->copied);
        input.mode("copy");
        input.mark();
        input.paste(4, "manual", true);
        QVERIFY(platform->copied);
        QCOMPARE(platform->enters, 1);
        QCOMPARE(done.size(), 5);
    }
    void ruleEnterKeepsDestinationGuardWithoutReadback() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        input.mode("standard", false);
        for (bool same : {true, false}) {
            input.mark();
            input.deliver(1, "terminal", true, true, {}, [] { return true; });
            QVERIFY(!platform->verifyRequested);
            platform->target = same;
            emit platform->pasted(true, {});
            QCOMPARE(platform->enters, 1);
        }
    }
    void enterRetryNeedsOriginalFieldAndNeverRepastes() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        input.mode("standard", false);
        input.deliver(1, "terminal", true, true, {}, [] { return true; });
        emit platform->pasted(false, {});
        platform->value.clear();
        platform->target = false;
        QVERIFY(!input.retryEnter());
        QCOMPARE(platform->enters, 0);
        platform->target = true;
        QVERIFY(input.retryEnter());
        QCOMPARE(platform->enters, 1);
        QVERIFY(platform->value.isEmpty());
    }
    void standardStopAndSendRespectsOneFocusSetting() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        QSignalSpy done(&input, &Insertion::finished);
        input.mode("standard", false);
        input.mark();
        input.contextValid = [] { return false; };
        input.paste(1, "current app", true);
        QCOMPARE(platform->value, "current app");
        QVERIFY(!platform->verifyRequested);
        emit platform->pasted(true, {});
        QCOMPARE(platform->enters, 1);
        input.mark();
        input.mode("standard", true);
        input.paste(2, "auto", true, true);
        QVERIFY(platform->verifyRequested);
        emit platform->pasted(false, {});
        QCOMPARE(platform->enters, 1);
        QVERIFY(done.last()[2].toBool());
        input.mark();
        input.paste(3, "no keyboard", true);
        emit platform->pasted(false, "Blocked");
        QCOMPARE(platform->enters, 1);
        QCOMPARE(done.last()[1].toString(), "Blocked");
        QVERIFY(!done.last()[2].toBool());
    }
    void changedTab() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        input.mark();
        bool valid = false;
        input.mode("standard", true);
        input.contextValid = [&] { return valid; };
        input.paste(1, "private", true);
        QVERIFY(platform->value.isEmpty());
        valid = true;
        input.paste(2, "ok", true);
        QCOMPARE(platform->value, "ok");
        valid = false;
        emit platform->pasted(true, {});
        QCOMPARE(platform->enters, 0);
    }
    void guardedEnter() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        QSignalSpy done(&input, &Insertion::finished);
        input.mode("standard", true);
        input.mark();
        platform->target = false;
        input.paste(1, "hello", true);
        QVERIFY(platform->value.isEmpty());
        QCOMPARE(done.size(), 1);
        input.mark();
        input.paste(2, "hello", true);
        platform->target = false;
        emit platform->pasted(true, {});
        QCOMPARE(platform->enters, 0);
        input.mark();
        input.paste(3, "hello", true);
        emit platform->pasted(false, {});
        QVERIFY(!done.last()[1].toString().isEmpty());
        QVERIFY(done.last()[2].toBool());
        QVERIFY(!done.first()[2].toBool());
        QCOMPARE(platform->enters, 0);
        input.paste(4, "hello", true);
        input.cancel();
        emit platform->pasted(true, {});
        QCOMPARE(platform->enters, 0);
        input.paste(5, "hello", false);
        emit platform->pasted(true, {});
        QCOMPARE(platform->enters, 0);
        input.paste(6, "hello", true);
        emit platform->pasted(true, {});
        emit platform->pasted(true, {});
        QCOMPARE(platform->enters, 1);
        QCOMPARE(done.size(), 5);
    }
};
QTEST_GUILESS_MAIN(InsertionTest)
#include "insertion_test.moc"
