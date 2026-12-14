#include "desktop/overlay.h"
#include "core/settings.h"
#include <QPainter>
#include <QtTest>

using namespace kol;
class OverlayTest final : public QObject {
    Q_OBJECT
  private slots:
    void controls() {
        Overlay pill;
        QVERIFY(pill.flags() & Qt::WindowDoesNotAcceptFocus);
        QSignalSpy stop(&pill, &Overlay::stop);
        QSignalSpy cancel(&pill, &Overlay::cancel);
        auto prefs = defaults();
        prefs["scale"] = 150;
        prefs["reduceMotion"] = true;
        pill.configure(prefs);
        QCOMPARE(pill.size(), QSize(363, 93));
        pill.state(Dictation::State::Recording);
        QVERIFY(pill.isVisible());
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(46, 46));
        QCOMPARE(stop.size(), 1);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(321, 46));
        QCOMPARE(cancel.size(), 1);
        pill.state(Dictation::State::Transcribing);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(46, 46));
        QCOMPARE(stop.size(), 1);
        pill.state(Dictation::State::Idle);
        QVERIFY(!pill.isVisible());
        prefs["overlay"] = "off";
        pill.configure(prefs);
        pill.state(Dictation::State::Starting);
        QVERIFY(!pill.isVisible());
    }
    void render() {
        Overlay pill;
        auto prefs = defaults();
        prefs["scale"] = 200;
        pill.configure(prefs);
        QImage image(484, 372, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        int y = 0;
        for (auto state :
             {Dictation::State::Starting, Dictation::State::Recording, Dictation::State::Transcribing}) {
            pill.state(state);
            pill.levels({{.15, .35, .56, .87, .34, .16, .29, .63, .83, .52,
                          .24, .12, .32, .42, .93, .86, .68, .35, .22, .05},
                         BytesPerSecond * 56});
            painter.save();
            painter.translate(0, y);
            pill.paint(painter);
            painter.restore();
            QCOMPARE(image.pixelColor(0, y).alpha(), 0);
            QVERIFY(image.pixelColor(100, y + 60).alpha() > 250);
            y += 124;
        }
        painter.end();
        if (qEnvironmentVariableIsSet("KOL_RENDER_DIR"))
            QVERIFY(image.save(qEnvironmentVariable("KOL_RENDER_DIR") + "/pill.png"));
    }
};
QTEST_MAIN(OverlayTest)
#include "overlay_test.moc"
