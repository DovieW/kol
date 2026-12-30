// Exercise the real ApplicationWindow and popups. Only the daemon is replaced,
// so these checks never use a microphone, account, or saved preferences.
#include "core/settings.h"
#include "desktop/overlay.h"
#include "window/image_providers.h"
#include "window/scroll_filter.h"
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QScopeGuard>
#include <QtTest>
#include <QScreen>
#include <atomic>
#include <memory>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <QFontDatabase>
#endif

namespace {
class PreviewProbe : public QQuickImageProvider {
  public:
    kol::IndicatorPreview renderer;
    QHash<QString, QSize> requests;
    QHash<QString, QImage> frames;
    PreviewProbe() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override {
        const QString name = id.section('/', 0, 0);
        const auto image = renderer.requestImage(id, size, requested);
        requests.insert(name, requested);
        frames.insert(name, image);
        return image;
    }
};

class TestBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool systemDark READ systemDark CONSTANT)
  public:
    bool systemDark() const { return false; }
    kol::IndicatorPreview* preview = nullptr;
    int saves = 0;
    int quits = 0;
    int wpm = 50;
    int pages = 0;
    bool holdDetails = false;
    QMap<QString, int> requests;
    Q_INVOKABLE bool fitsEdit(const QString&) const { return true; }
    static QVariantMap entry(const QString& key) {
        return {{"id",key},{"preview",key},{"text",key},{"keepText",true},{"keepAudio",false},
                {"created",1700000000000LL-key.toInt()},{"status","completed"}};
    }
    void detail(const QString& key) {
        emit message({{"id",requests.take(key)}, {"ok",true}, {"data",entry(key)}});
    }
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
    Q_INVOKABLE void watchLibrary(bool,bool) {}
    Q_INVOKABLE bool request(int id, const QString& action, const QVariantMap& args) {
        if (action == "history.get") {
            const auto key = args.value("id").toString();
            requests[key] = id;
            if (!holdDetails)
                QTimer::singleShot(0, this, [this,key] { detail(key); });
            return true;
        }
        if (action == "stats.typingSpeed")
            wpm = args.value("wpm").toInt();
        if (action == "quit")
            ++quits;
        if (action == "settings.save")
            ++saves;
        QTimer::singleShot(0, this, [=, this] {
            QVariantMap data;
            if (action == "history.page" || action == "workbench.library") {
                QVariantList rows;
                if (action == "history.page") {
                    ++pages;
                    for (int index=1; index<=36; ++index)
                        rows.append(entry(QString::number(index)));
                }
                emit message({{"id",id},{"ok",true},{"data",rows}});
                return;
            }
            if (action == "history.stats") {
                data["wpm"] = wpm;
                data["days"] = QVariantList{QVariantMap{{"date", "2026-01-01"}, {"end", "2026-01-01"},
                    {"words", 800}, {"count", 2}, {"timedWords", 500}, {"timedCount", 1}, {"seconds", 240}, {"estimated",1}, {"estimate",0.018}, {"cost",0.018}}};
                data["reliability"] = QVariantMap{{"count",2},{"firstTry",1},{"completed",2},{"manual",1}};
                data["latency"] = QVariantMap{{"count", 2}, {"retries", 0}, {"rows", QVariantList{
                    QVariantMap{{"label","Stop to paste dispatch"}, {"count", 2}, {"p50", 1820}, {"p95", 2400}},
                    QVariantMap{{"label","Finish recording"}, {"count", 2}, {"p50", 3}, {"p95", 5}},
                    QVariantMap{{"label","Transcription"}, {"count", 2}, {"p50", 1610}, {"p95", 2200}},
                    QVariantMap{{"label","Cleanup and text processing"}, {"count", 2}, {"p50", 40}, {"p95", 48}},
                    QVariantMap{{"label","Insertion to dispatch"}, {"count", 2}, {"p50", 160}, {"p95", 180}},
                    QVariantMap{{"label","After paste"}, {"count", 2}, {"p50", 220}, {"p95", 221}}}}};
            }
            if (action == "init") {
                auto prefs = kol::defaults();
                prefs["onboarded"] = true;
                prefs["style"] = "peaks";
                prefs["loadingStyle"] = "comets";
                prefs["warmSeconds"] = 15;
                prefs["timer"] = true;
                prefs["timerDelaySeconds"] = 0;
                prefs["preview"] = false;
                prefs["recordingColor"] = "#23aa93,#56d778,#c0ec68";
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
// The runner's small monitor has only 375 usable logical pixels at 2x.
// Scroll the actual page to the control before sending pointer events.
void reveal(QQuickItem* page, QQuickItem* button) {
    const qreal bottom = button->mapToItem(page, button->boundingRect().bottomLeft()).y();
    if (bottom > page->height())
        page->setProperty("contentY", page->property("contentY").toReal() + bottom - page->height() + 5);
    QTest::qWait(60);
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
    void initTestCase() {
        QQuickStyle::setStyle("Basic");
#ifdef Q_OS_WIN
        // Qt's offscreen plugin ships without fonts and cannot discover system
        // fonts on Windows. Use the same UI font as the visible desktop.
        if (QGuiApplication::platformName() == "offscreen") {
            const auto fonts = qEnvironmentVariable("WINDIR") + "/Fonts/";
            if (QFontDatabase::addApplicationFont(fonts + "segoeui.ttf") >= 0) {
                QFontDatabase::addApplicationFont(fonts + "seguisb.ttf");
                QGuiApplication::setFont(QFont("Segoe UI"));
            }
        }
#endif
    }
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
    void changingPreviewScale() {
        kol::IndicatorPreview renderer;
        auto config = kol::defaults();
        config["style"] = "peaks";
        config["scale"] = 100;
        config["pillShape"] = "capsule";
        config["overlayShadow"] = false;
        renderer.configure(config.toVariantMap(), {}, false);
        for (const auto& dpr : {1.25, 1.5}) {
            const auto pixels = QSize(242, 62) * dpr;
            const auto stale = dpr == 1.25 ? "1.5" : "1.25";
            const auto frame = renderer.requestImage(
                QString("frame/Recording/100/1/normal/1/0/%1/1").arg(stale), nullptr, pixels);
            QCOMPARE(frame.size(), pixels);
            // The rounded right edge stays visible with a transparent margin.
            const int middle = pixels.height() / 2;
            QVERIFY(frame.pixelColor(pixels.width() - 16, middle).alpha() > 0);
            QCOMPARE(frame.pixelColor(pixels.width() - 1, middle).alpha(), 0);
        }
    }
    void missingProviderRecovery() {
        TestBridge bridge;
        QQmlApplicationEngine engine;
        engine.addImageProvider("glyph", new kol::GlyphProvider);
        auto* probe = new PreviewProbe;
        engine.addImageProvider("indicator", probe);
        bridge.preview = &probe->renderer;
        engine.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        auto find = [window](const QString& name) { return visibleItem(window->contentItem(), name); };
        QTRY_VERIFY(find("Microphone startup"));
        QVariantMap job{{"id", "paused"}, {"state", "NeedsAttention"}, {"failure", "MissingKey"},
                        {"issue", "Transcription"}, {"missingProvider", "groq"}, {"canChangeSpeech", true}};
        window->setProperty("status", QVariantMap{{"jobs", QVariantList{job}}});
        auto prefs = kol::defaults().toVariantMap();
        prefs["onboarded"] = true;
        prefs["provider"] = "groq";
        window->setProperty("config", prefs);
        QTRY_VERIFY(find("changeSpeech"));
        QTRY_COMPARE(find("changeSpeech")->property("text").toString(), "Choose model");
        prefs["provider"] = "openai";
        window->setProperty("config", prefs);
        QTRY_COMPARE(find("changeSpeech")->property("text").toString(), "Use OpenAI");
    }

    void closeToTray() {
        for (bool keepRunning : {true, false}) {
            TestBridge bridge;
            QQmlApplicationEngine engine;
            engine.addImageProvider("glyph", new kol::GlyphProvider);
            auto* probe = new PreviewProbe;
            engine.addImageProvider("indicator", probe);
            bridge.preview = &probe->renderer;
            engine.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)}});
            engine.load(QUrl("qrc:/ui/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());
            auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
            QVERIFY(window);
            QTRY_VERIFY(visibleItem(window->contentItem(), "Microphone startup"));
            auto prefs = kol::defaults().toVariantMap();
            prefs["onboarded"] = true;
            prefs["closeToTray"] = keepRunning;
            window->setProperty("config", prefs);
            window->close();
            if (keepRunning) {
                QTRY_VERIFY(!window->isVisible());
                QCOMPARE(bridge.quits, 0);
            } else {
                QTRY_COMPARE(bridge.quits, 1);
            }
        }
    }

    void historyStaysMounted() {
        TestBridge bridge;
        QQmlApplicationEngine engine;
        engine.addImageProvider("glyph", new kol::GlyphProvider);
        auto* probe = new PreviewProbe;
        engine.addImageProvider("indicator", probe);
        bridge.preview = &probe->renderer;
        engine.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        auto find = [window](const QString& name) { return visibleItem(window->contentItem(), name); };
        QTRY_VERIFY(find("Microphone startup"));
        window->resize(1060,720);
        window->setProperty("view","library");
        QTRY_VERIFY(find("historyDetail"));
        QPointer<QQuickItem> detail = find("historyDetail");
        QPointer<QQuickItem> list = find("libraryRows");
        QPointer<QQuickItem> search = find("librarySearch");
        auto* panel = find("speechLibrary");
        QVERIFY(detail && list && search && panel);
        QTRY_COMPARE(detail->property("shown").toString(),"1");
        bridge.holdDetails = true;
        auto select = [panel](const QString& key) {
            const QVariant row = QVariantMap{{"source","history"},{"id",key}};
            return QMetaObject::invokeMethod(panel, "activate", Q_ARG(QVariant,row));
        };
        QVERIFY(select("2"));
        QVERIFY(select("3"));
        QVERIFY(bridge.requests.contains("2") && bridge.requests.contains("3"));
        QCOMPARE(find("historyDetail"),detail.data());
        QCOMPARE(detail->property("shown").toString(),"1");
        bridge.detail("3");
        bridge.detail("2");
        QTRY_COMPARE(detail->property("shown").toString(),"3");
        QVERIFY(select("1"));
        QCOMPARE(detail->property("shown").toString(),"1");
        bridge.detail("1");
        bridge.holdDetails = false;
        search->forceActiveFocus();
        list->setProperty("contentY",440);
        const auto pages = bridge.pages;
        emit bridge.libraryChanged(false);
        QTRY_VERIFY(bridge.pages>pages && !panel->property("loading").toBool());
        QCOMPARE(list->property("contentY").toInt(),440);
        QVERIFY(search->hasActiveFocus());
        window->setProperty("view","settings");
        QTRY_VERIFY(find("Microphone startup"));
        QVERIFY(detail && list && !detail->isVisible());
        window->setProperty("view","library");
        QTRY_COMPARE(find("historyDetail"),detail.data());
        QCOMPARE(find("libraryRows"),list.data());
        QCOMPARE(list->property("contentY").toInt(),440);
        QCOMPARE(detail->property("shown").toString(),"1");
    }
    void toolbarFits() {
        TestBridge bridge;
        QQmlApplicationEngine engine;
        engine.addImageProvider("glyph", new kol::GlyphProvider);
        auto* probe = new PreviewProbe;
        engine.addImageProvider("indicator", probe);
        bridge.preview = &probe->renderer;
        engine.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        auto find = [window](const QString& name) { return visibleItem(window->contentItem(), name); };
        QTRY_VERIFY(find("Microphone startup"));
        auto prefs = kol::defaults();
        prefs["onboarded"] = true;
        prefs["showDictate"] = true;
        window->setProperty("config", prefs.toVariantMap());
        window->setProperty("view", "library");
        window->setProperty("status", QVariantMap{{"warm", true}, {"canStart", true}});
        auto fits = [&] {
            auto* settings = find("headerSettings");
            return settings && settings->width() > 0 &&
                   qRound(settings->mapToScene(QPointF(settings->width(), 0)).x()) <= window->width() - 16;
        };
        QTRY_VERIFY(window->isExposed());
        // Windows clamps a resizable window to the virtual monitor at high
        // DPI. Pin the tested logical widths even when the monitor is smaller.
        window->setMinimumWidth(940);
        window->resize(940, 720);
        QTRY_COMPARE(window->width(), 940);
        QTRY_VERIFY(find("Mic warm"));
        QTRY_VERIFY(find("Dictate"));
        QTRY_VERIFY(fits());
        window->setProperty("view", "stats");
        window->setProperty("fileJobs", QVariantList{QVariantMap{{"id", "1"}}});
        window->setProperty("status", QVariantMap{{"busy", true}, {"recording", true},
                                                 {"route", QVariantMap{{"enter", true}}}});
        window->setMinimumWidth(900);
        window->resize(900, 720);
        QTRY_COMPARE(window->width(), 900);
        QTRY_VERIFY(find("Stop & send"));
        QTRY_VERIFY(fits());
    }
    void dictationStats() {
        TestBridge bridge;
        QQmlApplicationEngine engine;
        engine.addImageProvider("glyph", new kol::GlyphProvider);
        auto* probe = new PreviewProbe;
        engine.addImageProvider("indicator", probe);
        bridge.preview = &probe->renderer;
        engine.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        auto find = [window](const QString& name) { return visibleItem(window->contentItem(), name); };
        QTRY_VERIFY(find("Microphone startup"));
        window->resize(1060, 720);
        window->setProperty("view", "stats");
        QTRY_VERIFY(find("Saved"));
        QTest::qWait(100);
        QTest::mouseClick(window, Qt::LeftButton, {}, center(find("Saved")));
        QTRY_VERIFY(find("typingSpeed") && find("metricTotal"));
        QCOMPARE(find("metricTotal")->property("text").toString(), "6m 0s");
        find("typingSpeed")->forceActiveFocus();
        QMetaObject::invokeMethod(find("typingSpeed"), "selectAll");
        for (int key : {Qt::Key_1, Qt::Key_0, Qt::Key_0})
            QTest::keyClick(window, Qt::Key(key));
        QTRY_COMPARE(bridge.wpm, 100);
        QCOMPARE(find("metricTotal")->property("text").toString(), "1m 0s");
        QTest::mouseClick(window, Qt::LeftButton, {}, center(find("Latency")));
        QTRY_VERIFY(find("2 timed dictations"));
        QTRY_VERIFY(find("Show stage details"));
        QVERIFY(QMetaObject::invokeMethod(find("Show stage details"), "click"));
        QTRY_VERIFY(find("Hide stage details"));
        QTest::mouseClick(window, Qt::LeftButton, {}, center(find("Reliability")));
        QTRY_VERIFY(find("2 dictations tracked"));
        QTRY_VERIFY(find("Paste verified"));
        QTest::mouseClick(window, Qt::LeftButton, {}, center(find("Cost")));
        QTRY_VERIFY(find("metricTotal"));
        QCOMPARE(find("metricTotal")->property("text").toString(), "≈ $0.0180");
    }
    void pixels() {
        TestBridge bridge;
        QQmlApplicationEngine engine;
        engine.addImageProvider("glyph", new kol::GlyphProvider);
        auto* probe = new PreviewProbe;
        engine.addImageProvider("indicator", probe);
        bridge.preview = &probe->renderer;
        engine.setInitialProperties({{"bridge", QVariant::fromValue(&bridge)}});
        engine.load(QUrl("qrc:/ui/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        window->resize(1060, 720);
        window->setPosition(0, 0);
        auto find = [window](const QString& name) { return visibleItem(window->contentItem(), name); };
        QTRY_VERIFY(find("Microphone startup"));
        auto* prefs = window->property("currentPage").value<QObject*>();
        QVERIFY(prefs);
        QVERIFY(prefs->setProperty("section", 4));
        QTRY_VERIFY(find("Style overlay"));
        QTest::qWait(120);
        auto* style = find("Style overlay");
        auto* page = scrollParent(style);
        QVERIFY(page);
        reveal(page, style);
        QTest::mouseClick(window, Qt::LeftButton, {}, center(style));
        QTRY_VERIFY(find("overlayFrame"));
        QTest::mouseMove(window, QPoint(3, 3));
        QTest::qWait(350);
        const auto dpr = window->devicePixelRatio();
        const auto folder = qEnvironmentVariable("KOL_CAPTURE_OVERLAY");
        const auto save = [&](const QString& name, const QImage& image) {
            if (!folder.isEmpty())
                QVERIFY(image.save(folder + "/" + name + ".png"));
        };
        const auto check = [&](const QString& name, QQuickItem* item) {
            QVERIFY(item);
            const auto key = name.section('-', 0, 0);
            QTRY_VERIFY(probe->frames.contains(key));
            const auto painted = QSizeF(item->property("paintedWidth").toReal(),
                                        item->property("paintedHeight").toReal());
            const auto center = item->mapToScene(item->boundingRect().center());
            const QRectF bounds((center - QPointF(painted.width(), painted.height()) / 2) * dpr, painted * dpr);
            const auto screenshot = window->grabWindow();
            const auto image = probe->frames.value(key);
            qInfo() << name << "DPR" << dpr << "request" << probe->requests[key]
                    << "returned" << image.size() << "painted pixels" << bounds;
            QCOMPARE(image.size(), probe->requests[key]);
            QCOMPARE(bounds.size().toSize(), image.size());
            QVERIFY(qAbs(bounds.x() - qRound(bounds.x())) < .01);
            QVERIFY(qAbs(bounds.y() - qRound(bounds.y())) < .01);
            save(name + "-source", image);
            const QRect pixels(bounds.topLeft().toPoint(), image.size());
            QVERIFY(screenshot.rect().contains(pixels));
            save(name + "-shown", screenshot.copy(pixels));
        };
        auto* frame = find("overlayFrame");
        check("frame-idle", frame);
        for (const auto& name : {QString("recordingStyle"), QString("loadingStyle")}) {
            auto* card = find(name);
            QVERIFY(card);
            auto* image = card->findChild<QQuickItem*>("styleImage");
            check(name == "recordingStyle" ? "peaks" : "comets", image);
        }
        if (window->isActive()) {
            QTest::mouseMove(window, center(frame));
            QTRY_COMPARE(frame->property("fade").toDouble(), 1.);
            check("frame-hover", frame);
            QTest::mouseMove(window, QPoint(3, 3));
            QTRY_COMPARE(frame->property("fade").toDouble(), 0.);
        }
        // Walk the actual rows, including read-only phase-specific options.
        // A newly added preference needs a visible row or an explicit mapping.
        auto* links = find("linkSettings");
        QVERIFY(links);
        QTest::mouseClick(window, Qt::LeftButton, {}, center(links));
        QTRY_VERIFY(find("link-overlay"));
        QTest::qWait(150);
        save("links", window->grabWindow());
        QStringList represented{"loadingOverrides"}; // Container, never a user choice.
        const auto visit = [&](auto&& self, QQuickItem* item) -> void {
            if (!item->isVisible())
                return;
            if (item->objectName().startsWith("link-")) {
                auto keys = item->property("storedKeys").value<QJSValue>().toVariant().toStringList();
                if (keys.isEmpty())
                    keys = item->property("storedKeys").toStringList();
                QVERIFY2(!keys.isEmpty(), qPrintable(item->objectName()));
                represented.append(keys);
            }
            for (auto* child : item->childItems())
                self(self, child);
        };
        visit(visit, window->contentItem());
        auto expected = kol::overlayKeys();
        expected.sort();
        represented.sort();
        QCOMPARE(represented, expected);
        for (const auto& key : kol::loadingKeys())
            QVERIFY2(represented.contains(key), qPrintable(key));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!find("link-overlay"));
        auto config = kol::defaults();
        config["style"] = "peaks";
        config["loadingStyle"] = "comets";
        config["recordingColor"] = "#23aa93,#56d778,#c0ec68";
        config["timer"] = true;
        config["preview"] = false;
        config["timerDelaySeconds"] = 0;
        kol::Overlay live;
        live.configure(config);
        live.state(kol::Dictation::State::Recording);
        live.levels({QVector<float>(28, .7f), kol::WaveWindowBytes * 12});
        QTRY_VERIFY(!live.lastFrame().isNull());
        QTest::qWait(350);
        qInfo() << "Live window" << live.size() << "DPR" << live.devicePixelRatio()
                << "backing" << live.lastFrame().size();
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "windows") {
            const auto hwnd = reinterpret_cast<HWND>(live.winId());
            RECT client{};
            QVERIFY(GetClientRect(hwnd, &client));
            qInfo() << "Native window DPI" << GetDpiForWindow(hwnd)
                    << "client pixels" << client.right << client.bottom;
            QCOMPARE(QSize(client.right, client.bottom), live.lastFrame().size());
        }
#endif
        save("live", live.lastFrame());
        QCOMPARE(live.lastFrame().size(), live.size() * live.devicePixelRatio());
        QTest::mouseMove(&live, QPoint(1, 1));
        QTest::mouseMove(&live, QPoint(live.width()/2, live.height()/2));
        QTest::qWait(370);
        save("live-hover", live.lastFrame());
        QTest::mouseMove(&live, QPoint(1, 1));
        QTest::qWait(200);
        live.state(kol::Dictation::State::Transcribing);
        QTest::qWait(430);
        save("live-loading", live.lastFrame());
        live.state(kol::Dictation::State::Idle);
        QTRY_VERIFY(!live.isVisible());
    }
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
            // Windows can clamp the client area below the requested size at
            // high DPI. Aim at the visible part of the scrolling pane.
            const auto viewport = page->mapRectToScene(page->boundingRect()).intersected(root->boundingRect());
            QVERIFY2(!viewport.isEmpty(), "Scroll pane is outside the client area");
            const QPoint point = viewport.center().toPoint();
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
        QTRY_VERIFY(find("Border width"));
        auto* pane = scrollParent(find("Border width"));
        QVERIFY(pane);
        exercise(pane, "Overlay");
        QCOMPARE(bridge.saves, 0);
    }
};
QTEST_MAIN(SettingsWindowTest)
#include "settings_window_test.moc"
