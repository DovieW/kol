#include "platform/overlay_desktops.h"
#include "core/appearance.h"
#include "core/profiles.h"
#include "desktop/overlay.h"
#include "desktop/icons.h"
#include "core/settings.h"
#include <QPainter>
#include <QScreen>
#include <QScopeGuard>
#include <QCursor>
#include <QtTest>
#include <algorithm>
#include <array>

using namespace kol;
namespace {
// Optional wall-clock probe for the same renderer and caches as the live pill.
// Keep timing out of correctness assertions and normal CI.
void measureFrames(QJsonObject prefs) {
    prefs["recordingColor"] = prefs["loadingColor"] = QStringLiteral("#23aa93,#56d778,#c0ec68");
    const OverlayDesign design(prefs);
    for (const auto dpr : {1., 2.}) {
        QImage image((design.contentSize(false) * dpr * design.scale).toSize(),
                     QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(dpr);
        for (const auto* stage : {"Recording", "Transcribing"}) {
            OverlayScene scene;
            scene.stage = stage;
            OverlayBackdrop cache;
            IndicatorMotion motion;
            std::array<qint64, 180> times;
            for (int i = -10; i < int(times.size()); ++i) {
                scene.ms = (i + 10) * 17;
                motion.advance(simulatedLevels(scene.ms), 17, 50);
                scene.audio = motion.frame();
                QElapsedTimer clock;
                clock.start();
                image.fill(Qt::transparent);
                QPainter painter(&image);
                painter.scale(design.scale, design.scale);
                drawOverlay(painter, design, scene, &cache);
                painter.end();
                if (i >= 0)
                    times[i] = clock.nsecsElapsed();
            }
            std::sort(times.begin(), times.end());
            qInfo().noquote() << prefs["style"].toString() << stage << "DPR" << dpr << "us p50"
                              << times[times.size() / 2 - 1] / 1000. << "p95"
                              << times[times.size() * 95 / 100 - 1] / 1000.;
        }
    }
}
} // namespace

class OverlayTest final : public QObject {
    Q_OBJECT
  private slots:
    void plasmaDesktops() {
        if ((!QGuiApplication::platformName().startsWith("wayland") && QGuiApplication::platformName() != "xcb") ||
            !qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("KDE"))
            QSKIP("Requires a live Plasma session");
        QStringList reports;
        Overlay pill;
        followDesktops(&pill, [&](const QString& warning) { reports.append(warning); });
        auto prefs = defaults();
        prefs["reduceMotion"] = true;
        pill.configure(prefs);
        for (int i = 0; i < 2; ++i) {
            reports.clear();
            pill.state(Dictation::State::Recording);
            QTRY_VERIFY_WITH_TIMEOUT(!reports.isEmpty(), 3000);
            QCOMPARE(reports.last(), QString{});
            pill.state(Dictation::State::Idle);
            QTRY_VERIFY(!pill.isVisible());
        }
    }
    void bundledIcons() {
        const auto assets = QDir(":/glyphs").entryList({"*.svg"}, QDir::Files);
        QVERIFY(assets.contains("settings.svg") && assets.contains("brand-openai.svg"));
        for (const auto& asset : assets) {
            const auto pix = iconImage(QFileInfo(asset).baseName(), QColor("#58a6ff"), 40);
            QCOMPARE(pix.size(), QSize(40,40));
            int coverage = 0;
            for (int x = 0; x < pix.width(); ++x)
                for (int y = 0; y < pix.height(); ++y) {
                    coverage += qAlpha(pix.pixel(x,y)) > 20;
                    if (asset.startsWith("brand-") && qAlpha(pix.pixel(x,y)) == 255)
                        QCOMPARE(pix.pixelColor(x, y), QColor("#58a6ff"));
                }
            QVERIFY2(coverage > 15 && coverage < 1600, qPrintable(asset));
        }
    }
    void pendingDeliveryYieldsToRecording() {
        Overlay pill;
        auto prefs = defaults();
        prefs["reduceMotion"] = true;
        pill.configure(prefs);
        for (const auto* issue : {"Enter", "Paste"}) {
            QJsonObject blocked{{"id", "a"}, {"state", "NeedsAttention"}, {"issue", issue}};
            QJsonObject next{{"id", "b"}, {"state", "Recording"}, {"active", true}};
            pill.queue({blocked, next}, Dictation::State::Recording);
            QCOMPARE(pill.size(), QSize(242, 62));
            blocked["active"] = true;
            next["active"] = false;
            next["state"] = "Waiting";
            pill.queue({blocked, next}, Dictation::State::NeedsAttention);
            QCOMPARE(pill.size(), QSize(368, 48));
        }
    }
    void queueControls() {
        Overlay pill;
        auto prefs = defaults();
        prefs["reduceMotion"] = true;
        pill.configure(prefs);
        QSignalSpy resolve(&pill, &Overlay::resolve);
        QSignalSpy stop(&pill, &Overlay::stop);
        QJsonObject failed{{"id", "a"}, {"state", "NeedsAttention"}, {"issue", "Screenshot"}};
        const QJsonObject recording{
            {"id", "b"}, {"state", "Recording"}, {"active", true}, {"wantsImage", true}};
        pill.queue({failed, recording}, Dictation::State::Recording);
        QCOMPARE(pill.size(), QSize(368, 108));
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(168, 20));
        QCOMPARE(resolve.last(), QVariantList({"a", "retry"}));
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(240, 20));
        QCOMPARE(resolve.last(), QVariantList({"a", "omit"}));
        QTest::mouseMove(&pill, QPoint(268, 76));
        QTRY_COMPARE(pill.cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(268, 76));
        QCOMPARE(resolve.last(), QVariantList({"b", "omit"}));
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(164, 76));
        QCOMPARE(stop.size(), 1);
        failed["active"] = true;
        pill.queue({failed, QJsonObject{{"id", "b"}, {"state", "Waiting"}}},
                   Dictation::State::NeedsAttention);
        QCOMPARE(pill.size(), QSize(368, 70));
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(330, 44));
        QCOMPARE(resolve.last(), QVariantList({"a", "skip"}));
        QSignalSpy cancelled(&pill, &Overlay::cancel);
        pill.queue(
            {QJsonObject{{"id", "crop"}, {"state", "Selecting"}, {"active", true}, {"wantsImage", true}}},
            Dictation::State::Selecting);
        QCOMPARE(pill.size(), QSize(242, 62));
        QTest::mouseMove(&pill, QPoint(205, 30));
        QTRY_COMPARE(pill.cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(205, 30));
        QCOMPARE(resolve.last(), QVariantList({"crop", "omit"}));
        QVERIFY(cancelled.isEmpty());
    }
    void skipOnlyVisiblePicker() {
        Overlay pill;
        auto prefs = defaults();
        prefs["reduceMotion"] = true;
        pill.configure(prefs);
        QSignalSpy resolve(&pill, &Overlay::resolve);
        const QJsonObject first{
            {"id", "one"}, {"state", "Transcribing"}, {"wantsImage", true}, {"active", true}};
        const QJsonObject second{{"id", "two"}, {"state", "Selecting"}, {"wantsImage", true}};
        pill.queue({first, second}, Dictation::State::Transcribing, "two");
        QCOMPARE(pill.size(), QSize(242, 84));
        QTest::mouseMove(&pill, QPoint(1, 1));
        QTest::mouseMove(&pill, QPoint(205, 52));
        QTRY_COMPARE(pill.cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(205, 52));
        QCOMPARE(resolve.size(), 1);
        QCOMPARE(resolve.takeFirst(), QVariantList({"two", "omit"}));
    }
    void failureNotice() {
        Overlay pill;
        auto prefs = defaults();
        pill.configure(prefs);
        QSignalSpy review(&pill, &Overlay::review);
        pill.state(Dictation::State::Transcribing);
        QVERIFY(pill.problem("Groq rate or quota limit reached", "failed-id"));
        QVERIFY(pill.isVisible());
        QImage frame(pill.size(), QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&frame);
        pill.paint(painter);
        painter.end();
        QVERIFY(frame.pixelColor(210, 35).alpha() > 240);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(210, 35));
        QCOMPARE(review.size(), 1);
        QCOMPARE(review.first().first().toString(), "failed-id");
        QVERIFY(!pill.isVisible());
        prefs["hoverControls"] = false;
        pill.configure(prefs);
        QVERIFY(pill.problem("Enter not sent", "second"));
        QCOMPARE(pill.size(), QSize(172, 44));
        QVERIFY(!(pill.flags() & Qt::WindowTransparentForInput));
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(151, 22));
        QVERIFY(!pill.isVisible());
        QCOMPARE(review.size(), 1);
        QVERIFY(pill.flags() & Qt::WindowTransparentForInput);
        QVERIFY(pill.problem("Error", "second"));
        pill.state(Dictation::State::Starting);
        QCOMPARE(pill.size(), QSize(242, 62));
        pill.state(Dictation::State::Idle);
        prefs["overlay"] = "off";
        pill.configure(prefs);
        QVERIFY(!pill.problem("Error", "test"));
        QVERIFY(!pill.isVisible());
    }
    void smoothOverlayHandoff() {
        QImage spinner(48, 48, QImage::Format_ARGB32_Premultiplied);
        spinner.setDevicePixelRatio(2.);
        spinner.fill(Qt::red);
        auto waveform = spinner;
        waveform.fill(Qt::blue);
        auto frame = waveform;
        blendOverlayFrames(frame, spinner, 0.);
        QCOMPARE(frame, spinner);
        frame = waveform;
        blendOverlayFrames(frame, spinner, .5);
        const auto pixel = frame.pixelColor(46, 46);
        QVERIFY(qAbs(pixel.red() - 128) <= 1);
        QVERIFY(qAbs(pixel.blue() - 128) <= 1);
        QVERIFY(pixel.alpha() >= 254);
        frame = waveform;
        blendOverlayFrames(frame, {}, .5);
        QVERIFY(qAbs(frame.pixelColor(0, 0).alpha() - 128) <= 1);
        frame = waveform;
        blendOverlayFrames(frame, spinner, 1.);
        QCOMPARE(frame, waveform);
    }
    void startupGracePeriod() {
        Overlay pill;
        pill.configure(defaults());
        using State = Dictation::State;
        pill.state(State::Starting);
        QVERIFY(!pill.isVisible());
        QTest::qWait(75);
        pill.state(State::Starting); // A queue update should not show it early.
        QVERIFY(!pill.isVisible());
        pill.state(State::Recording);
        QVERIFY(pill.isVisible());

        Overlay cancelled;
        cancelled.configure(defaults());
        cancelled.state(State::Starting);
        cancelled.state(State::Idle);
        Overlay slow;
        slow.configure(defaults());
        slow.state(State::Starting);
        QTRY_VERIFY(slow.isVisible());
        QVERIFY(!cancelled.isVisible());
        slow.state(State::Recording);
        QVERIFY(slow.isVisible());
    }
    void cursorAlreadyOnPill() {
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("Use the virtual cursor only");
        const auto saved = QCursor::pos();
        const auto restore = qScopeGuard([saved] { QCursor::setPos(saved); });
        Overlay pill;
        pill.configure(defaults());
        const QPoint point(121, 30);
        pill.state(Dictation::State::Recording);
        QCursor::setPos(pill.mapToGlobal(point));
        Overlay next;
        next.configure(defaults());
        QSignalSpy stop(&next, &Overlay::stop);
        next.state(Dictation::State::Recording);
        QEnterEvent enter(point, point, next.mapToGlobal(point));
        QCoreApplication::sendEvent(&next, &enter);
        QTest::mouseClick(&next, Qt::LeftButton, {}, point);
        QCOMPARE(stop.size(), 0);
        QCursor::setPos(next.mapToGlobal(QPoint(-5, -5)));
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(&next, &leave);
        QCoreApplication::sendEvent(&next, &enter);
        QTest::mouseClick(&next, Qt::LeftButton, {}, point);
        QCOMPARE(stop.size(), 1);
    }
    void instantHover() {
        for (int opacity : {0, 100}) {
            Overlay pill;
            auto prefs = defaults();
            prefs["overlayOpacity"] = opacity;
            pill.configure(prefs);
            QSignalSpy stop(&pill, &Overlay::stop);
            const QPoint point(121, 30);
            pill.state(Dictation::State::Recording);
            QEnterEvent enter(point, point, point);
            QCoreApplication::sendEvent(&pill, &enter);
            QCOMPARE(pill.cursor().shape(), Qt::PointingHandCursor);
            QTest::mouseClick(&pill, Qt::LeftButton, {}, point);
            QCOMPARE(stop.size(), 1);
            QEvent leave(QEvent::Leave);
            QCoreApplication::sendEvent(&pill, &leave);
            QVERIFY(pill.cursor().shape() != Qt::PointingHandCursor);
            QCoreApplication::sendEvent(&pill, &enter);
            QCOMPARE(pill.cursor().shape(), Qt::PointingHandCursor);
            pill.state(Dictation::State::Idle);
        }
    }
    void hoverLayers() {
        auto render = [](double progress, const QString& color) {
            auto prefs = defaults();
            prefs["recordingColor"] = color;
            OverlayDesign design(prefs);
            OverlayScene scene;
            scene.stage = "Recording";
            scene.controls = true;
            scene.opacity = progress;
            scene.audio = loopingLevels(300);
            QImage image(design.contentSize(false).toSize(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            drawOverlay(painter, design, scene);
            painter.end();
            return image;
        };
        for (double t : {.25, .5, .75, .5, .25}) {
            const auto a = render(t, "#ff0000"), b = render(t, "#0000ff");
            QCOMPARE(a == b, t >= .5);
            if (t != .5)
                QVERIFY(a != render(.5, "#ff0000"));
        }
    }
    void enterResetHint() {
        Overlay pill;
        auto prefs = defaults();
        prefs["reduceMotion"] = true;
        pill.configure(prefs);
        pill.setEnter(false, true);
        pill.state(Dictation::State::Recording);
        const auto normal = pill.size();
        pill.showEnterReset();
        QVERIFY(pill.height() > normal.height());
        QTRY_COMPARE(pill.size(), normal);
        pill.setEnter(true, true);
        pill.showEnterReset();
        QVERIFY(pill.height() > normal.height());
        pill.state(Dictation::State::Transcribing);
        QCOMPARE(pill.size(), normal);
        pill.state(Dictation::State::Idle);
    }
    void controls() {
        Overlay pill;
        QVERIFY(pill.flags() & Qt::WindowDoesNotAcceptFocus);
        QSignalSpy stop(&pill, &Overlay::stop);
        QSignalSpy cancel(&pill, &Overlay::cancel);
        auto prefs = defaults();
        QVERIFY(!prefs["timer"].toBool());
        QVERIFY(prefs["hoverControls"].toBool());
        prefs["scale"] = 150;
        prefs["reduceMotion"] = true;
        pill.configure(prefs);
        QCOMPARE(pill.size(), QSize(363, 93));
        pill.state(Dictation::State::Recording);
        QVERIFY(pill.isVisible());
        QTest::mouseMove(&pill, QPoint(181, 45));
        QTRY_COMPARE(pill.cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(181, 45));
        QCOMPARE(stop.size(), 1);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(91, 45));
        QCOMPARE(cancel.size(), 1);
        pill.setEnter(false, true);
        QSignalSpy enter(&pill, &Overlay::toggleEnter);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(271, 45));
        QCOMPARE(enter.size(), 1);
        pill.state(Dictation::State::Transcribing);
        QTest::mouseMove(&pill, QPoint(271, 45));
        QCOMPARE(stop.size(), 1);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(271, 45));
        QCOMPARE(enter.size(), 2);
        pill.setEnter(true, false);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(271, 45));
        QCOMPARE(enter.size(), 2);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(181, 46));
        QCOMPARE(cancel.size(), 2);
        pill.state(Dictation::State::Idle);
        QVERIFY(!pill.isVisible());
        prefs["hoverControls"] = false;
        pill.configure(prefs);
        pill.state(Dictation::State::Recording);
        QTest::mouseMove(&pill, QPoint(242, 45));
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(242, 45));
        QCOMPARE(stop.size(), 1);
        pill.state(Dictation::State::Idle);
        prefs["overlay"] = "off";
        pill.configure(prefs);
        pill.state(Dictation::State::Starting);
        QVERIFY(!pill.isVisible());
    }
    void quietStartup() {
        auto prefs = defaults();
        QVERIFY(OverlayDesign(prefs).label("Starting", {}).isEmpty());
        prefs["statusWords"] = true;
        QVERIFY(!OverlayDesign(prefs).label("Starting", {}).isEmpty());
    }
    void crowdedIndicators() {
        auto prefs = defaults();
        prefs["timer"] = prefs["loadingTimer"] = true;
        prefs["recordingDot"] = prefs["loadingSpinner"] = true;
        prefs["statusWords"] = true;
        prefs["statusStages"] = QJsonArray{"Recording", "Transcribing", "Receiving"};
        OverlayScene scene;
        scene.duration = 7322000;
        scene.ms = 300;
        scene.audio = loopingLevels(scene.ms);
        const auto render = [&](const QString& style) {
            prefs["style"] = prefs["loadingStyle"] = style;
            const OverlayDesign design(prefs);
            QImage frame(design.contentSize(false).toSize(), QImage::Format_ARGB32_Premultiplied);
            frame.fill(Qt::transparent);
            QPainter painter(&frame);
            drawOverlay(painter, design, scene);
            painter.end();
            return frame;
        };
        for (const auto stage : {"Recording", "Transcribing", "Receiving"}) {
            scene.stage = stage;
            for (const bool attached : {false, true}) {
                scene.attached = attached;
                QVERIFY(render("studio") != render("wave"));
            }
        }
    }
    void loadingSmoothness() {
        auto prefs = defaults();
        prefs["loadingOverrides"] = QJsonObject{{"visualSmoothness", 95}};
        QCOMPARE(validate(prefs), QString{});
        const int smoothing = loadingValues(prefs)["visualSmoothness"].toInt();
        QCOMPARE(smoothing, 95);
        QCOMPARE(prefs["visualSmoothness"].toInt(), 35);
        QVERIFY(loopingLevels(300, smoothing).bars != loopingLevels(300, 0).bars);
        QCOMPARE(loopingLevels(300, smoothing).bars, loopingLevels(3300, smoothing).bars);
        prefs["loadingOverrides"] = QJsonObject{{"visualSmoothness", 110}};
        QVERIFY(!validate(prefs).isEmpty());
    }
    void timerDelay() {
        auto prefs = defaults();
        prefs["timer"] = prefs["loadingTimer"] = true;
        const OverlayDesign design(prefs);
        QVERIFY(!design.indicators(true, false, 14999).timer);
        QVERIFY(design.indicators(true, false, 15000).timer);
        QVERIFY(design.indicators(false, false, 900).timer);
        prefs["timerDelaySeconds"] = 0;
        QVERIFY(OverlayDesign(prefs).indicators(true, false, 0).timer);
        prefs["timerDelaySeconds"] = 3601;
        QVERIFY(!validate(prefs).isEmpty());
    }
    void staticLoading() {
        auto prefs = defaults();
        prefs["hoverControls"] = false;
        prefs["loadingMeter"] = false;
        prefs["loadingTimer"] = true;
        const auto duration = OverlayDesign(prefs).indicators(false, false);
        QVERIFY(duration.timer && !duration.meter && !duration.marker);
        prefs["loadingTimer"] = false;
        const OverlayDesign plain(prefs);
        QVERIFY(!plain.indicators(false, true).marker);
        QVERIFY(plain.indicators(false, false).marker); // Avoid a blank overlay.
        prefs["loadingSpinner"] = true;
        QVERIFY(OverlayDesign(prefs).indicators(false, true).marker);
        prefs["loadingTimer"] = true;
        // Optional measurement on a real surface. Compositor activity varies
        // across platforms, so keep the counts out of pass/fail assertions.
        if (!qEnvironmentVariableIsSet("KOL_MEASURE_OVERLAY"))
            return;
        struct Counter : QObject {
            int frames = 0;
            bool eventFilter(QObject*, QEvent* event) override {
                if (event->type() == QEvent::UpdateRequest)
                    ++frames;
                return false;
            }
        } counter;
        Overlay pill;
        pill.installEventFilter(&counter);
        for (const auto spinner : {false, true}) {
            prefs["loadingSpinner"] = spinner;
            pill.configure(prefs);
            pill.state(Dictation::State::Transcribing);
            QVERIFY(QTest::qWaitForWindowExposed(&pill));
            QTest::qWait(100);
            counter.frames = 0;
            QTest::qWait(1000);
            qInfo() << "Loading time, spinner" << spinner << "update requests in 1s" << counter.frames;
        }
    }
    void skipKeepsRecoveryFrame() {
        Overlay pill;
        pill.configure(defaults());
        QJsonObject job{{"id", "first"}, {"state", "NeedsAttention"}, {"issue", "Paste"}, {"active", true}};
        pill.queue({job}, Dictation::State::NeedsAttention);
        QVERIFY(QTest::qWaitForWindowExposed(&pill));
        const auto size = pill.size();
        QCOMPARE(size, QSize(368, 48));
        job["state"] = "Cancelling";
        pill.queue({job}, Dictation::State::Cancelling);
        pill.state(Dictation::State::Idle);
        QCOMPARE(pill.size(), size);
        QImage image(size, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&image);
        pill.paint(painter);
        painter.end();
        QVERIFY(image.pixelColor(332, 20).alpha() > 0);
        QTRY_VERIFY(!pill.isVisible());
    }
    void trashDismissesWithoutAnotherAnimation_data() {
        QTest::addColumn<bool>("queued");
        QTest::newRow("single") << false;
        QTest::newRow("queued") << true;
    }
    void trashDismissesWithoutAnotherAnimation() {
        QFETCH(bool, queued);
        Overlay pill;
        auto prefs = defaults();
        prefs["statusWords"] = true;
        pill.configure(prefs);
        QJsonObject job{{"id", "first"}, {"state", "Recording"}, {"active", true}};
        QJsonArray jobs;
        if (queued)
            jobs.append(QJsonObject{{"id", "previous"}, {"state", "Transcribing"}});
        jobs.append(job);
        pill.queue(jobs, Dictation::State::Recording);
        QVERIFY(QTest::qWaitForWindowExposed(&pill));
        connect(&pill, &Overlay::cancel, &pill, [&] {
            job["state"] = "Cancelling";
            jobs.replace(jobs.size() - 1, job);
            pill.queue(jobs, Dictation::State::Cancelling);
        });
        const QPoint trash(61, queued ? 52 : 30);
        QTest::mouseMove(&pill, {1, 1});
        QTest::mouseMove(&pill, trash);
        QTRY_COMPARE(pill.cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, trash);
        QCOMPARE(job["state"].toString(), QString("Cancelling"));
        // No Idle notification yet. Audio shutdown can take several seconds.
        QTRY_VERIFY(!pill.isVisible());
        if (queued) {
            pill.queue({QJsonObject{{"id", "previous"}, {"state", "Transcribing"}, {"active", true}}},
                       Dictation::State::Transcribing);
            QVERIFY(pill.isVisible());
            QCOMPARE(pill.size(), QSize(242, 62));
        }
    }
    void exitFrame() {
        Overlay pill;
        auto prefs = defaults();
        prefs["preview"] = true;
        pill.configure(prefs);
        pill.state(Dictation::State::Transcribing);
        pill.preview("sample");
        QVERIFY(QTest::qWaitForWindowExposed(&pill));
        const auto capture = [&] {
            QImage image(pill.size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::magenta);
            QPainter painter(&image);
            pill.paint(painter);
            painter.end();
            return image;
        };
        pill.state(Dictation::State::Idle);
        QVERIFY(pill.isVisible());
        QCOMPARE(pill.size(), QSize(242, 98));
        const auto first = capture();
        QVERIFY(first.pixelColor(121, 17).alpha() > 0);
        QVERIFY(first.pixelColor(121, 66).alpha() > 0);
        QTRY_VERIFY(!pill.isVisible());
        QImage blank(pill.size(), QImage::Format_ARGB32_Premultiplied);
        blank.fill(Qt::transparent);
        QCOMPARE(capture(), blank);
        pill.state(Dictation::State::Recording);
        QVERIFY(QTest::qWaitForWindowExposed(&pill));
        pill.state(Dictation::State::Idle);
        pill.state(Dictation::State::Starting);
        QVERIFY(!pill.isVisible());
        pill.state(Dictation::State::Recording);
        QVERIFY(pill.isVisible());
        QVERIFY(capture() != blank);
    }
    void transcript() {
        Overlay pill;
        auto prefs = defaults();
        QVERIFY(!prefs["preview"].toBool());
        pill.configure(prefs);
        pill.state(Dictation::State::Transcribing);
        pill.preview("private");
        QCOMPARE(pill.size(), QSize(242, 62));
        prefs["preview"] = true;
        pill.configure(prefs);
        pill.state(Dictation::State::Recording);
        QSignalSpy stop(&pill, &Overlay::stop);
        pill.preview(QString::fromUtf8("שלום עולם · hello"));
        QCOMPARE(pill.size(), QSize(242, 98));
        if (qEnvironmentVariableIsSet("KOL_RENDER_DIR")) {
            QImage frame(pill.size(), QImage::Format_ARGB32_Premultiplied);
            frame.fill(Qt::transparent);
            QPainter painter(&frame);
            pill.paint(painter);
            painter.end();
            QVERIFY(frame.save(qEnvironmentVariable("KOL_RENDER_DIR") + "/preview.png"));
        }
        QTest::mouseMove(&pill, QPoint(121, 66));
        QTRY_COMPARE(pill.cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(121, 66));
        QCOMPARE(stop.size(), 1);
        pill.state(Dictation::State::Idle);
        QTRY_VERIFY(!pill.isVisible());
        QCOMPARE(pill.size(), QSize(242, 62));
        auto p = defaults();
        p["preview"] = false;
        pill.configure(p);
        pill.state(Dictation::State::Cleaning);
        pill.preview("draft");
        QCOMPARE(pill.size(), QSize(242, 62));
    }
    void switchDesigns() {
        auto prefs = defaults();
        prefs["reduceMotion"] = true;
        prefs["loadingOverrides"] = QJsonObject{{"scale", 140}, {"overlayHeight", 200},
                                                {"overlay", "topRight"}, {"preview", true},
                                                {"pillShape", "ticket"}, {"hoverControls", false}};
        prefs["loadingSpinner"] = true;
        Overlay pill;
        pill.configure(prefs);
        for (int repeat = 0; repeat < 2; ++repeat) {
            pill.state(Dictation::State::Starting);
            QCOMPARE(pill.size(), QSize(242, 62));
            pill.state(Dictation::State::Recording);
            QVERIFY(!(pill.flags() & Qt::WindowTransparentForInput));
            pill.state(Dictation::State::Transcribing);
            QCOMPARE(pill.size(), QSize(339, 124));
            QVERIFY(pill.flags() & Qt::WindowTransparentForInput);
            pill.preview("Hi");
            QCOMPARE(pill.size(), QSize(339, 174));
            pill.state(Dictation::State::Cleaning);
            QCOMPARE(pill.size(), QSize(339, 174));
            pill.state(Dictation::State::Idle);
        }
        prefs["loadingOverrides"] = QJsonObject{{"overlay", "off"}};
        pill.configure(prefs);
        pill.state(Dictation::State::Recording);
        QVERIFY(pill.isVisible());
        pill.state(Dictation::State::Transcribing);
        QVERIFY(!pill.isVisible());
        prefs["overlay"] = "off";
        prefs["loadingOverrides"] = QJsonObject{{"overlay", "top"}};
        pill.configure(prefs);
        pill.state(Dictation::State::Recording);
        QVERIFY(!pill.isVisible());
        pill.state(Dictation::State::Transcribing);
        QVERIFY(pill.isVisible());
    }
    void scrollCaption() {
        auto prefs = defaults();
        prefs["preview"] = true;
        prefs["hoverControls"] = false;
        prefs["reduceMotion"] = true;
        prefs["overlay"] = "top";
        const OverlayDesign design(prefs);
        const auto shortLine = design.caption("Hello");
        QVERIFY(shortLine.pill.width() < design.body().width() / 2);
        QCOMPARE(shortLine.overflow, 0.);
        QCOMPARE(shortLine.pill.center().x(), design.body().center().x());
        QVERIFY(shortLine.pill.bottom() < design.offset(true).y());
        const auto longLine = design.caption(captionSample.repeated(3));
        QVERIFY(longLine.pill.width() <= design.body().width());
        QVERIFY(longLine.overflow > 0);
        for (const auto& words : {captionSample.repeated(3), QStringLiteral("שלום עולם ").repeated(12)}) {
            Overlay pill;
            pill.configure(prefs);
            pill.state(Dictation::State::Recording);
            const auto width = pill.width();
            pill.preview(words);
            QCOMPARE(pill.width(), width);
            QVERIFY(!(pill.flags() & Qt::WindowTransparentForInput));
            const auto frame = [&] {
                QImage image(pill.size(), QImage::Format_ARGB32_Premultiplied);
                QPainter painter(&image);
                pill.paint(painter);
                painter.end();
                return image;
            };
            const auto scroll = [&](QPoint pixels, QPoint angles) {
                const auto center = longLine.pill.center();
                QWheelEvent event(center, center, pixels, angles, {}, {}, Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(&pill, &event);
                QVERIFY(event.isAccepted());
            };
            const auto tail = frame();
            scroll({}, {0, 120});
            const auto earlier = frame();
            QVERIFY(tail != earlier);
            QCOMPARE(tail.copy(0, 36, width, 62), earlier.copy(0, 36, width, 62));
            scroll({-60, 0}, {});
            QCOMPARE(frame(), tail);
            pill.preview("Done");
            QVERIFY(pill.flags() & Qt::WindowTransparentForInput);
            pill.state(Dictation::State::Idle);
        }
    }
    void exampleAudioEnvironments() {
        int previous = -1;
        for (int environment = 0; environment < 4; ++environment) {
            const auto levels = previewLevels(environment);
            QCOMPARE(levels, previewLevels(environment));
            QVERIFY(levels.size() > 500 && levels.size() <= 1024);
            int total = 0;
            for (const auto& sample : levels) {
                QVERIFY(sample.toInt(-1) >= 0 && sample.toInt() <= 255);
                total += sample.toInt();
            }
            QVERIFY(total > previous);
            previous = total;
        }
    }
    void speechMotion() {
        IndicatorMotion motion;
        const Levels loud{{1.f, 1.f, 1.f}, 0}, quiet{{0.f, 0.f, 0.f}, 0};
        motion.advance(loud, 16, 50);
        const auto& frame = motion.frame();
        QVERIFY(frame.amplitude > 0 && frame.amplitude < .05f);
        QVERIFY(frame.peak > frame.amplitude && frame.peak < .1f);
        for (int i = 0; i < 30; ++i)
            motion.advance(loud, 16, 50);
        QVERIFY(frame.amplitude > .95f);
        QVERIFY(frame.bars.first() > .95f);
        motion.advance(quiet, 16, 50);
        QVERIFY(frame.amplitude > .9f && frame.peak > .9f);
        motion.advance({}, 16, 50);
        QVERIFY(frame.amplitude > .85f && frame.bars.first() > .85f);
        for (int i = 0; i < 60; ++i)
            motion.advance(quiet, 16, 50);
        QVERIFY(frame.amplitude < .05f && frame.peak < .05f);
        QVERIFY(frame.bars.first() < .05f);
    }
    void rapidSpeech() {
        const auto movement = [](int smoothness) {
            IndicatorMotion motion;
            float distance = 0;
            for (int i = 0; i < 120; ++i) {
                // Alternating high and low peaks every other repaint.
                const auto before = motion.frame().peak;
                motion.advance({{i % 4 < 2 ? 1.f : 0.f}, 0}, 17, smoothness);
                distance += qAbs(motion.frame().peak - before);
            }
            return distance;
        };
        const auto balanced = movement(50);
        QVERIFY(balanced < movement(0) / 4);
        QVERIFY(balanced > movement(100));

        IndicatorMotion syllable;
        syllable.advance({{1.f}, 0}, 120, 50);
        QVERIFY(syllable.frame().peak > .65f);
        syllable.advance({{0.f}, 0}, 200, 50);
        QVERIFY(syllable.frame().peak > .3f && syllable.frame().peak < .5f);
    }
    void waveformMotion() {
        const Levels peak{{0.f, 1.f, 0.f}, 0};
        IndicatorMotion fast, slow;
        fast.advance(peak, 16, 50);
        const float first = fast.frame().bars[1];
        QVERIFY(first > fast.frame().bars[0] && first < .3f);
        fast.advance(peak, 16, 50);
        slow.advance(peak, 32, 50);
        QVERIFY(fast.frame().bars[1] > first); // Continue moving between audio buffers.
        QVERIFY(qAbs(fast.frame().bars[1] - slow.frame().bars[1]) < .00001f);
        QVERIFY(qAbs(fast.frame().peak - slow.frame().peak) < .00001f);
        QVERIFY(qAbs(fast.frame().amplitude - slow.frame().amplitude) < .00001f);
        for (int i = 0; i < 6; ++i)
            fast.advance({{0.f, 0.f, 0.f}, 0}, 16, 50);
        slow.advance({{0.f, 0.f, 0.f}, 0}, 96, 50);
        QVERIFY(qAbs(fast.frame().bars[1] - slow.frame().bars[1]) < .00001f);
        QVERIFY(qAbs(fast.frame().peak - slow.frame().peak) < .00001f);
        QVERIFY(qAbs(fast.frame().amplitude - slow.frame().amplitude) < .00001f);
    }
    void smoothnessRange() {
        const Levels peak{{0.f, 1.f, 0.f, 0.f}, 0};
        IndicatorMotion raw;
        raw.advance(peak, 0, 0);
        QCOMPARE(raw.frame().bars, peak.bars);
        QCOMPARE(raw.frame().peak, 1.f);
        QCOMPARE(raw.frame().amplitude, .5f);
        auto previous = raw.frame();
        for (int value = 5; value <= 100; value += 5) {
            IndicatorMotion motion;
            motion.advance(peak, 48, value);
            const auto& frame = motion.frame();
            QVERIFY(frame.peak > 0 && frame.peak < previous.peak);
            QVERIFY(frame.amplitude > 0 && frame.amplitude < previous.amplitude);
            QVERIFY(frame.bars[1] > 0 && frame.bars[1] < previous.bars[1]);
            previous = frame;
            motion.advance(peak, 0, 0); // Moving the slider to zero takes effect immediately.
            QCOMPARE(frame.bars, peak.bars);
            QCOMPARE(frame.peak, 1.f);
        }
    }
    void speechFollowsScrollingWindow() {
        const Levels initial{{0.f, 0.f, 1.f, 0.f}, WaveWindowBytes};
        const Levels input{{0.f, 1.f, 0.f, 0.f}, WaveWindowBytes + WaveWindowBytes / 4};
        IndicatorMotion motion;
        motion.advance(initial, 0, 0);
        motion.advance(input, 16, 50);
        const auto& display = motion.frame();
        // Follow the shifted peak, but ease each pixel into place over multiple paints.
        QVERIFY(display.bars[1] > .3f && display.bars[1] < .5f);
        QVERIFY(display.bars[2] > .5f);
        motion.advance(input, 80, 50);
        QVERIFY(display.bars[1] > .8f);
        QVERIFY(display.bars[2] < .2f);
        QVERIFY(display.bars[0] < .2f);
        const auto trace = [&](int time) {
            QImage image(144, 32, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            drawIndicator(painter, "scope", {2, 2, 140, 28}, time, &display, "#48bc78");
            return image;
        };
        QVERIFY(trace(0) != trace(125));
        QCOMPARE(trace(0), trace(3000));
    }
    void recordingStyles() {
        const Levels loud{QVector<float>(28, 1.f), WaveWindowBytes};
        IndicatorMotion raw, balanced, smooth;
        raw.advance(loud, 90, 0);
        balanced.advance(loud, 90, 50);
        smooth.advance(loud, 90, 100);
        for (const auto& style : indicatorStyles) {
            const auto render = [&](const IndicatorMotion& motion) {
                QImage image(164, 32, QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QPainter painter(&image);
                painter.setRenderHint(QPainter::Antialiasing);
                drawIndicator(painter, style, {2, 2, 160, 28}, 0, &motion.frame(), "#48bc78");
                return image;
            };
            QVERIFY2(render(raw) != render(balanced), qPrintable(style));
            QVERIFY2(render(smooth) != render(balanced), qPrintable(style));
        }
    }
    void liveMotion() {
        // Dots and the level meter used to repaint only when a new buffer arrived.
        for (const auto* style : {"dots", "level"}) {
            Overlay pill;
            auto prefs = defaults();
            prefs["style"] = style;
            prefs["hoverControls"] = false;
            prefs["visualSmoothness"] = 0;
            pill.configure(prefs);
            QJsonObject job{{"id", "first"}, {"state", "Recording"}, {"active", true}};
            pill.queue({job}, Dictation::State::Recording);
            QVERIFY(QTest::qWaitForWindowExposed(&pill));
            const auto capture = [&] {
                QImage image(pill.size(), QImage::Format_ARGB32_Premultiplied);
                QPainter painter(&image);
                pill.paint(painter);
                painter.end();
                return image;
            };
            const auto silent = capture();
            const Levels loud{QVector<float>(28, 1.f), WaveWindowBytes};
            pill.levels(loud);
            QTRY_VERIFY(capture() != silent);
            const auto full = capture();

            prefs["visualSmoothness"] = 100;
            pill.configure(prefs);
            pill.levels({QVector<float>(28, 0.f), WaveWindowBytes});
            QTRY_VERIFY(capture() != full);
            const auto falling = capture();
            QVERIFY(falling != silent);
            QTRY_VERIFY(capture() != falling);
            QVERIFY(capture() != silent);

            job["id"] = "second";
            pill.queue({job}, Dictation::State::Recording);
            QCOMPARE(capture(), silent);
            pill.suppress(true);
            QVERIFY(!pill.isVisible());
            pill.levels(loud);
            pill.suppress(false);
            QTRY_VERIFY(capture() != silent);
            prefs["reduceMotion"] = true;
            pill.configure(prefs);
            QVERIFY(capture() != silent); // Still reactive to speech.
            pill.levels({QVector<float>(28,0.f),WaveWindowBytes*2});
            const auto last=capture();
            QTRY_VERIFY(capture()!=last);
            pill.state(Dictation::State::Idle);
            QVERIFY(!pill.isVisible());
        }
    }
    void physicalFrame() {
        Overlay pill;
        auto prefs = defaults();
        prefs["style"] = "wave";
        prefs["loadingStyle"] = "sine";
        prefs["pillShape"] = "capsule";
        prefs["scale"] = 95;
        prefs["timer"] = true;
        prefs["timerDelaySeconds"] = 0;
        pill.configure(prefs);
        pill.state(Dictation::State::Recording);
        pill.levels({QVector<float>(28, .7f), WaveWindowBytes * 12});
        QTRY_VERIFY(!pill.lastFrame().isNull());
        const auto ratio = pill.devicePixelRatio();
        QCOMPARE(pill.lastFrame().devicePixelRatio(), ratio);
        QCOMPARE(pill.lastFrame().size(), pill.size() * ratio);
        qInfo() << "Overlay logical" << pill.size() << "DPR" << ratio << "pixels" << pill.lastFrame().size();
        const QImage before = pill.lastFrame();
        pill.state(Dictation::State::Transcribing);
        QTRY_VERIFY(pill.lastFrame() != before);
        QCOMPARE(pill.lastFrame().size(), pill.size() * ratio);
        pill.state(Dictation::State::Idle);
    }
    void displayChangeWhileVisible() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        Overlay pill;
        auto prefs = defaults();
        prefs["scale"] = 100;
        prefs["overlay"] = "bottom";
        prefs["style"] = "peaks";
        prefs["loadingStyle"] = "comets";
        pill.example(prefs, "Recording", {10, 90, 30});
        QTRY_VERIFY(!pill.lastFrame().isNull());
        const auto changeScale = [&] {
            const auto original = pill.size();
            QEvent change(QEvent::DevicePixelRatioChange);
            QCoreApplication::sendEvent(&pill, &change);
            // Simulate the native resize arriving after the Qt notification.
            pill.setGeometry(QRect({7, 9}, original + QSize(48, 12)));
            QTRY_COMPARE(pill.size(), original);
            const auto origin = overlayOrigin(pill.screen()->availableGeometry(), original, "bottom", 22);
            QTRY_VERIFY((pill.geometry().topLeft() - origin).manhattanLength() <= 2);
        };
        changeScale();
        QTRY_COMPARE(pill.lastFrame().size(), pill.size() * pill.devicePixelRatio());
        pill.example(prefs, "Transcribing", {});
        changeScale();
        pill.closeExample();
        QVERIFY(pill.problem("Enter not sent", "test"));
        changeScale();
        QCOMPARE(pill.size(), QSize(172, 44));
        pill.state(Dictation::State::Idle);
        QTRY_VERIFY(!pill.isVisible());
#endif
    }
    void smoothnessSettings() {
        QTemporaryDir root;
        QFile file(root.filePath("settings.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"style":"dots","loadingStyle":"prism","visualSensitivity":135})");
        file.close();
        Settings prefs(root.path());
        QCOMPARE(prefs.load(), QString{});
        QCOMPARE(prefs.values()["visualSmoothness"].toInt(), 35);
        const auto request = requestSnapshot(prefs.values());
        QCOMPARE(prefs.update({{"visualSmoothness", 50}}), QString{});
        Settings existing(root.path());
        QCOMPARE(existing.load(), QString{});
        QCOMPARE(existing.values()["visualSmoothness"].toInt(), 50);
        for (int value : {0, 100, 65})
            QCOMPARE(prefs.update({{"visualSmoothness", value}}), QString{});
        for (double invalid : {-5., 105., 42., 99.5})
            QVERIFY(!prefs.update({{"visualSmoothness", invalid}}).isEmpty());
        Settings saved(root.path());
        QCOMPARE(saved.load(), QString{});
        QCOMPARE(saved.values()["visualSmoothness"].toInt(), 65);
        QCOMPARE(saved.values()["visualSensitivity"].toInt(), 135);
        QCOMPARE(saved.values()["style"].toString(), QString("dots"));
        QCOMPARE(saved.values()["loadingStyle"].toString(), QString("prism"));
        QCOMPARE(requestSnapshot(saved.values()), request);
    }
    void accentSettings() {
        QTemporaryDir root;
        QFile file(root.filePath("settings.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"colorfulIndicators":true})");
        file.close();
        Settings prefs(root.path());
        QCOMPARE(prefs.load(), QString{});
        QCOMPARE(prefs.values()["recordingColor"].toString(), QString("#77d9eb,#58a6ff,#aa9aff"));
        QCOMPARE(prefs.update({{"accentColor", "#129864"}, {"recordingColor", ""},
                               {"loadingColor", "#ffffff,#aa00ff"}}), QString{});
        QVERIFY(!prefs.update({{"accentColor", "invalid"}}).isEmpty());
        QVERIFY(!prefs.update({{"loadingColor", "#abcdef,"}}).isEmpty());
        Settings saved(root.path());
        QCOMPARE(saved.load(), QString{});
        QCOMPARE(saved.values(), prefs.values());
    }
    void indicators() {
        auto prefs = defaults();
        QCOMPARE(prefs["loadingStyle"].toString(), QString("ribbon"));
        QVERIFY(!prefs["statusWords"].toBool());
        for (const auto& style : indicatorStyles) {
            prefs["style"] = prefs["loadingStyle"] = style;
            QCOMPARE(validate(prefs), QString{});
            const auto frame = [style](int time, bool colorful = false) {
                QImage image(144, 32, QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QPainter painter(&image);
                drawIndicator(painter, style, {2, 2, 140, 28}, time, nullptr, colorful ? "#77d9eb,#58a6ff,#aa9aff" : "#58a6ff");
                painter.end();
                return image;
            };
            QVERIFY2(frame(0) != frame(0, true), qPrintable(style));
            QVERIFY(frame(0) != frame(750));
            QCOMPARE(frame(0), frame(3000));
            if (qEnvironmentVariableIsSet("KOL_MEASURE_OVERLAY"))
                measureFrames(prefs);
        }
    }
    void coverageRendering() {
        IndicatorCache cache;
        IndicatorFrame audio{{.45f, .89f, .1f, .98f, .09f, .52f}, .67f, .98f};
        for (const auto style : {"waterfall", "fountain", "braid", "ribbon", "wave", "sine", "pulse",
                                 "radial", "scope", "ripples", "echo", "line", "fireflies", "comets", "stars"}) {
            for (const auto dpr : {1., 1.25, 1.5, 2.}) {
                for (const auto scale : {.6, .75, 1., 1.6}) {
                    const auto render = [&](IndicatorCache* layer, int time, const IndicatorFrame* signal) {
                        QImage image(QSize(260, 64) * dpr, QImage::Format_ARGB32_Premultiplied);
                        image.setDevicePixelRatio(dpr);
                        image.fill(Qt::transparent);
                        QPainter painter(&image);
                        painter.setRenderHint(QPainter::Antialiasing);
                        painter.translate(35.25, 29.75);
                        painter.scale(1., scale);
                        drawIndicator(painter, style, {0, -12.5, 184, 25}, time, signal,
                                      "#23aa93,#56d778,#c0ec68", 100, false, layer);
                        painter.end();
                        return image;
                    };
                    const auto first = render(&cache, 205, &audio);
                    QVERIFY(!cache.coverage.isNull());
                    const auto* pixels = cache.coverage.constBits();
                    // Wave follows only the audio. Move a peak as well as time.
                    audio.bars[1] = 1.f - audio.bars[1];
                    const auto next = render(&cache, 578, &audio);
                    QVERIFY(first != next);
                    QVERIFY(cache.coverage.constBits() == pixels);
                    const auto direct = render(nullptr, 578, &audio);
                    // Analytic coverage differs slightly at the edges of
                    // discs and strokes. Compare every channel to Qt paths.
                    qint64 error = 0, energy = 0;
                    for (int i = 0; i < next.sizeInBytes(); ++i) {
                        error += qAbs(int(next.constBits()[i]) - int(direct.constBits()[i]));
                        energy += direct.constBits()[i];
                    }
                    QVERIFY2(error * 5 < energy, qPrintable(QString("%1 @%2 x %3, difference %4/%5")
                              .arg(style).arg(dpr).arg(scale).arg(error).arg(energy)));
                    const auto loading = render(&cache, 1500, nullptr);
                    QVERIFY(loading != next);
                    QCOMPARE(render(&cache, 4500, nullptr), loading);
                }
            }
        }
    }
    void gridRendering_data() {
        QTest::addColumn<QString>("style");
        QTest::newRow("Studio") << QStringLiteral("studio");
        QTest::newRow("Level") << QStringLiteral("level");
    }
    void gridRendering() {
        QFETCH(QString, style);
        IndicatorCache cache;
        IndicatorFrame audio;
        QString palette = "#23aa93,#56d778,#c0ec68";
        const auto render = [&](IndicatorCache* layer, qreal ratio, qreal scale) {
            QImage image(QSize(300, 64) * ratio, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(ratio);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.translate(35.25, 29.75);
            painter.scale(scale, scale);
            drawIndicator(painter, style, {0, -12.5, 184, 25}, 0, &audio, palette, 100, false, layer);
            painter.end();
            return image;
        };
        for (const auto ratio : {1., 1.25, 1.5, 2.}) {
            for (const auto scale : {.75, 1., 1.125}) {
                audio.bars = {1.f, .5f, .1f, 0.f, .3f, .89f, .99f};
                audio.peak = .52f;
                auto first = render(&cache, ratio, scale);
                auto key = cache.grid.cells.cacheKey();
                QVERIFY(key);
                const auto direct = render(nullptr, ratio, scale);
                // Alpha rounding may differ between native vector fills and
                // blending the cached pixels. Compare coverage, including gaps.
                qint64 error = 0;
                for (int y = 0; y < first.height(); ++y)
                    for (int x = 0; x < first.width(); ++x)
                        error += qAbs(qAlpha(first.pixel(x, y)) - qAlpha(direct.pixel(x, y)));
                QVERIFY(error < first.width() * first.height() / 2);
                audio.peak = 0;
                audio.bars.fill(0.f);
                const auto quiet = render(&cache, ratio, scale);
                QVERIFY(first != quiet);
                QCOMPARE(cache.grid.cells.cacheKey(), key);
                palette = palette.contains(',') ? "#e75a70" : "#23aa93,#56d778,#c0ec68";
                audio.peak = .87f;
                QVERIFY(quiet != render(&cache, ratio, scale));
                QVERIFY(cache.grid.cells.cacheKey() != key);
            }
        }
        QCOMPARE(render(&cache, 1., .6), render(nullptr, 1., .6));
    }
    void cachedRendering() {
        OverlayBackdrop cache;
        OverlayScene scene;
        scene.stage = "Recording";
        scene.words = "Transcript";
        const auto render = [&](QJsonObject prefs, OverlayBackdrop* layer, double dpr = 1.) {
            const OverlayDesign design(prefs);
            QImage image(QSize(500, 150) * dpr, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.translate(8.25, 3.5);
            painter.scale(design.scale, design.scale);
            drawOverlay(painter, design, scene, layer);
            painter.end();
            return image;
        };
        auto prefs = defaults();
        prefs["scale"] = 105;
        for (const auto dpr : {1., 1.25, 2.}) {
            for (const auto& shape : overlayShapes) {
                prefs["pillShape"] = shape;
                QCOMPARE(render(prefs, &cache, dpr), render(prefs, nullptr, dpr));
                const auto key = cache.pixels.cacheKey();
                scene.ms += 90;
                scene.audio.bars = simulatedLevels(scene.ms).bars;
                scene.audio.amplitude = 1.f - scene.audio.amplitude;
                QCOMPARE(render(prefs, &cache, dpr), render(prefs, nullptr, dpr));
                QCOMPARE(cache.pixels.cacheKey(), key);
            }
        }
        prefs["pillShape"] = "capsule";
        const auto before = render(prefs, &cache);
        scene.words = "A changed line";
        const auto next = render(prefs, &cache);
        QVERIFY(next != before);
        QCOMPARE(next, render(prefs, nullptr));
        prefs["overlayOpacity"] = 12;
        QCOMPARE(render(prefs, &cache), render(prefs, nullptr));
    }
    void transparentFillKeepsBorder() {
        auto prefs = defaults();
        prefs["overlayOpacity"] = 0;
        prefs["overlayShadow"] = true;
        prefs["borderWidth"] = 2;
        prefs["borderOpacity"] = 100;
        OverlayScene scene;
        scene.stage = "Recording";
        QImage image(242, 62, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        drawOverlay(painter, OverlayDesign(prefs), scene);
        painter.end();
        QCOMPARE(qAlpha(image.pixel(121, 13)), 0);
        QVERIFY(qAlpha(image.pixel(121, 5)) > 0);
    }
    void decayToSilence() {
        IndicatorMotion motion;
        const Levels loud{QVector<float>(28, 1.f), WaveWindowBytes};
        const Levels silent{QVector<float>(28, 0.f), WaveWindowBytes * 2};
        QVERIFY(motion.atRest());
        motion.advance(loud, 80, 50);
        QVERIFY(!motion.atRest());
        motion.advance(silent, 20, 50);
        QVERIFY(!motion.atRest());
        motion.advance(silent, 3000, 50);
        QVERIFY(motion.atRest());
        motion.advance(loud, 17, 50);
        QVERIFY(!motion.atRest());
        QVERIFY(motion.frame().peak < .2f);
        const auto loop = simulatedLevels(125, {0, 255});
        QCOMPARE(loop.bars.size(), 28);
        QCOMPARE(loop.bars[0], .5f);
        QCOMPARE(loop.bars[1], .5f);
    }
    void overlayCatalog() {
        auto prefs = defaults();
        QCOMPARE(prefs["overlaySpeed"].toInt(), 155);
        QCOMPARE(loadingValues(prefs)["overlaySpeed"].toInt(), 250);
        QCOMPARE(prefs["overlayBorder"].toString(), "#48bc78");
        QCOMPARE(loadingValues(prefs)["overlayBorder"].toString(), "#ff785f");
        prefs["overlaySpeed"] = 500;
        prefs["loadingOverrides"] = QJsonObject{{"overlaySpeed", 500}};
        QCOMPARE(validate(prefs), QString{});
        prefs["overlaySpeed"] = 501;
        QVERIFY(!validate(prefs).isEmpty());
        prefs["overlaySpeed"] = 100;
        prefs["loadingOverrides"] = QJsonObject{};
        prefs["loadingColor"] = "#44dcca,#af86ff,#ff879a";
        QImage sheet(484, 310, QImage::Format_ARGB32_Premultiplied);
        sheet.fill(QColor("#12151c"));
        QPainter painter(&sheet);
        OverlayScene scene;
        scene.stage = "Transcribing";
        scene.ms = 730;
        QList<QImage> silhouettes;
        for (int i = 0; i < 10; ++i) {
            prefs["pillShape"] = overlayShapes.at(i + 8);
            prefs["loadingStyle"] = indicatorStyles.at(i + 21);
            QImage frame(242,62,QImage::Format_ARGB32_Premultiplied);
            frame.fill(Qt::transparent);
            QPainter layer(&frame);
            drawOverlay(layer, OverlayDesign(prefs), scene);
            layer.end();
            painter.drawImage(242*(i/5),62*(i%5),frame);
            // Compare outlines independently of the animation.
            auto left = frame.copy(0,0,242,10);
            QVERIFY(!silhouettes.contains(left));
            silhouettes.append(left);
        }
        painter.end();
        const auto file = qEnvironmentVariable("KOL_CAPTURE_CATALOG");
        if (!file.isEmpty())
            QVERIFY(sheet.save(file));
    }
    void geometryAndPreview() {
        QCOMPARE(indicatorStyles.size(),31);
        QCOMPARE(overlayShapes.size(),18);
        const QRect work(-1920,20,1920,1040);
        QSet<QPoint> corners;
        for (const auto& position : overlayPositions) {
            if (position=="off") continue;
            const auto point=overlayOrigin(work,{242,62},position,22);
            QVERIFY(work.contains(QRect(point,QSize(242,62))));
            corners.insert(point);
        }
        QCOMPARE(corners.size(),8);
        QCOMPARE(overlayOrigin(work,{242,62},"bottomRight",22),QPoint(-264,976));
        auto prefs=defaults();
        prefs["scale"]=200;
        prefs["overlayHeight"]=75;
        prefs["reduceMotion"]=true;
        prefs["overlayBackground"]="#222222,#444444";
        prefs["overlayBorder"]="#cccccc";
        prefs["statusWords"]=true;
        prefs["overlaySpeed"]=225;
        prefs["recordingDot"]=true;
        for (const auto& shape : overlayShapes) {
            prefs["pillShape"]=shape;
            QCOMPARE(validate(prefs),QString{});
            Overlay pill;
            pill.configure(prefs);
            QCOMPARE(pill.size(),QSize(484,47));
            pill.state(Dictation::State::Transcribing);
            QImage live(pill.size(),QImage::Format_ARGB32_Premultiplied);
            QPainter painter(&live);
            pill.paint(painter);
            painter.end();
            QImage demo(live.size(),live.format());
            demo.fill(Qt::transparent);
            QPainter p(&demo);
            const OverlayDesign design(loadingValues(prefs));
            p.scale(design.scale,design.scale);
            OverlayScene scene;
            scene.stage="Transcribing";
            drawOverlay(p,design,scene);
            p.end();
            QCOMPARE(live,demo);
            QCOMPARE(design.label("Transcribing","Uploading"),QString("Transcribing…"));
            QCOMPARE(design.label("Recording",""),QString{});
            pill.state(Dictation::State::Idle);
        }
        prefs["scale"]=75;
        prefs["overlayHeight"]=200;
        prefs["statusStages"]=QJsonArray{"Uploading"};
        Overlay pill;
        pill.configure(prefs);
        QCOMPARE(pill.size(),QSize(182,124));
        QCOMPARE(OverlayDesign(prefs).label("Transcribing","Uploading"),QString("Uploading…"));
        QSignalSpy stop(&pill,&Overlay::stop);
        pill.state(Dictation::State::Recording);
        QTest::mouseMove(&pill,{2,2});
        QTest::mouseMove(&pill,{91,61});
        QTRY_COMPARE(pill.cursor().shape(), Qt::PointingHandCursor);
        QTest::mouseClick(&pill,Qt::LeftButton,{},QPoint(91,61));
        QCOMPARE(stop.size(),1);
        pill.state(Dictation::State::Idle);
        pill.example(prefs,"Recording",{10,80,150});
        QVERIFY(pill.isVisible());
        QVERIFY(pill.flags() & Qt::WindowTransparentForInput);
        pill.closeExample();
        QVERIFY(!pill.isVisible());
        prefs["statusStages"]=QJsonArray{"Inserting","Inserting"};
        QVERIFY(!validate(prefs).isEmpty());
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
            pill.levels({{.15f, .35f, .56f, .87f, .34f, .16f, .29f, .63f, .83f, .52f,
                          .24f, .12f, .32f, .42f, .93f, .86f, .68f, .35f, .22f, .05f},
                         BytesPerSecond * 56});
            painter.save();
            painter.translate(0, y);
            pill.paint(painter);
            painter.restore();
            QCOMPARE(image.pixelColor(0, y).alpha(), 0);
            QVERIFY(image.pixelColor(242, y + 60).alpha() > 250);
            y += 124;
        }
        painter.end();
        if (qEnvironmentVariableIsSet("KOL_RENDER_DIR"))
            QVERIFY(image.save(qEnvironmentVariable("KOL_RENDER_DIR") + "/pill.png"));
    }
};
QTEST_MAIN(OverlayTest)
#include "overlay_test.moc"
