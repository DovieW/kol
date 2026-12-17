#include "desktop/overlay.h"
#include "core/settings.h"
#include <QPainter>
#include <QtTest>

using namespace kol;
class OverlayTest final : public QObject {
    Q_OBJECT
  private slots:
    void failureNotice() {
        Overlay pill;
        auto prefs = defaults();
        pill.configure(prefs);
        QSignalSpy review(&pill, &Overlay::review);
        pill.state(Dictation::State::Transcribing);
        QVERIFY(pill.problem("Groq rate or quota limit reached", "failed-id", true));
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
        QVERIFY(pill.problem("Error", "second", false));
        pill.state(Dictation::State::Starting);
        QCOMPARE(pill.size(), QSize(242, 62));
        pill.state(Dictation::State::Idle);
        prefs["overlay"] = "off";
        pill.configure(prefs);
        QVERIFY(!pill.problem("Error", "test", false));
        QVERIFY(!pill.isVisible());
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
        QTest::mouseMove(&pill, QPoint(242, 45));
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(242, 45));
        QCOMPARE(stop.size(), 1);
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(121, 45));
        QCOMPARE(cancel.size(), 1);
        pill.state(Dictation::State::Transcribing);
        QTest::mouseMove(&pill, QPoint(242, 45));
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(242, 45));
        QCOMPARE(stop.size(), 1);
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
        QCOMPARE(pill.size(), QSize(430, 120));
        if (qEnvironmentVariableIsSet("KOL_RENDER_DIR")) {
            QImage frame(pill.size(), QImage::Format_ARGB32_Premultiplied);
            frame.fill(Qt::transparent);
            QPainter painter(&frame);
            pill.paint(painter);
            painter.end();
            QVERIFY(frame.save(qEnvironmentVariable("KOL_RENDER_DIR") + "/preview.png"));
        }
        QTest::mouseMove(&pill, QPoint(255, 88));
        QTest::mouseClick(&pill, Qt::LeftButton, {}, QPoint(255, 88));
        QCOMPARE(stop.size(), 1);
        pill.state(Dictation::State::Idle);
        QCOMPARE(pill.size(), QSize(242, 62));
        auto p = defaults();
        p["preview"] = false;
        pill.configure(p);
        pill.state(Dictation::State::Cleaning);
        pill.preview("draft");
        QCOMPARE(pill.size(), QSize(242, 62));
    }
    void speechMotion() {
        WaveEnvelope envelope;
        Levels loud{{1.f, 1.f, 1.f}, 0};
        envelope.advance(loud, 16);
        QVERIFY(envelope.amplitude > 0 && envelope.amplitude < .05f);
        for (int i = 0; i < 30; ++i)
            envelope.advance(loud, 16);
        QVERIFY(envelope.amplitude > .95f);
        envelope.advance({}, 16);
        QVERIFY(envelope.amplitude > .9f);
        for (int i = 0; i < 60; ++i)
            envelope.advance({}, 16);
        QVERIFY(envelope.amplitude < .05f);
    }
    void waveformMotion() {
        Levels fast, slow;
        const Levels peak{{0.f, 1.f, 0.f}, 0};
        smoothWaveform(fast, peak, 16);
        QVERIFY(fast.bars[1] > fast.bars[0] && fast.bars[1] < .3f);
        smoothWaveform(fast, peak, 16);
        smoothWaveform(slow, peak, 32);
        QVERIFY(qAbs(fast.bars[1] - slow.bars[1]) < .00001f);
        smoothWaveform(fast, Levels{{0.f, 0.f, 0.f}, 0}, 16);
        QVERIFY(fast.bars[1] < slow.bars[1] && fast.bars[1] > slow.bars[1] * .8f);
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
        QCOMPARE(prefs["loadingStyle"].toString(), QString("sine"));
        QVERIFY(!prefs["statusWords"].toBool());
        for (const auto* style : {"wave", "sine", "dots", "level", "studio", "line"}) {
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
            QVERIFY(frame(0) != frame(0, true));
            QVERIFY(frame(0) != frame(750));
            QCOMPARE(frame(0), frame(3000));
        }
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
