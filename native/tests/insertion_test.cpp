#include "platform/insertion.h"
#include <QtTest>

using namespace kol;
class TestInput final : public DesktopInput {
  public:
    bool target = true;
    int enters = 0;
    bool copied = false;
    bool simplePaste(const QString& text, bool only) override {
        copied = only || !target;
        value = text;
        emit pasted(true, {});
        return true;
    }
    QString value;
    void mark() override { target = true; }
    bool sameTarget() const override { return target; }
    void paste(const QString& text, bool) override { value = text; }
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
    void simpleSendRequiresStableTarget() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        QSignalSpy done(&input, &Insertion::finished);
        input.mode("simple");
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
    void changedTab() {
        auto* platform = new TestInput;
        Insertion input{std::unique_ptr<DesktopInput>(platform)};
        input.mark();
        bool valid = false;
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
