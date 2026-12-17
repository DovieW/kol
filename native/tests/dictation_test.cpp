#include "core/dictation.h"
#include "core/settings.h"
#include "core/history.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace kol;
class FakeProvider final : public Provider {
  public:
    QList<Submission> sent;
    QList<quint64> tokens;
    bool stopped = false;
    void start(quint64 token, Submission job) override {
        tokens.append(token);
        sent.append(std::move(job));
    }
    void cancel() override { stopped = true; }
    void done(QString text, QString problem = {}) {
        emit completed(tokens.last(), {text, problem, false});
    }
};
struct Fixture {
    QTemporaryDir dir;
    History history{dir.path()};
    FakeProvider api;
    Dictation d{history, api};
    QSignalSpy capture{&d, &Dictation::beginCapture};
    QSignalSpy stop{&d, &Dictation::endCapture};
    QSignalSpy insert{&d, &Dictation::insert};
    QSignalSpy ended{&d, &Dictation::ended};
    quint64 tag() { return capture.last()[0].toULongLong(); }
    void audio(int n = 8192) {
        WaveWriter w;
        QVERIFY(w.open(capture.last()[2].toString()));
        QVERIFY(w.append(QByteArray(n, 'x')));
        QVERIFY(w.finish());
        d.captured(tag(), n, {});
    }
};
class DictationTest final : public QObject {
    Q_OBJECT
  private slots:
    void automaticEnter() {
        for (auto mode : {Dictation::Mode::Toggle, Dictation::Mode::Hold}) {
            Fixture f;
            QVERIFY(f.history.open());
            QVERIFY(f.d.start(defaults(), mode, true).isEmpty());
            QVERIFY(f.d.stop().isEmpty());
            f.audio();
            f.api.done("ok");
            QCOMPARE(f.insert.size(), 1);
            QCOMPARE(f.insert.first()[2].toBool(), mode == Dictation::Mode::Toggle);
        }
    }
    void toggle() {
        Fixture f;
        QVERIFY(f.history.open());
        QVERIFY(f.d.start(defaults()).isEmpty());
        QVERIFY(!f.d.start(defaults()).isEmpty());
        QCOMPARE(f.capture.size(), 1);
        f.d.received(f.tag() + 1, {{1}, 42});
        QCOMPARE(f.d.state(), Dictation::State::Starting);
        f.d.received(f.tag(), {{1}, 42});
        QCOMPARE(f.d.state(), Dictation::State::Recording);
        QVERIFY(f.d.stop(true).isEmpty());
        QVERIFY(!f.d.stop().isEmpty());
        QCOMPARE(f.stop.size(), 1);
        f.audio();
        f.d.captured(f.tag(), 8192, {});
        QCOMPARE(f.api.sent.size(), 1);
        f.api.done("ready");
        QCOMPARE(f.insert.size(), 1);
        QCOMPARE(f.insert.first()[1].toString(), "ready");
        QVERIFY(f.insert.first()[2].toBool());
        f.api.done("duplicate");
        QCOMPARE(f.insert.size(), 1);
        f.d.inserted(f.insert.first()[0].toULongLong(), {});
        QVERIFY(!f.d.busy());
        QCOMPARE(f.history.lastText(), "ready");
        QVERIFY(!f.history.lastLevels().isEmpty());
    }
    void microphoneTestEndsWithoutAnUpload() {
        Fixture f;
        QVERIFY(f.history.open());
        QVERIFY(f.d.start(defaults(), Dictation::Mode::Test).isEmpty());
        f.d.received(f.tag(), {{1}, 9 * BytesPerSecond});
        QCOMPARE(f.stop.size(), 0);
        f.d.received(f.tag(), {{1}, 10 * BytesPerSecond});
        f.d.received(f.tag(), {{1}, 11 * BytesPerSecond});
        QCOMPARE(f.stop.size(), 1);
        f.audio();
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(f.history.page().isEmpty());
        QVERIFY(f.d.start(defaults()).isEmpty());
        f.d.received(f.tag(), {{1}, 12 * BytesPerSecond});
        QCOMPARE(f.d.state(), Dictation::State::Recording);
    }
    void testAndCancel() {
        Fixture f;
        QVERIFY(f.history.open());
        QVERIFY(f.d.start(defaults(), Dictation::Mode::Test).isEmpty());
        QVERIFY(!f.d.stop(true).isEmpty());
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(f.history.page().isEmpty());
        QVERIFY(f.d.start(defaults(), Dictation::Mode::Hold).isEmpty());
        QVERIFY(!f.d.stop(true).isEmpty());
        QVERIFY(f.d.cancel().isEmpty());
        f.audio();
        QVERIFY(f.history.page().isEmpty());
        QVERIFY(f.d.start(defaults()).isEmpty());
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        QVERIFY(f.d.cancel().isEmpty());
        QVERIFY(f.api.stopped);
        const auto old = f.api.tokens.first();
        QVERIFY(f.d.start(defaults()).isEmpty());
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        emit f.api.completed(old, {"old", {}, false});
        QVERIFY(f.insert.isEmpty());
        f.api.done("valid");
        QCOMPARE(f.insert.first()[1].toString(), "valid");
        QVERIFY(f.d.cancel().isEmpty());
        f.d.inserted(f.insert.first()[0].toULongLong(), {});
        QVERIFY(!f.d.busy());
        int cancelled = 0;
        for (const auto& result : f.ended) {
            if (result[2].toBool()) {
                ++cancelled;
                QVERIFY(result[1].toString().isEmpty());
            }
        }
        QCOMPARE(cancelled, 3);
    }
    void cleanupFailureDoesNotSend() {
        Fixture f;
        QVERIFY(f.history.open());
        auto p = defaults();
        p["cleanup"] = true;
        QVERIFY(f.d.start(p).isEmpty());
        const auto id = f.d.id();
        QVERIFY(f.d.stop(true).isEmpty());
        f.audio();
        f.api.done("raw");
        QCOMPARE(f.api.sent.size(), 2);
        QVERIFY(f.api.sent.last().cleanup);
        QCOMPARE(f.api.sent.last().input, "raw");
        f.api.done({}, "Unavailable.");
        QCOMPARE(f.insert.first()[1].toString(), "raw");
        QVERIFY(!f.insert.first()[2].toBool());
        QCOMPARE(f.history.get(id)["raw"].toString(), "raw");
        f.d.inserted(f.insert.first()[0].toULongLong(), {});
        QVERIFY(f.ended.first()[1].toString().contains("Cleanup failed"));
    }
    void captureInterrupted() {
        Fixture f;
        QVERIFY(f.history.open());
        QVERIFY(f.d.start(defaults()).isEmpty());
        f.d.captured(f.tag(), 0, "Microphone disconnected.");
        QCOMPARE(f.ended.first()[1].toString(), "Microphone disconnected.");
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(!f.d.busy());
        QVERIFY(f.d.start(defaults()).isEmpty());
        QVERIFY(f.d.stop().isEmpty());
        f.d.captured(f.tag(), 4, {});
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(!f.d.busy());
    }
    void retryAfterSwitch() {
        Fixture f;
        QVERIFY(f.history.open());
        auto prefs = defaults();
        prefs["provider"] = "groq";
        prefs["model"] = "whisper-large-v3-turbo";
        QVERIFY(f.d.start(prefs).isEmpty());
        const auto id = f.d.id();
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        f.api.done({}, "Rate limit");
        QVERIFY(f.d.retryCurrent(id, prefs).isEmpty());
        QCOMPARE(f.d.id(), id);
        f.api.done({}, "Rate limit");
        QVERIFY(f.d.retryCurrent(id, defaults()).isEmpty());
        QVERIFY(f.d.id() != id);
        QTRY_COMPARE(f.api.sent.size(), 3);
        QCOMPARE(f.api.sent.last().request["provider"].toString(), "openai");
        QCOMPARE(f.api.sent.last().request["model"].toString(), "gpt-transcribe");
        f.api.done("recovered");
        QCOMPARE(f.history.lastText(), "recovered");
        QVERIFY(f.history.get(id)["hasAudio"].toBool());
        QVERIFY(f.insert.isEmpty());
    }
    void checkpointAndVersions() {
        Fixture f;
        QVERIFY(f.history.open());
        auto prefs = defaults();
        prefs["language"] = "he";
        QVERIFY(f.d.start(prefs).isEmpty());
        const auto id = f.d.id();
        QVERIFY(f.d.stop(true).isEmpty());
        f.audio(ChunkBytes + 4);
        QCOMPARE(f.api.sent.first().audio.size(), ChunkBytes + 44);
        f.api.done("chunk1");
        QCOMPARE(f.api.sent.last().audio.size(), 48);
        f.api.done({}, "Timeout");
        QVERIFY(!f.d.busy());
        QVERIFY(f.insert.isEmpty());
        QCOMPARE(f.history.parts(id), QStringList{"chunk1"});
        QVERIFY(f.d.retry(id).isEmpty());
        QCOMPARE(f.api.sent.size(), 3);
        QCOMPARE(f.api.sent.last().audio.size(), 48);
        QCOMPARE(f.api.sent.last().request["language"].toString(), "he");
        f.api.done("chunk2");
        QVERIFY(f.insert.isEmpty());
        QCOMPARE(f.history.lastText(), "chunk1\nchunk2");
        QVERIFY(f.history.edit(id, "my edit"));
        QVERIFY(f.d.retranscribe(id, defaults()).isEmpty());
        const auto copy = f.d.id();
        QVERIFY(copy != id);
        QTRY_COMPARE(f.api.sent.size(), 4);
        QCOMPARE(f.api.sent.last().request["language"].toString(), "auto");
        f.api.done("new1");
        f.api.done("new2");
        QVERIFY(!f.d.busy());
        QCOMPARE(f.history.get(copy)["text"].toString(), "new1\nnew2");
        QCOMPARE(f.history.get(id)["text"].toString(), "my edit");
        QVERIFY(f.insert.isEmpty());
    }
};
QTEST_GUILESS_MAIN(DictationTest)
#include "dictation_test.moc"
