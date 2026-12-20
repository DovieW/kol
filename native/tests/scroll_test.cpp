#include "window/scroll_filter.h"
#include <QtTest>

namespace {
class Probe : public QQuickWindow {
  public:
    QList<QPoint> pixels, angles;
    QList<Qt::ScrollPhase> phases;
    void wheel(QPoint pixel, QPoint angle, Qt::ScrollPhase phase, Qt::KeyboardModifiers keys = {}) {
        QWheelEvent msg(QPointF(11, 12), QPointF(100, 110), pixel, angle, Qt::NoButton, keys, phase,
                        true);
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
        scroll.setSpeed(350);
        window.wheel({6, 1}, {}, Qt::ScrollUpdate);
        window.wheel({}, {0, -120}, Qt::NoScrollPhase, Qt::ControlModifier);
        window.wheel({}, {0, 120}, Qt::NoScrollPhase);
        QCOMPARE(window.pixels, QList<QPoint>({{1, -2}, {6, 1}, {}, {}}));
        QCOMPARE(window.angles, QList<QPoint>({{0, -9}, {}, {0, -120}, {0, 420}}));
        QCOMPARE(window.phases.first(), Qt::ScrollMomentum);
    }
    void subpixelMotionDoesNotLeakBetweenGestures() {
        Probe window;
        kol::ScrollFilter scroll;
        window.installEventFilter(&scroll);
        scroll.setSpeed(50);
        window.wheel({}, {}, Qt::ScrollBegin);
        window.wheel({0, 1}, {}, Qt::ScrollUpdate);
        window.wheel({}, {}, Qt::ScrollEnd);
        window.wheel({}, {}, Qt::ScrollBegin);
        window.wheel({0, 1}, {}, Qt::ScrollUpdate);
        QCOMPARE(window.pixels.size(), 3);
        scroll.setSpeed(50); // Unrelated settings sync during an active gesture.
        window.wheel({0, 1}, {}, Qt::ScrollUpdate);
        window.wheel({0, 1}, {}, Qt::ScrollUpdate);
        window.wheel({0, -1}, {}, Qt::ScrollUpdate);
        window.wheel({0, -1}, {}, Qt::ScrollMomentum);
        window.wheel({}, {}, Qt::ScrollEnd);
        QCOMPARE(window.pixels, QList<QPoint>({{}, {}, {}, {0, 1}, {0, -1}, {}}));
        QCOMPARE(window.phases,
                 QList<Qt::ScrollPhase>({Qt::ScrollBegin, Qt::ScrollEnd, Qt::ScrollBegin,
                                         Qt::ScrollUpdate, Qt::ScrollMomentum, Qt::ScrollEnd}));
    }
};
QTEST_MAIN(ScrollTest)
#include "scroll_test.moc"
