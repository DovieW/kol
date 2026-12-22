#include "core/settings.h"
#include "desktop/screen_context.h"
#include <QtTest>
using namespace kol;
namespace {
QJsonObject enabled(QString mode) {
    auto prefs = defaults();
    prefs["cleanup"] = prefs["screenEnabled"] = true;
    prefs["screenMode"] = mode;
    return prefs;
}
QImage screen() {
    QImage frame(800, 600, QImage::Format_RGB32);
    frame.fill(Qt::red);
    return frame;
}
QWindow* picker() {
    for (auto* w : QGuiApplication::topLevelWindows())
        if (w->objectName() == "kolSelectArea" && w->isVisible())
            return w;
    return nullptr;
}
} // namespace
class ScreenTest final : public QObject {
    Q_OBJECT
  private slots:
    void retargetChecksBeforeAndAfterGrab() {
        QList<GrabResult> callbacks;
        ScreenContext c([&](QObject*, QScreen*, QByteArray, GrabResult cb) {
            callbacks.append(std::move(cb));
        });
        QSignalSpy captured(&c, &ScreenContext::captured);
        QSignalSpy skipped(&c, &ScreenContext::omitted);
        c.prepare("job", enabled("window"), "old");
        QTRY_COMPARE(callbacks.size(), 1);
        c.cancel("job");
        bool focused = false;
        c.prepare("job", enabled("window"), "new", [&] { return focused; });
        QTRY_COMPARE(skipped.size(), 1);
        QCOMPARE(callbacks.size(), 1);
        c.cancel("job");
        focused = true;
        c.prepare("job", enabled("window"), "new", [&] { return focused; });
        QTRY_COMPARE(callbacks.size(), 2);
        callbacks.first()(screen(), {}); // Previous capture completes late.
        focused = false;
        callbacks.last()(screen(), {});
        QCOMPARE(skipped.size(), 2);
        QCOMPARE(captured.size(), 0);
    }
    void fractionalCrop() {
        QCOMPARE(selectedPixels({10, 10, 50, 51}, {100, 100}, {175, 175}), QRect(18, 18, 87, 88));
        QCOMPARE(selectedPixels({60, 61, -50, -51}, {100, 100}, {175, 175}), QRect(18, 18, 87, 88));
        QVERIFY(selectedPixels({5, 5, 2, 20}, {800, 600}, {1600, 1200}).isEmpty());
        QVERIFY(selectedPixels({}, {800, 600}, {800, 600}).isEmpty());
        QImage large(2200, 1200, QImage::Format_ARGB32);
        large.fill(qRgba(0, 255, 0, 0));
        large.setText("secret", "excluded");
        auto decoded = QImage::fromData(encodeScreen(large));
        QCOMPARE(decoded.width(), 1920);
        QCOMPARE(decoded.pixelColor(0, 0), QColor(Qt::black));
        QVERIFY(!decoded.textKeys().contains("secret"));
    }
    void optInAndRetry() {
        QList<GrabResult> callbacks;
        ScreenContext c([&](QObject*, QScreen*, QByteArray id, GrabResult cb) {
            QCOMPARE(id, "pinned");
            callbacks.append(std::move(cb));
        });
        QSignalSpy captured(&c, &ScreenContext::captured);
        for (const auto* key : {"cleanup", "featureCleanup", "screenEnabled"}) {
            auto prefs = enabled("window");
            prefs[key] = false;
            c.prepare(key, prefs, "pinned");
            c.retry(key);
        }
        auto bad = enabled("window");
        bad["cleanupModel"] = "not-vision";
        c.prepare("unsupported", bad, "pinned");
        QCOMPARE(captured.size(), 1);
        QVERIFY(!captured.first()[2].toString().isEmpty());
        c.prepare("no-window", enabled("window"), {});
        QCOMPARE(captured.size(), 2);
        c.prepare("a", enabled("window"), "pinned");
        QTRY_COMPARE(callbacks.size(), 1);
        callbacks.first()({}, "denied");
        QCOMPARE(captured.last()[2].toString(), "denied");
        c.retry("a");
        QTRY_COMPARE(callbacks.size(), 2);
        callbacks.last()(screen(), {});
        QTRY_COMPARE(captured.size(), 4);
        QVERIFY(!QImage::fromData(captured.last()[1].toByteArray()).isNull());
        c.prepare("b", enabled("window"), "pinned");
        QTRY_COMPARE(callbacks.size(), 3);
        c.cancel("b");
        callbacks.last()(screen(), {});
        QCOMPARE(captured.size(), 4);
    }
    void manual() {
        ScreenContext c([](QObject*, QScreen*, QByteArray id, GrabResult cb) {
            QVERIFY(id.isEmpty());
            cb(screen(), {});
        });
        QSignalSpy captured(&c, &ScreenContext::captured), omitted(&c, &ScreenContext::omitted);
        QSignalSpy suppression(&c, &ScreenContext::hidePill);
        c.prepare("1", enabled("areaAfter"), "ignored");
        QVERIFY(!c.selecting());
        c.stopped("1");
        QVERIFY(c.selecting());
        QTRY_VERIFY(picker());
        QCOMPARE(suppression.size(), 2);
        QCOMPARE(suppression.at(0)[0].toBool(), true);
        QCOMPARE(suppression.at(1)[0].toBool(), false);
        auto* w = picker();
        QTest::mouseClick(w, Qt::LeftButton, {}, QPoint(20, 120));
        QVERIFY(captured.isEmpty());
        const auto expected = selectedPixels({20, 120, 100, 80}, w->size(), screen().size());
        QTest::mousePress(w, Qt::LeftButton, {}, QPoint(20, 120));
        QTest::mouseRelease(w, Qt::LeftButton, {}, QPoint(120, 200));
        QTRY_COMPARE(captured.size(), 1);
        QCOMPARE(QImage::fromData(captured.first()[1].toByteArray()).size(), expected.size());
        c.prepare("2", enabled("areaDuring"), {});
        QTRY_VERIFY(picker());
        QTest::keyClick(picker(), Qt::Key_Escape);
        QCOMPARE(omitted.size(), 1);
        QCOMPARE(omitted.first()[0].toString(), "2");
        QCOMPARE(captured.size(), 1);
        QVERIFY(!c.selecting());
    }
#ifdef Q_OS_LINUX
    void malformedFrame() {
        QVariantMap info{{"type", "raw"},
                         {"width", 2},
                         {"height", 2},
                         {"format", int(QImage::Format_RGB32)},
                         {"stride", 8}};
        QByteArray pixels(16, char(0xff));
        QVERIFY(decodeKWinFrame(info, pixels.left(15)).isNull());
        QCOMPARE(decodeKWinFrame(info, pixels).pixelColor(1, 1), QColor(Qt::white));
        info["width"] = 3;
        QVERIFY(decodeKWinFrame(info, pixels).isNull());
        info["height"] = INT_MAX;
        QVERIFY(decodeKWinFrame(info, pixels).isNull());
    }
#endif
};
QTEST_MAIN(ScreenTest)
#include "screen_test.moc"
