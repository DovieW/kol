#include "window/scroll_filter.h"
#include <QtTest>

namespace {
class Probe : public QQuickWindow {
  public:
    QList<QPoint> pixels, angles;
    QList<Qt::ScrollPhase> phases;
    void wheel(QPoint pixel, QPoint angle, Qt::ScrollPhase phase, Qt::KeyboardModifiers keys = {},
               Qt::MouseEventSource source = Qt::MouseEventNotSynthesized) {
        QWheelEvent msg(QPointF(11, 12), QPointF(100, 110), pixel, angle, Qt::NoButton, keys, phase,
                        true, source);
        msg.setTimestamp(731);
        QCoreApplication::sendEvent(this, &msg);
        QVERIFY(msg.isAccepted());
    }

  protected:
    bool event(QEvent* event) override {
        if (event->type() != QEvent::Wheel)
            return QQuickWindow::event(event);
        auto* wheel = static_cast<QWheelEvent*>(event);
        pixels << wheel->pixelDelta();
        angles << wheel->angleDelta();
        phases << wheel->phase();
        if (!wheel->inverted() || wheel->timestamp() != 731 || wheel->position() != QPointF(11, 12))
            wheel->ignore();
        else
            wheel->accept();
        return true;
    }
};
} // namespace

class ScrollTest : public QObject {
    Q_OBJECT
  private slots:
    void systemAndNonVerticalPassThrough() {
        Probe window;
        kol::ScrollFilter scroll;
        window.installEventFilter(&scroll);
        window.wheel({1, -2}, {0, -9}, Qt::ScrollMomentum);
        window.wheel({6, 1}, {}, Qt::ScrollUpdate);
        window.wheel({}, {0, -120}, Qt::NoScrollPhase, Qt::ControlModifier);
        window.wheel({}, {0, 120}, Qt::NoScrollPhase);
        QCOMPARE(window.pixels, QList<QPoint>({{1, -2}, {6, 1}, {}, {}}));
        QCOMPARE(window.angles, QList<QPoint>({{0, -9}, {}, {0, -120}, {0, 120}}));
        QCOMPARE(window.phases.first(), Qt::ScrollMomentum);
    }
    void highResolutionWaylandGestures() {
        Probe window;
        kol::ScrollFilter scroll(true);
        window.installEventFilter(&scroll);
        const auto finger = Qt::MouseEventSynthesizedBySystem;
        window.wheel({}, {}, Qt::ScrollBegin, {}, finger);
        window.wheel({0, -2}, {0, -24}, Qt::ScrollUpdate, {}, finger);
        window.wheel({0, 48}, {0, 12}, Qt::ScrollMomentum, {}, finger);
        window.wheel({0, 1}, {0, 12}, Qt::ScrollUpdate, Qt::ControlModifier, finger);
        window.wheel({0, 1}, {0, 12}, Qt::ScrollUpdate);
        window.wheel({}, {}, Qt::ScrollEnd, {}, finger);
        QCOMPARE(window.pixels.size(), 6);
        QVERIFY(window.pixels[1].y() < -2);
        QVERIFY(window.pixels[1].y() >= -12);
        QCOMPARE(window.angles[1].y(), -24);
        QCOMPARE(window.pixels[2].y(), 48);
        QCOMPARE(window.pixels[3].y(), 1);
        QCOMPARE(window.pixels[4].y(), 1);
        QCOMPARE(window.phases.first(), Qt::ScrollBegin);
        QCOMPARE(window.phases.last(), Qt::ScrollEnd);
        Probe native;
        kol::ScrollFilter passthrough(false);
        native.installEventFilter(&passthrough);
        native.wheel({0, -2}, {0, -24}, Qt::ScrollUpdate, {}, finger);
        QCOMPARE(native.pixels.first(), QPoint(0, -2));
    }
};
QTEST_MAIN(ScrollTest)
#include "scroll_test.moc"
