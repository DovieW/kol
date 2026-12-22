// Exercise the real ApplicationWindow and popups. Only the daemon is replaced,
// so these checks never use a microphone, account, or saved preferences.
#include "core/settings.h"
#include "window/image_providers.h"
#include "window/scroll_filter.h"
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QScopeGuard>
#include <QtTest>
#include <QScreen>
#include <atomic>
#include <memory>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
class TestBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool systemDark READ systemDark CONSTANT)
  public:
    bool systemDark() const { return false; }
    kol::IndicatorPreview* preview = nullptr;
    int saves = 0;
    Q_INVOKABLE QVariantList sampleLevels(int environment) const {
        return kol::previewLevels(environment).toVariantList();
    }
    Q_INVOKABLE QVariantMap configurePreview(const QVariantMap& options, const QVariantList& levels,
                                            bool loading) {
        return preview->configure(options, levels, loading);
    }
    Q_INVOKABLE void releasePreview() { preview->release(); }
    Q_INVOKABLE void presentLibrary(QWindow* window) {
        window->show();
        window->requestActivate();
    }
    Q_INVOKABLE bool request(int id, const QString& action, const QVariantMap&) {
        if (action == "settings.save")
            ++saves;
        QTimer::singleShot(0, this, [=, this] {
            QVariantMap data;
            if (action == "init") {
                auto prefs = kol::defaults();
                prefs["onboarded"] = true;
                prefs["style"] = "peaks";
                prefs["loadingStyle"] = "comets";
                prefs["warmSeconds"] = 15;
                data = {{"page", "settings"}, {"settings", prefs.toVariantMap()},
                        {"state", QVariantMap{{"state", "Idle"}, {"jobs", QVariantList{}}}},
                        {"devices", QVariantList{}}, {"models", QVariantList{}},
                        {"shortcuts", QVariantMap{}}, {"input", QVariantMap{}},
                        {"loadingKeys", kol::loadingKeys()}, {"overlayKeys", kol::overlayKeys()},
                        {"notice", ""}};
            }
            emit message({{"id", id}, {"ok", true}, {"data", data}});
        });
        return true;
    }
  signals:
    void message(const QVariantMap&);
    void libraryChanged(bool);
    void waveformReady(const QString&, const QVariantList&);
};

QQuickItem* visibleItem(QQuickItem* root, const QString& name) {
    if (!root->isVisible()) return nullptr;
    if (root->objectName() == name || (root->inherits("QQuickAbstractButton") &&
                                      root->property("text").toString() == name))
        return root;
    for (auto* child : root->childItems())
        if (auto* match = visibleItem(child, name))
            return match;
    return nullptr;
}
QQuickItem* scrollParent(QQuickItem* child) {
    for (; child; child = child->parentItem())
        if (child->inherits("QQuickFlickable"))
            return child;
    return nullptr;
}
QPoint center(QQuickItem* item) {
    return item->mapToScene(item->boundingRect().center()).toPoint();
}

// Capture the page position during scene graph synchronization (GUI thread
// blocked). Record it only once Qt swaps that frame. This is not a measurement
// of the physical display or the compositor.
struct PaintedMotion {
    QElapsedTimer timer;
    qreal synced = 0, previous = 0;
    std::atomic<qint64> first{-1}, last{0}, maxGap{0};
    void swapped() {
        if (synced == previous)
            return;
        previous = synced;
        const auto ms = timer.elapsed();
        if (first < 0)
            first = ms;
        else
            maxGap = qMax(maxGap.load(), ms - last.load());
        last = ms;
    }
};

#ifdef Q_OS_WIN
bool nativeWheel(HWND window, int angle) {
    POINT pointer{};
    if (GetForegroundWindow() != window || !GetCursorPos(&pointer) ||
        GetAncestor(WindowFromPoint(pointer), GA_ROOT) != window)
        return false;
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_WHEEL;
    input.mi.mouseData = static_cast<DWORD>(angle);
    return SendInput(1, &input, sizeof(input)) == 1;
}
#endif

class WheelTrace final : public QObject {
  public:
    int count = 0;
    bool eventFilter(QObject* obj, QEvent* e) override {
        if (e->type() == QEvent::Wheel && qobject_cast<QQuickWindow*>(obj)) {
            auto* wheel = static_cast<QWheelEvent*>(e);
            if (!count++ && qEnvironmentVariableIsSet("KOL_MEASURE_WHEEL")) {
                auto* item = static_cast<QQuickWindow*>(obj)->contentItem();
                QStringList path;
                while (item) {
                    path << item->metaObject()->className();
                    auto point = item->mapFromScene(wheel->position());
                    item = item->childAt(point.x(), point.y());
                }
                qInfo() << "delivered wheel" << wheel->phase() << wheel->source()
                        << wheel->pixelDelta() << wheel->angleDelta() << wheel->modifiers()
                        << "topmost path" << path.join('/');
            }
        }
        return false;
    }
};
} // namespace

class SettingsWindowTest : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { QQuickStyle::setStyle("Basic"); }
#ifdef Q_OS_WIN
    void nativeList() {
        if (!qEnvironmentVariableIsSet("KOL_TEST_WINDOWS_DESKTOP"))
            QSKIP("Native input is opt-in on disposable Windows desktops");
        const auto list = CreateWindowExW(0, L"LISTBOX", L"", WS_POPUP | WS_VISIBLE | WS_VSCROLL,
                                          25, 25, 360, 480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        QVERIFY(list);
        const auto release = qScopeGuard([&] { DestroyWindow(list); });
        for (int n = 0; n < 200; ++n)
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Sample row"));
        SetForegroundWindow(list);
        SetFocus(list);
        QTRY_VERIFY(GetForegroundWindow() == list);
        QVERIFY(SetCursorPos(200, 150));
        UINT lines = 0;
        QVERIFY(SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0));
        const auto height = SendMessageW(list, LB_GETITEMHEIGHT, 0, 0);
        for (int burst : {1, 8}) {
            SendMessageW(list, LB_SETTOPINDEX, 0, 0);
            for (int n = 0; n < burst; ++n) {
                QVERIFY(nativeWheel(list, -120));
                QTest::qWait(15);
            }
            QTest::qWait(200);
            const auto rows = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
            qInfo() << "Win32 list" << "system lines" << lines << "detents" << burst
                    << "rows" << rows << "pixels" << rows * height;
            if (lines && lines <= 5)
                QCOMPARE(rows, LRESULT(lines * burst));
        }
    }
#endif
    void wheel() {
        TestBridge bridge;
        QQmlApplicationEngine engine;
        engine.addImageProvider("glyph", new kol::GlyphProvider);
        engine.addImageProvider("indicator", bridge.preview = new kol::IndicatorPreview);
        engine.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        // Small CI monitors can report fewer than 500 logical pixels at 2x.
        // Keep the same compact desktop layout at every tested scale.
        window->resize(980, 665);
        QTest::qWait(120);
        auto* root = window->contentItem();
        auto find = [root](const QString& name) { return visibleItem(root, name); };
        QTRY_VERIFY(find("Microphone startup"));
        auto* startup = find("Microphone startup");
        auto* dictation = scrollParent(startup);
        QVERIFY(dictation);
        auto click = [window](QQuickItem* button) {
            QTest::mouseClick(window, Qt::LeftButton, {}, center(button));
            QTest::qWait(120);
        };
        auto reveal = [](QQuickItem* page, QQuickItem* button) {
            const qreal bottom = button->mapToItem(page, button->boundingRect().bottomLeft()).y();
            if (bottom > page->height())
                page->setProperty("contentY", page->property("contentY").toReal() + bottom - page->height() + 5);
            QTest::qWait(60);
        };
        reveal(dictation, startup);
        click(startup);
        QTRY_VERIFY(find("Run benchmark"));
        auto* hints = QGuiApplication::styleHints();
        const int previous = hints->wheelScrollLines();
        auto restore = qScopeGuard([&] { hints->setWheelScrollLines(previous); });
        kol::ScrollFilter scroll(false, true);
        WheelTrace trace;
        qApp->installEventFilter(&scroll);
        qApp->installEventFilter(&trace);
        const bool measure = qEnvironmentVariableIsSet("KOL_MEASURE_WHEEL");
        auto exercise = [&](QQuickItem* page, const QString& label) {
            auto y = [&] { return page->property("contentY").toReal(); };
            const qreal start = page->property("originY").toReal();
            const qreal max = start + page->property("contentHeight").toReal() - page->height();
            QVERIFY(max >= start + 384);
            const QPoint point = center(page);
#ifdef Q_OS_WIN
            const auto hwnd = reinterpret_cast<HWND>(window->winId());
            const bool native = qEnvironmentVariableIsSet("KOL_TEST_WINDOWS_DESKTOP");
            if (native) {
                window->setPosition(window->screen()->availableGeometry().center() - point);
                window->raise();
                window->requestActivate();
                QTest::qWait(150);
                QTRY_VERIFY(GetForegroundWindow() == hwnd);
                POINT destination{qRound(point.x() * window->devicePixelRatio()),
                                  qRound(point.y() * window->devicePixelRatio())};
                QVERIFY(ClientToScreen(hwnd, &destination));
                QVERIFY(SetCursorPos(destination.x, destination.y));
                QTest::qWait(100);
            }
#endif
            ulong timestamp = 4500;
            auto turn = [&](int angle) {
#ifdef Q_OS_WIN
                if (native) return nativeWheel(hwnd, angle);
#endif
                QWheelEvent wheel(point, window->mapToGlobal(point), {}, {0, angle},
                                  Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                wheel.setTimestamp(timestamp += 12);
                QCoreApplication::sendEvent(window, &wheel);
                return true;
            };
            for (int lines : {2, 3}) {
                hints->setWheelScrollLines(lines);
                const int distance = lines == 2 ? 48 : 72;
                for (bool filtered : {false, true}) {
                    if (!filtered && !measure) continue;
                    if (!filtered) qApp->removeEventFilter(&scroll);
                    else if (measure) {
                        qApp->installEventFilter(&scroll);
                        qApp->installEventFilter(&trace);
                    }
                    for (int burst : {1, 8}) {
                        page->setProperty("contentY", start);
                        QTest::qWait(70);
                        trace.count = 0;
                        auto motion = std::make_shared<PaintedMotion>();
                        motion->previous = motion->synced = start;
                        motion->timer.start();
                        const auto sync = connect(window, &QQuickWindow::beforeSynchronizing, window,
                            [page, motion] { motion->synced = page->property("contentY").toReal(); },
                            Qt::DirectConnection);
                        const auto swap = connect(window, &QQuickWindow::frameSwapped, window,
                            [motion] { motion->swapped(); }, Qt::DirectConnection);
                        const auto disconnectTrace = qScopeGuard([&] { disconnect(sync); disconnect(swap); });
                        for (int n = 0; n < burst; ++n) {
                            QVERIFY(turn(-120));
                            QTest::qWait(15);
                        }
                        QTRY_COMPARE_WITH_TIMEOUT(trace.count, burst, 1500);
                        const auto initial = y();
                        QTest::qWait(filtered ? 220 : 500);
                        if (measure)
                            qInfo() << label << "DPR" << window->devicePixelRatio() << "lines" << lines
                                    << "filtered" << filtered << "detents" << burst << "initial" << initial
                                    << "settled" << y() << "firstSwapMs" << motion->first.load()
                                    << "lastSwapMs" << motion->last.load() << "maxGapMs" << motion->maxGap.load();
                        if (!filtered) continue;
                        QCOMPARE(initial, qMin(max, start + burst * distance));
                        QCOMPARE(y(), initial);
                        QTRY_VERIFY_WITH_TIMEOUT(motion->first >= 0, 1500);
                        QVERIFY(turn(120));
                        QTRY_COMPARE_WITH_TIMEOUT(trace.count, burst + 1, 1500);
                        QTest::qWait(40);
                        QCOMPARE(y(), initial - distance);
                    }
                }
            }
        };
        exercise(dictation, "Dictation");
        auto* prefs = window->property("currentPage").value<QObject*>();
        QVERIFY(prefs);
        QVERIFY(prefs->setProperty("section", 4));
        QTRY_VERIFY(find("Style overlay"));
        dictation->setProperty("contentY", 0);
        QTest::qWait(100);
        reveal(dictation, find("Style overlay"));
        click(find("Style overlay"));
        QTRY_VERIFY(find("advancedOverlay"));
        auto* pane = scrollParent(find("advancedOverlay"));
        QVERIFY(pane);
        reveal(pane, find("advancedOverlay"));
        click(find("advancedOverlay"));
        QTRY_VERIFY(find("Border width"));
        exercise(pane, "Overlay");
        QCOMPARE(bridge.saves, 0);
    }
};
QTEST_MAIN(SettingsWindowTest)
#include "settings_window_test.moc"
