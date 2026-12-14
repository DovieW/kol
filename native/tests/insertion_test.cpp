#include "platform/insertion.h"
#include <QtTest>

using namespace kol;
class TestInput final : public DesktopInput {
  public:
    bool target = true;
    int enters = 0;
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
