#include "window/scroll_filter.h"
#include <QtTest>
#include <QScopeGuard>
#include <QQuickItem>
#include <QQmlEngine>
#include <QQmlComponent>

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
    void settingsWheel_data() {
        QTest::addColumn<int>("lines");
        QTest::newRow("two") << 2;
        QTest::newRow("three") << 3;
    }
    void settingsWheel() {
        QFETCH(int, lines);
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
        QQuickWindow window;
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            FocusScroll {
                width: 480; height: 360
                contentHeight: 4000; contentWidth: availableWidth
                Item {
                    width: 440; height: 4000
                    Text { x: 0; text:"Settings" }
                    Button { x: 90; width: 80; text:"Reset" }
                    Slider { x: 180; width: 80; value: 0.5; objectName:"slider" }
                    ComboBox { x: 270; width: 80; model:["One","Two"]; objectName:"choice" }
                    ListView {
                        x: 0; y: 130; width: 180; height: 100; clip: true; objectName:"nested"
                        model: 50; delegate: Text { text:"Item"; height: 20 }
                    }
                }
            }
        )", QUrl::fromLocalFile(QFINDTESTDATA("../window/FocusScroll.qml")).resolved(QUrl("WheelFixture.qml")));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* surface = qobject_cast<QQuickItem*>(root.data());
        surface->setParentItem(window.contentItem());
        auto* page = root->property("contentItem").value<QQuickItem*>();
        QVERIFY(page);
        window.resize(480,360);
        window.show();
        QTest::qWait(50);
        auto* hints = QGuiApplication::styleHints();
        const auto previous = hints->wheelScrollLines();
        hints->setWheelScrollLines(lines);
        const auto restore = qScopeGuard([&] { hints->setWheelScrollLines(previous); });
        kol::ScrollFilter scroll(false, true);
        const auto delta = qMax(24, QFontMetrics(QGuiApplication::font()).lineSpacing()) * lines;
        ulong timestamp = 1000;
        auto y = [&] { return page->property("contentY").toReal(); };
        auto turn = [&](int angle, int x = 410, int top = 12) {
            QWheelEvent wheel(QPointF(x,top), QPointF(x,top), {}, {0,angle}, Qt::NoButton,
                              Qt::NoModifier, Qt::NoScrollPhase, false);
            wheel.setTimestamp(timestamp += 12);
            QCoreApplication::sendEvent(&window,&wheel);
        };
        if (qEnvironmentVariableIsSet("KOL_MEASURE_WHEEL")) {
            for (bool filtered : {false,true}) {
                if (filtered) window.installEventFilter(&scroll);
                for (int burst : {1,8}) {
                    page->setProperty("contentY",0.);
                    QElapsedTimer timer;
                    timer.start();
                    for (int n=0;n<burst;++n) turn(-120);
                    qint64 first = y() ? timer.elapsed() : -1, gap = 0, last = 0;
                    qreal pos = 0;
                    while (timer.elapsed() < 500) {
                        QTest::qWait(1);
                        if (pos == y()) continue;
                        pos = y();
                        if (first < 0) first = timer.elapsed();
                        gap = qMax(gap,timer.elapsed()-last);
                        last = timer.elapsed();
                    }
                    qInfo() << "filter" << filtered << "lines" << lines << "burst" << burst
                            << "firstMs" << first << "finalY" << y() << "maxMovementGapMs" << gap;
                }
            }
            return;
        }
        window.installEventFilter(&scroll);
        for (int x : {410,15,105,190,290}) {
            turn(-120,x);
            QCOMPARE(y(), qreal(delta));
            turn(120);
            QCOMPARE(y(), 0.);
        }
        QCOMPARE(root->findChild<QObject*>("slider")->property("value").toDouble(), .5);
        QCOMPARE(root->findChild<QObject*>("choice")->property("currentIndex").toInt(),0);
        auto* nested = root->findChild<QObject*>("nested");
        turn(-120,50,150);
        QCOMPARE(nested->property("contentY").toReal(), qreal(delta));
        QCOMPARE(y(),0.);
        nested->setProperty("contentY",900.);
        turn(-120,50,150);
        QCOMPARE(y(),qreal(delta));
        turn(-30);
        turn(-90);
        for (int n=0;n<8;++n) turn(-120);
        turn(120);
        QCOMPARE(y(),9.*delta);
        QTest::qWait(100);
        QCOMPARE(y(),9.*delta);
    }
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
