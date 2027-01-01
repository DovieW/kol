#include "core/dictation.h"
#include "core/dictation_queue.h"
#include "core/history.h"
#include "core/profiles.h"
#include "core/settings.h"
#include "providers/live.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace kol;
// Synthetic captures finish synchronously, regardless of the fixture WAV duration.
static QJsonObject instantPrefs() {
    auto prefs = defaults();
    prefs["minimumDictationMs"] = 0;
    return prefs;
}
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
    void done(QString text, QString problem = {}) { emit completed(tokens.last(), {text, problem}); }
    void fail(ProviderFailure reason, bool defer = false) {
        emit completed(tokens.last(), {{}, "Test provider error", reason, defer});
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
struct QueueFixture {
    QTemporaryDir dir;
    History history{dir.path()};
    QList<FakeProvider*> providers;
    DictationQueue q{history, [this] {
                         providers.append(new FakeProvider);
                         return providers.last();
                     }};
    QSignalSpy capture{&q, &DictationQueue::beginCapture};
    QSignalSpy insert{&q, &DictationQueue::insert};
    void record(QJsonObject prefs = instantPrefs(), bool send = false, int size = 8192) {
        QVERIFY(q.start(prefs).isEmpty());
        QVERIFY(!q.canStart(true));
        const auto tag = capture.last()[0].toULongLong();
        q.captured(tag - 1, 0, "Stale");
        QVERIFY(q.capturing());
        QVERIFY(q.stop(send).isEmpty());
        WaveWriter w;
        QVERIFY(w.open(capture.last()[2].toString()));
        // A constant PCM value is silence after DC removal. Give queue tests
        // a 200 Hz square wave so even long samples reach the fake provider.
        QByteArray pcm(size, 0);
        for (int i = 1; i < size; i += 2)
            pcm[i] = (i / 80) % 2 ? 16 : -16;
        QVERIFY(w.append(pcm));
        QVERIFY(w.finish());
        q.captured(tag, size, {});
    }
    void delivered(int index, const QString& expected, const QString& problem = {},
                   bool enterOnly = false) {
        QTRY_COMPARE(insert.size(), index + 1);
        QCOMPARE(insert.at(index)[1].toString(), expected);
        const auto tag = insert.at(index)[0].toULongLong();
        q.inserted(tag - 1, "Stale");
        QCOMPARE(q.front()->state(), Dictation::State::Inserting);
        q.inserted(tag, problem, enterOnly);
    }
};
class DictationTest final : public QObject {
    Q_OBJECT
  private slots:
    void discardShortRecording() {
        Fixture f;
        QVERIFY(f.history.open());
        auto prefs = defaults();
        QCOMPARE(prefs["minimumDictationMs"].toInt(), 750);
        prefs["keepAudio"] = prefs["keepCanceledAudio"] = true;
        for (bool send : {false, true}) {
            QVERIFY(f.d.start(prefs).isEmpty());
            const auto path = f.capture.last()[2].toString();
            QVERIFY(f.d.stop(send).isEmpty());
            if (send)
                f.d.captured(f.tag(), 0, "No audio received.");
            else
                f.audio(BytesPerSecond);
            QVERIFY(!f.d.busy());
            QVERIFY(!QFile::exists(path));
            QVERIFY(f.history.page().isEmpty());
            QVERIFY(f.ended.last()[1].toString().isEmpty());
            QVERIFY(f.ended.last()[2].toBool());
            QVERIFY(f.api.sent.isEmpty());
        }
        auto live = prefs;
        live["model"] = "gpt-live-transcribe";
        QVERIFY(f.d.start(live, Dictation::Mode::Hold).isEmpty());
        f.d.received(f.tag(), Levels{{}, BytesPerSecond});
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        QVERIFY(!f.d.findChild<Live*>());
        QVERIFY(f.history.page().isEmpty());
        prefs["minimumDictationMs"] = 25;
        QVERIFY(f.d.start(prefs).isEmpty());
        QTest::qWait(30);
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        QCOMPARE(f.api.sent.size(), 1);
    }
    void weakSignalNeedsConfirmation() {
        for (const auto action : {QString("skip"), QString("retry")}) {
            QueueFixture f;
            QVERIFY(f.history.open());
            QVERIFY(f.q.start(instantPrefs()).isEmpty());
            const auto tag = f.capture.last()[0].toULongLong();
            QVERIFY(f.q.stop().isEmpty());
            WaveWriter writer;
            QVERIFY(writer.open(f.capture.last()[2].toString()));
            QByteArray pcm(BytesPerSecond * 2, 0);
            for (int i=0; i<pcm.size(); i+=4)
                pcm[i]=1;
            QVERIFY(writer.append(pcm));
            QVERIFY(writer.finish());
            f.q.captured(tag,pcm.size(),{});
            QCOMPARE(f.q.front()->issue(), Dictation::Issue::WeakSignal);
            QVERIFY(f.providers.first()->sent.isEmpty());
            QVERIFY(f.q.resolve(f.q.id(),action).isEmpty());
            if (action == "retry")
                QCOMPARE(f.providers.first()->sent.size(),1);
            else
                QVERIFY(!f.q.busy());
        }
    }
    void outcomePrivacyAndSnapshots() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["keepText"] = prefs["keepAudio"] = false;
        f.record(prefs);
        const auto id = f.q.id();
        f.providers.first()->done("private words");
        QTRY_COMPARE(f.insert.size(), 1);
        const auto tag=f.insert.first()[0].toULongLong();
        f.q.insertionTiming(tag,"dispatch");
        f.q.insertionTiming(tag,"verified");
        f.delivered(0,"private words");
        QVERIFY(f.history.get(id).isEmpty());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const auto totals = f.history.stats(now)["reliability"].toObject();
        QCOMPARE(totals["count"].toInt(),1);
        QCOMPARE(totals["verified"].toInt(),1);
        QCOMPARE(totals["firstTry"].toInt(),1);
        QCOMPARE(totals["words"].toInt(),2);
        QVERIFY(f.history.stats(now,{{"source",2}})["reliability"].toObject().isEmpty());
        QVERIFY(f.history.stats(now,{{"model","other"}})["reliability"].toObject().isEmpty());
        QVERIFY(!f.history.shareOutcome(id,"a","other"));
        QVERIFY(f.history.shareOutcome(id,"a",prefs["provider"].toString()));
        const auto first = f.history.pendingUsage("a");
        QCOMPARE(first.size(),1);
        QVERIFY(!QJsonDocument(first).toJson().contains("private"));
        QVERIFY(!QJsonDocument(first).toJson().contains(id.toUtf8()));
        QVERIFY(f.history.pendingUsage("b").isEmpty());
        QVERIFY(f.q.start(prefs).isEmpty());
        const auto failed = f.q.id();
        f.q.captured(f.capture.last()[0].toULongLong(),0,"No mic");
        QVERIFY(f.history.shareOutcome(failed,"a",prefs["provider"].toString()));
        f.history.acknowledgeUsage("a",first);
        const auto changed=f.history.pendingUsage("a");
        QVERIFY(!changed.isEmpty());
        f.history.acknowledgeUsage("a",changed);
        QVERIFY(f.history.pendingUsage("a").isEmpty());
        QVERIFY(f.q.start(prefs).isEmpty());
        QVERIFY(f.q.cancel().isEmpty());
        f.q.captured(f.capture.last()[0].toULongLong(),0,{});
        auto latest = f.history.stats(now+1000)["reliability"].toObject();
        QCOMPARE(latest["microphoneFailed"].toInt(),1);
        QCOMPARE(latest["count"].toInt(),2);
    }
    void timingFollowsDeliveryToken() {
        QueueFixture f;
        QVERIFY(f.history.open());
        f.record();
        auto* api = f.providers.first();
        emit api->milestone(api->tokens.last(), "post");
        emit api->milestone(api->tokens.last(), "first");
        api->done("example");
        QTRY_COMPARE(f.insert.size(), 1);
        const auto tag = f.insert.first()[0].toULongLong();
        f.q.insertionTiming(tag - 1, "verified");
        f.q.insertionTiming(tag, "dispatch");
        f.delivered(0, "example");
        const auto data = f.history.stats(QDateTime::currentMSecsSinceEpoch())["latency"].toObject();
        QCOMPARE(data["count"].toInt(), 1);
        QStringList labels;
        for (const auto& row : data["rows"].toArray())
            labels << row.toObject()["label"].toString();
        const auto totals=f.history.stats(QDateTime::currentMSecsSinceEpoch())["reliability"].toObject();
        QCOMPARE(totals["unconfirmed"].toInt(),1);
        QCOMPARE(totals["verified"].toInt(),0);
        QVERIFY(labels.contains("Stop to paste dispatch"));
        QVERIFY(labels.contains("Speech · post to first response"));
        QVERIFY(!labels.contains("Dispatch to verified text"));
    }
    void destinationOnlyChangesPendingWork() {
        Fixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["device"] = "desk";
        prefs["plasmaPaste"] = "standard";
        prefs["cleanup"] = prefs["screenEnabled"] = true;
        prefs["screenMode"] = "window";
        QVERIFY(f.d.start(prefs, Dictation::Mode::Toggle, false, "origin").isEmpty());
        const auto id = f.d.id();
        f.d.screenshot("old window");
        QVERIFY(f.d.hasImage());
        QVERIFY(f.d.stop().isEmpty());
        auto next = resolveSettings(prefs);
        next.app = "Editor";
        next.enter = true;
        next.values["paste"] = next.values["keepAudio"] = next.values["keepText"] = false;
        next.values["device"] = "headset";
        next.values["provider"] = "groq";
        next.values["model"] = "whisper-large-v3";
        next.values["language"] = "de";
        next.values["cleanupPrompt"] = "Format the notes.";
        next.values["replacements"] = QJsonArray{QJsonObject{{"from", "coal"}, {"to", "Kol"}}};
        f.d.retarget(next);
        QCOMPARE(f.d.preferences()["device"].toString(), "desk");
        QVERIFY(!f.d.automaticEnter());
        QVERIFY(!f.d.wantsImage() && !f.d.hasImage());
        f.audio();
        QCOMPARE(f.api.sent.size(), 1);
        QCOMPARE(f.api.sent.first().provider(), "groq");
        QCOMPARE(f.api.sent.first().model(), "whisper-large-v3");
        QCOMPARE(f.api.sent.first().request["language"].toString(), "de");
        const auto row = f.history.get(id);
        QCOMPARE(row["provider"].toString(), "groq");
        QCOMPARE(row["model"].toString(), "whisper-large-v3");
        const auto saved = row["request"].toObject();
        QCOMPARE(saved["matchedApp"].toString(), "Editor");
        QVERIFY(saved["keepAudio"].toBool() && saved["keepText"].toBool());
        f.api.done("raw");
        QCOMPARE(f.api.sent.size(), 2);
        QCOMPARE(f.api.sent.last().request["cleanupPrompt"].toString(), "Format the notes.");
        QVERIFY(f.api.sent.last().image.isEmpty());
        f.api.done("coal");
        QCOMPARE(f.insert.size(), 1);
        QCOMPARE(f.insert.first()[1].toString(), "Kol");
        QVERIFY(!f.insert.first()[2].toBool());
    }
    void liveSpeechSurvivesChangingDestination() {
        // The invalid test value prevents wallet access and is rejected by
        // Live::open. Supply a local final result before dispatching events.
        qputenv("OPENAI_API_KEY", "offline\n");
        Fixture f;
        QVERIFY(f.history.open());
        auto start = instantPrefs();
        start["model"] = "gpt-live-transcribe";
        start["language"] = "fr";
        QVERIFY(f.d.start(start).isEmpty());
        auto* live = f.d.findChild<Live*>();
        QVERIFY(live);
        live->cancel();
        QVERIFY(f.d.stop().isEmpty());
        auto target = resolveSettings(instantPrefs());
        target.values["provider"] = "groq";
        target.values["model"] = "whisper-large-v3";
        target.values["cleanup"] = true;
        target.values["cleanupPrompt"] = "Use the new style.";
        target.values["vocabulary"] = QJsonArray{QJsonObject{{"word", "Sequoia"}, {"model", ""}}};
        f.d.retarget(target);
        f.audio();
        QCOMPARE(f.d.state(), Dictation::State::Transcribing);
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(f.d.canAdjustEnter());
        f.d.ruleEnter(true, true);
        QVERIFY(f.d.automaticEnter());
        emit live->finished("live text", {}, false);
        QCOMPARE(f.api.sent.size(), 1);
        const auto job = f.api.sent.first();
        QVERIFY(job.cleanup && job.audio.isEmpty());
        QCOMPARE(job.input, "live text");
        QCOMPARE(job.request["model"].toString(), "gpt-live-transcribe");
        QCOMPARE(job.request["language"].toString(), "fr");
        QVERIFY(job.request["hint"].toString().isEmpty());
        QVERIFY(job.request["cleanupPrompt"].toString().contains("Sequoia"));
        QVERIFY(job.request["cleanupPrompt"].toString().startsWith("Use the new style."));
        f.d.ruleEnter(false, true);
        QVERIFY(!f.d.sendsEnter());
        f.d.ruleEnter(true, false);
        f.api.done("clean");
        QCOMPARE(f.insert.size(), 1);
        QVERIFY(f.insert.first()[2].toBool());
        QVERIFY(!f.d.canAdjustEnter());
    }
    void destinationLiveModelCannotStartAfterStop() {
        Fixture f;
        QVERIFY(f.history.open());
        auto start = instantPrefs();
        start["keepText"] = false;
        start["cleanup"] = true;
        QVERIFY(f.d.start(start).isEmpty());
        QVERIFY(f.d.stop().isEmpty());
        auto target = resolveSettings(instantPrefs());
        target.app = "Editor";
        target.values["model"] = "gpt-live-transcribe";
        f.d.retarget(target);
        f.audio();
        QCOMPARE(f.api.sent.size(), 1);
        QCOMPARE(f.api.sent.first().model(), "gpt-transcribe");
        const auto saved = f.history.get(f.d.id())["request"].toObject();
        QVERIFY(!saved.contains("matchedApp") && !saved.contains("hint") && !saved.contains("cleanupPrompt"));
        f.api.done("text");
        QCOMPARE(f.api.sent.size(), 1);
        QCOMPARE(f.insert.size(), 1);
    }
    void explicitDestinationImageOnly() {
        for (const QString mode : {"replace", "failed", "masterOff", "skipped", "disabled", "unknown"}) {
            Fixture f;
            QVERIFY(f.history.open());
            auto start = instantPrefs();
            start["cleanup"] = true;
            start["screenEnabled"] = mode != "masterOff";
            start["screenMode"] = "window";
            QVERIFY(f.d.start(start).isEmpty());
            f.d.screenshot("previous");
            if (mode == "skipped") f.d.omitScreenshot();
            if (mode == "disabled") f.d.disableCleanup();
            QVERIFY(f.d.stop().isEmpty());
            auto target = resolveSettings(start);
            target.explicitScreen = true;
            if (mode == "unknown") target.error = "Unavailable";
            f.d.retarget(target);
            QVERIFY(!f.d.hasImage());
            QCOMPARE(f.d.wantsImage(), mode == "replace" || mode == "failed");
            f.audio();
            f.api.done("transcript");
            if (mode == "disabled") {
                QCOMPARE(f.insert.size(), 1);
                QCOMPARE(f.api.sent.size(), 1);
                continue;
            }
            if (f.d.wantsImage()) {
                QCOMPARE(f.d.state(), Dictation::State::Selecting);
                if (mode == "replace") f.d.screenshot("destination");
                else f.d.screenshot({}, "No longer active");
            }
            QCOMPARE(f.d.state(), Dictation::State::Cleaning);
            QCOMPARE(f.api.sent.size(), 2);
            QCOMPARE(f.api.sent.last().image, mode == "replace" ? QByteArray("destination") : QByteArray{});
            f.api.done("done");
            QCOMPARE(f.insert.size(), 1);
        }
    }
    void queueOwnership() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto invalid = instantPrefs();
        invalid["provider"] = "no-such-provider";
        QVERIFY(!f.q.start(invalid).isEmpty());
        QVERIFY(!f.q.busy());
        QVERIFY(!f.q.retry("missing").isEmpty());
        QVERIFY(f.q.canStart(true));
        f.record();
        auto* first = f.providers.last();
        QSignalSpy preview(&f.q, &DictationQueue::preview);
        emit first->preview("first");
        QCOMPARE(preview.size(), 1);
        QVERIFY(f.q.start(instantPrefs()).isEmpty());
        const auto active = f.q.id();
        emit first->preview("stale");
        emit f.providers.last()->preview("next");
        QCOMPARE(preview.size(), 2);
        QCOMPARE(preview.last()[0].toString(), "next");
        QVERIFY(!f.q.resolve(active, "skip").isEmpty());
        QVERIFY(!f.q.cancel("missing").isEmpty());
        QVERIFY(f.q.cancel(active).isEmpty());
        f.q.captured(f.capture.last()[0].toULongLong(), 0, {});
        QVERIFY(!f.q.find(active));
        QVERIFY(f.q.front());
        const auto id = f.q.id();
        first->done({}, "Offline");
        QVERIFY(f.q.resolve(id, "skip").isEmpty());
        QVERIFY(f.q.retryCurrent(id, instantPrefs()).isEmpty());
        QVERIFY(!f.q.canStart(true));
        f.providers.last()->done("recovered");
        QVERIFY(!f.q.busy());
        QVERIFY(f.insert.isEmpty());
        QVERIFY(f.q.retranscribe(id, instantPrefs()).isEmpty());
        QVERIFY(!f.q.canStart(true));
        QTRY_COMPARE(f.q.state(), Dictation::State::Transcribing);
        f.providers.last()->done("new version");
        QVERIFY(!f.q.busy());
        QVERIFY(f.insert.isEmpty());
    }
    void cancelDeliveryDoesNotBreakOrder() {
        QueueFixture f;
        QVERIFY(f.history.open());
        QSignalSpy cancelled(&f.q, &DictationQueue::cancelInsertion);
        f.record();
        f.record();
        f.providers[1]->done("second");
        f.providers[0]->done("first");
        QTRY_COMPARE(f.insert.size(), 1);
        QVERIFY(f.q.cancel().isEmpty());
        QCOMPARE(cancelled.size(), 1);
        f.delivered(1, "second");
        QVERIFY(!f.q.busy());
    }
    void outOfOrder() {
        QueueFixture f;
        QVERIFY(f.history.open());
        for (int i = 0; i < 5; ++i) {
            f.record(instantPrefs(), i == 2);
            QVERIFY(!f.q.canStart(false));
        }
        QVERIFY(!f.q.start(instantPrefs()).isEmpty());
        QCOMPARE(f.q.status().size(), 5);
        for (int i = 4; i > 0; --i)
            f.providers[i]->done(QString::number(i));
        QVERIFY(f.insert.isEmpty());
        f.providers[0]->done({}, "Rate limit");
        const auto id = f.q.front()->id();
        QCOMPARE(f.q.front()->issue(), Dictation::Issue::Transcription);
        QVERIFY(f.q.resolve(id, "retry").isEmpty());
        QCOMPARE(f.providers[0]->sent.size(), 2);
        f.providers[0]->done("0");
        for (int i = 0; i < 5; ++i) {
            f.delivered(i, QString::number(i));
            QCOMPARE(f.insert[i][2].toBool(), i == 2);
        }
        QVERIFY(!f.q.busy());
    }
    void missingKeyCanSwitchBeforeFirstChunk() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["provider"] = "groq";
        prefs["model"] = "whisper-large-v3-turbo";
        f.record(prefs);
        auto* api = f.providers.first();
        api->fail(ProviderFailure::MissingKey);
        const auto row = f.q.status().first().toObject();
        QCOMPARE(row["failure"].toString(), "MissingKey");
        QCOMPARE(row["missingProvider"].toString(), "groq");
        QVERIFY(row["canChangeSpeech"].toBool());
        auto next = instantPrefs();
        next["provider"] = "openai";
        next["model"] = "gpt-transcribe";
        next["openaiSource"] = "mods";
        QVERIFY(f.q.front()->changeSpeech(next).isEmpty());
        QCOMPARE(api->sent.size(), 2);
        QCOMPARE(api->sent.last().audio, api->sent.first().audio);
        QCOMPARE(api->sent.last().provider(), "openai");
        QCOMPARE(api->sent.last().source(), "mods");
        QCOMPARE(f.history.get(f.q.id())["request"].toObject()["provider"].toString(), "openai");
        QVERIFY(!f.q.front()->changeSpeech(next).isEmpty());
        api->done("recovered");
        f.delivered(0, "recovered");
    }
    void raceBothStages() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        QVERIFY(!prefs["raceSpeech"].toBool() && !prefs["raceCleanup"].toBool());
        prefs["raceSpeech"] = prefs["raceCleanup"] = prefs["cleanup"] = true;
        f.record(prefs, true);
        QCOMPARE(f.providers.size(), 2);
        auto* a = f.providers[0];
        auto* b = f.providers[1];
        QCOMPARE(a->sent.first().audio, b->sent.first().audio);
        QCOMPARE(a->sent.first().request, b->sent.first().request);
        const auto id = f.q.id();
        b->done("winner");
        QVERIFY(a->stopped);
        QCOMPARE(a->sent.size(), 2);
        QCOMPARE(b->sent.size(), 2);
        QCOMPARE(a->sent.last().input, "winner");
        QCOMPARE(b->sent.last().input, "winner");
        emit a->completed(a->tokens.first(), {"stale", {}});
        QCOMPARE(f.q.state(), Dictation::State::Cleaning);
        a->done("edited");
        QVERIFY(b->stopped);
        b->done("late edit");
        f.delivered(0, "edited");
        QVERIFY(f.insert.first()[2].toBool());
        QCOMPARE(f.history.get(id)["raw"].toString(), "winner");
        const auto stats = f.history.stats(QDateTime::currentMSecsSinceEpoch());
        QCOMPARE(stats["days"].toArray().last().toObject()["calls"].toInt(), 2);
        QCOMPARE(stats["latency"].toObject()["comparison"].toArray().size(), 2);
        QCOMPARE(f.insert.size(), 1);
    }
    void raceCleanupOnly() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["cleanup"] = prefs["raceCleanup"] = true;
        f.record(prefs);
        auto* a = f.providers[0];
        auto* b = f.providers[1];
        QVERIFY(b->sent.isEmpty());
        a->done("raw");
        QVERIFY(b->sent.first().cleanup);
        a->fail(ProviderFailure::Unconfirmed);
        QCOMPARE(f.q.state(), Dictation::State::Cleaning);
        b->done("good edit");
        f.delivered(0, "good edit");
    }
    void raceSpeechOnly() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["raceSpeech"] = prefs["cleanup"] = true;
        f.record(prefs);
        f.providers[1]->done("  ");
        QCOMPARE(f.q.state(), Dictation::State::Transcribing);
        f.providers[0]->done("transcript");
        QCOMPARE(f.providers[1]->sent.size(), 1);
        f.providers[0]->done("edited");
        f.delivered(0, "edited");
    }
    void raceFailureAndCancel() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["raceSpeech"] = true;
        f.record(prefs);
        f.providers[0]->fail(ProviderFailure::Unconfirmed);
        f.providers[1]->fail(ProviderFailure::ConnectionFailed);
        QCOMPARE(f.q.state(), Dictation::State::NeedsAttention);
        QCOMPARE(f.providers[0]->sent.size(), 1);
        QCOMPARE(f.providers[1]->sent.size(), 1);
        QVERIFY(f.q.resolve(f.q.id(), "retry").isEmpty());
        QVERIFY(f.q.cancel().isEmpty());
        for (auto* p : f.providers) {
            QVERIFY(p->stopped);
            p->done("too late");
        }
        QVERIFY(!f.q.busy());
        QVERIFY(f.insert.isEmpty());
    }
    void automaticRetryKeepsItsPlaceAndRequest() {
        QueueFixture f;
        QVERIFY(f.history.open());
        QVERIFY(instantPrefs()["retryUnconfirmed"].toBool());
        QSignalSpy failed(&f.q, &DictationQueue::transcriptionFailed);
        QSignalSpy retried(&f.q, &DictationQueue::transcriptionRetried);
        f.record(instantPrefs(), false, 60 * BytesPerSecond);
        auto* first = f.providers.first();
        QCOMPARE(first->sent.size(), 1);
        first->fail(ProviderFailure::Unconfirmed);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.first()[0].value<ProviderFailure>(), ProviderFailure::Unconfirmed);
        QCOMPARE(f.q.front()->state(), Dictation::State::Transcribing);
        f.record();
        f.providers.last()->done("second");
        QVERIFY(f.insert.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(first->sent.size(), 2, 2500);
        QCOMPARE(first->sent[0].request, first->sent[1].request);
        QCOMPARE(first->sent[0].audio, first->sent[1].audio);
        QCOMPARE(retried.size(), 1);
        QVERIFY(retried.first()[0].toBool());
        emit first->completed(first->tokens.first(), {"late first result", {}});
        QVERIFY(f.insert.isEmpty());
        first->done("recovered");
        f.delivered(0, "recovered");
        f.delivered(1, "second");
        QVERIFY(!f.q.busy());
        QCOMPARE(f.insert.size(), 2);
        const auto totals=f.history.stats(QDateTime::currentMSecsSinceEpoch())["reliability"].toObject();
        QCOMPARE(totals["count"].toInt(),2);
        QCOMPARE(totals["firstTry"].toInt(),1);
        QCOMPARE(totals["autoRecovered"].toInt(),1);
        QCOMPARE(totals["speechFailed"].toInt(),1);
    }
    void oneAutomaticAttemptThenManual() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["retryUnconfirmed"] = false;
        QSignalSpy retried(&f.q, &DictationQueue::transcriptionRetried);
        f.record(prefs);
        auto* api = f.providers.first();
        api->fail(ProviderFailure::RateLimited);
        QTRY_COMPARE_WITH_TIMEOUT(api->sent.size(), 2, 2500);
        api->fail(ProviderFailure::ConnectionFailed);
        QCOMPARE(f.q.front()->issue(), Dictation::Issue::Transcription);
        QCOMPARE(f.q.status().first().toObject()["failure"], "ConnectionFailed");
        QVERIFY(f.q.resolve(f.q.id(), "retry").isEmpty());
        QCOMPARE(f.q.status().first().toObject()["failure"], "None");
        QCOMPARE(retried.size(), 2);
        QVERIFY(!retried.last()[0].toBool());
        QCOMPARE(api->sent.size(), 3);
        api->fail(ProviderFailure::RateLimited);
        QCOMPARE(f.q.front()->state(), Dictation::State::NeedsAttention);
    }
    void noAutomaticResubmission() {
        for (const auto failure : {ProviderFailure::NoSpeech, ProviderFailure::AccessDenied,
                                   ProviderFailure::Unavailable, ProviderFailure::Rejected,
                                   ProviderFailure::BudgetExceeded, ProviderFailure::BudgetIdentity}) {
            QueueFixture f;
            QVERIFY(f.history.open());
            f.record();
            f.providers.first()->fail(failure);
            QCOMPARE(f.q.front()->issue(), Dictation::Issue::Transcription);
        }
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["retryUnconfirmed"] = false;
        f.record(prefs);
        f.providers.last()->fail(ProviderFailure::Unconfirmed);
        QCOMPARE(f.q.current()->issue(), Dictation::Issue::Transcription);
        f.record(instantPrefs(), false, 60 * BytesPerSecond + 2);
        f.providers.last()->fail(ProviderFailure::ServerError);
        QCOMPARE(f.q.status().last().toObject()["issue"], "Transcription");
        f.record();
        f.providers.last()->fail(ProviderFailure::RateLimited, true);
        QCOMPARE(f.q.status().last().toObject()["issue"], "Transcription");
        prefs["cleanup"] = true;
        f.record(prefs);
        f.providers.last()->done("original");
        f.providers.last()->fail(ProviderFailure::RateLimited);
        QCOMPARE(f.q.status().last().toObject()["issue"], "Cleanup");
        f.record(prefs);
        f.providers.last()->done("another original");
        f.providers.last()->fail(ProviderFailure::BudgetExceeded);
        QCOMPARE(f.q.status().last().toObject()["issue"], "Cleanup");
        QCOMPARE(f.q.status().last().toObject()["failure"], "BudgetExceeded");
    }
    void cancellationAndOptOutStopPendingRetries() {
        QueueFixture f;
        QVERIFY(f.history.open());
        QSignalSpy retried(&f.q, &DictationQueue::transcriptionRetried);
        f.record();
        f.providers.first()->fail(ProviderFailure::ConnectionFailed);
        QCOMPARE(f.q.state(), Dictation::State::Transcribing);
        QVERIFY(f.q.cancel().isEmpty());
        f.record();
        f.providers.last()->fail(ProviderFailure::BridgeInterrupted);
        QCOMPARE(f.q.state(), Dictation::State::Transcribing);
        f.q.front()->disableUnconfirmedRetry();
        QTRY_COMPARE_WITH_TIMEOUT(f.q.state(), Dictation::State::NeedsAttention, 2500);
        QCOMPARE(f.providers.last()->sent.size(), 1);
        QVERIFY(retried.isEmpty());
        QVERIFY(f.insert.isEmpty());
    }
    void retryOnlyFailedStage() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["cleanup"] = true;
        f.record(prefs, true);
        auto* first = f.q.front();
        f.record();
        f.providers[0]->done("original");
        f.providers[0]->done({}, "Unavailable");
        QCOMPARE(first->issue(), Dictation::Issue::Cleanup);
        QVERIFY(f.q.quitReason().contains("Use original"));
        QVERIFY(f.q.resolve(first->id(), "retry").isEmpty());
        QCOMPARE(f.providers[0]->sent.size(), 3);
        QVERIFY(f.providers[0]->sent.last().cleanup);
        f.providers[0]->done("clean");
        f.delivered(0, "clean", "Paste blocked");
        QVERIFY(f.q.resolve(first->id(), "retry").isEmpty());
        f.delivered(1, "clean", "Keyboard unavailable", true);
        QSignalSpy enter(&f.q, &DictationQueue::retryEnter);
        f.q.blockDelivery(true);
        QVERIFY(!f.q.resolve(first->id(), "retry").isEmpty());
        QCOMPARE(enter.size(), 0);
        f.q.blockDelivery(false);
        QVERIFY(f.q.resolve(first->id(), "retry").isEmpty());
        QCOMPARE(enter.size(), 1);
        first->enterResult(true);
        f.providers[1]->done("next");
        f.delivered(2, "next");
        QVERIFY(!f.q.busy());
    }
    void skippingFailedClipPreservesDiagnosis() {
        QueueFixture f;
        QVERIFY(f.history.open());
        f.record();
        f.record();
        auto id = f.q.id();
        f.providers[1]->done("next");
        f.providers[0]->done({}, "Rate limit");
        QVERIFY(f.q.resolve(id, "skip").isEmpty());
        QCOMPARE(f.history.get(id)["error"].toString(), "Rate limit");
        f.delivered(0, "next");
        QVERIFY(!f.q.busy());
    }
    void screenGateAndCancellation() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["cleanup"] = true;
        prefs["screenEnabled"] = true;
        prefs["screenMode"] = "areaAfter";
        f.record(prefs);
        f.providers[0]->done("original");
        auto* first = f.q.front();
        QCOMPARE(first->state(), Dictation::State::Selecting);
        QCOMPARE(first->issue(), Dictation::Issue::None);
        first->screenshot({}, "Access denied");
        QCOMPARE(first->issue(), Dictation::Issue::Screenshot);
        QCOMPARE(f.providers[0]->sent.size(), 1);
        QSignalSpy again(&f.q, &DictationQueue::retryImage);
        QVERIFY(f.q.resolve(first->id(), "retry").isEmpty());
        QCOMPARE(first->state(), Dictation::State::Selecting);
        QCOMPARE(again.size(), 1);
        first->screenshot("crop");
        QCOMPARE(f.providers[0]->sent.last().image, "crop");
        f.providers[0]->done({}, "bad");
        QCOMPARE(first->issue(), Dictation::Issue::Cleanup);
        f.q.blockDelivery(true);
        QVERIFY(f.q.resolve(first->id(), "raw").isEmpty());
        QCoreApplication::processEvents();
        QVERIFY(f.insert.isEmpty());
        f.q.blockDelivery(false);
        f.delivered(0, "original");
        f.record(prefs);
        f.providers[1]->done("two");
        QCOMPARE(f.q.state(), Dictation::State::Selecting);
        f.q.front()->omitScreenshot();
        QVERIFY(f.providers[1]->sent.last().image.isEmpty());
        f.record();
        f.providers[2]->done("three");
        QVERIFY(f.q.cancel().isEmpty());
        f.delivered(1, "three");
        QVERIFY(!f.q.busy());
    }
    void lateAutomaticCaptureWaitsForChoice() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["cleanup"] = prefs["screenEnabled"] = true;
        prefs["screenMode"] = "display";
        f.record(prefs);
        f.providers[0]->done("fast transcript");
        auto* job = f.q.front();
        QCOMPARE(job->issue(), Dictation::Issue::Screenshot);
        job->screenshot("late");
        QCOMPARE(f.providers[0]->sent.size(), 1);
        QVERIFY(job->hasImage());
        QCOMPARE(job->message(), "Screenshot ready. Use it for cleanup?");
        QCOMPARE(job->state(), Dictation::State::NeedsAttention);
        QVERIFY(f.q.resolve(job->id(), "retry").isEmpty());
        QCOMPARE(f.providers[0]->sent.last().image, "late");
        f.providers[0]->done("cleanup");
        f.delivered(0, "cleanup");
        f.record(prefs);
        f.providers[1]->done("fast again");
        job = f.q.front();
        job->screenshot({}, "Display disconnected");
        QCOMPARE(job->message(), "Display disconnected");
        QVERIFY(f.q.resolve(job->id(), "omit").isEmpty());
        QVERIFY(f.providers[1]->sent.last().image.isEmpty());
        f.providers[1]->done("no screenshot");
        f.delivered(1, "no screenshot");
    }
    void disableCleanupWhileQueued() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["cleanup"] = true;
        prefs["screenEnabled"] = true;
        prefs["screenMode"] = "display";
        f.record(prefs);
        f.providers[0]->done("one");
        auto* first = f.q.front();
        QCOMPARE(first->issue(), Dictation::Issue::Screenshot);
        f.record(prefs);
        auto* second = f.q.find(f.q.status()[1].toObject()["id"].toString());
        QVERIFY(second);
        second->screenshot("pending");
        f.record(prefs);
        auto* third = f.q.find(f.q.status()[2].toObject()["id"].toString());
        QVERIFY(third);
        third->screenshot("sent");
        f.providers[2]->done("three");
        QCOMPARE(third->state(), Dictation::State::Cleaning);
        for (auto* job : {first, second, third}) {
            job->disableCleanup();
            job->screenshot("stale");
            QVERIFY(!job->wantsImage());
            QVERIFY(!job->hasImage());
        }
        QVERIFY(f.providers[2]->stopped);
        f.providers[2]->done("late");
        f.providers[1]->done("two");
        QCOMPARE(f.providers[0]->sent.size(), 1);
        QCOMPARE(f.providers[1]->sent.size(), 1);
        f.delivered(0, "one");
        f.delivered(1, "two");
        f.delivered(2, "three");
        QVERIFY(!f.q.busy());
    }
    void revokeImageDuringCleanup() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["cleanup"] = prefs["screenEnabled"] = true;
        prefs["screenMode"] = "window";
        f.record(prefs);
        auto* job = f.q.front();
        job->screenshot("window");
        f.providers[0]->done("raw");
        QCOMPARE(f.providers[0]->sent.last().image, "window");
        job->omitScreenshot();
        QVERIFY(f.providers[0]->stopped);
        f.providers[0]->done("late");
        QCOMPARE(job->issue(), Dictation::Issue::Cleanup);
        QCOMPARE(f.providers[0]->sent.size(), 2);
        QVERIFY(f.q.resolve(job->id(), "retry").isEmpty());
        QVERIFY(f.providers[0]->sent.last().image.isEmpty());
        f.providers[0]->done("clean");
        f.delivered(0, "clean");
    }
    void localReplacementsKeepOriginal() {
        Fixture f;
        QVERIFY(f.history.open());
        auto prefs=instantPrefs();
        prefs["replacements"]=QJsonArray{QJsonObject{{"from","coal"},{"to","Kol"}}};
        QVERIFY(f.d.start(prefs).isEmpty());
        const auto id=f.d.id();
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        f.api.done("coal notes");
        QCOMPARE(f.insert.size(),1);
        QCOMPARE(f.insert.first()[1].toString(),"Kol notes");
        QCOMPARE(f.history.get(id)["raw"].toString(),"coal notes");
        QCOMPARE(f.history.get(id)["text"].toString(),"Kol notes");
    }
    void stopAndSendWithoutPaste() {
        Fixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["paste"] = false;
        QVERIFY(f.d.start(prefs).isEmpty());
        QVERIFY(f.d.stop(true).isEmpty());
        QVERIFY(!f.d.capturing());
        f.audio();
        f.api.done("keep this");
        QVERIFY(f.insert.isEmpty());
        QCOMPARE(f.history.lastText(), "keep this");
        prefs["keepText"] = false;
        for (const bool keepAudio : {false, true}) {
            prefs["keepAudio"] = keepAudio;
            QVERIFY(f.d.start(prefs).contains("Save text"));
            QVERIFY(!f.d.busy());
        }
        QCOMPARE(f.capture.size(), 1);
        QCOMPARE(f.api.sent.size(), 1);
    }
    void skipFocusedDelivery() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        QVERIFY(!prefs["pauseOnKolFocus"].toBool());
        prefs["plasmaPaste"] = "copy";
        f.record(prefs);
        const auto id = f.q.front()->id();
        f.record(prefs);
        f.providers[1]->done("second");
        f.providers[0]->done("first");
        QTRY_COMPARE(f.insert.size(), 1);
        const auto tag = f.insert.first()[0].toULongLong();
        f.q.skipDelivery(tag - 1);
        QCOMPARE(f.q.front()->state(), Dictation::State::Inserting);
        f.q.skipDelivery(tag);
        QCOMPARE(f.history.get(id)["text"].toString(), "first");
        const auto result = f.history.outcome(id);
        QVERIFY(result["historyOnly"].toBool());
        QVERIFY(result["completed"].toBool());
        QVERIFY(!result["issue"].toBool());
        QVERIFY(!result["copied"].toBool());
        f.delivered(1, "second");
        QVERIFY(!f.q.busy());
    }
    void clipboardQueue() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["plasmaPaste"] = "copy";
        prefs["keepAudio"] = prefs["keepText"] = false;
        f.record(prefs, true);
        f.providers[0]->done({}, "Rate limit");
        f.record(prefs);
        f.record(prefs);
        f.providers[2]->done("three");
        f.providers[1]->done("two");
        QVERIFY(f.q.resolve(f.q.id(), "retry").isEmpty());
        f.providers[0]->done("one");
        f.delivered(0, "one");
        QVERIFY(!f.insert[0][2].toBool());
        for (int i = 1; i < 3; ++i) {
            QTRY_COMPARE(f.q.front()->issue(), Dictation::Issue::Clipboard);
            QCOMPARE(f.insert.size(), i);
            QVERIFY(f.q.quitReason().contains("clipboard", Qt::CaseInsensitive) ||
                    f.q.quitReason().contains("copy"));
            QVERIFY(f.history.page().isEmpty());
            QVERIFY(f.q.resolve(f.q.id(), "retry").isEmpty());
            f.delivered(i, i == 1 ? "two" : "three");
        }
        QVERIFY(!f.q.busy());
    }
    void copyAfterBlockedPaste() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["keepAudio"] = prefs["keepText"] = false;
        f.record(prefs, true);
        f.providers[0]->done("recover me");
        f.delivered(0, "recover me", "Kol has focus.");
        QVERIFY(f.q.resolve(f.q.id(), "copy").isEmpty());
        QVERIFY(f.q.front()->copyOnly());
        QTRY_COMPARE(f.insert.size(), 2);
        QVERIFY(!f.insert[1][2].toBool());
        f.delivered(1, "recover me", "Clipboard busy");
        QCOMPARE(f.q.front()->issue(), Dictation::Issue::Copy);
        QVERIFY(f.q.resolve(f.q.id(), "retry").isEmpty());
        f.delivered(2, "recover me");
        QVERIFY(!f.q.busy());
        QVERIFY(f.history.page().isEmpty());
    }
    void reuseCompletedSpeech() {
        Fixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["cleanup"] = true;
        QVERIFY(f.d.start(prefs).isEmpty());
        const auto id = f.d.id();
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        f.api.done("already transcribed");
        f.d.cancel();
        QCOMPARE(f.history.parts(id).size(), 1);
        const auto base = requestSnapshot(prefs);
        prefs["groqSource"] = "mods";
        prefs["cleanupPrompt"] = "Updated instructions";
        QVERIFY(Dictation::reuseSpeech(base, requestSnapshot(prefs)));
        auto other = base;
        other["openaiSource"] = "mods";
        QVERIFY(!Dictation::reuseSpeech(base, other));
        QVERIFY(f.d.retryCurrent(id, prefs).isEmpty());
        QCOMPARE(f.d.id(), id);
        QCOMPARE(f.api.sent.size(), 3);
        QVERIFY(f.api.sent.last().cleanup);
        QCOMPARE(f.api.sent.last().request["cleanupPrompt"].toString(), "Updated instructions");
        f.api.done("recovered");
        QCOMPARE(f.history.lastText(), "recovered");
        const auto counts=f.history.stats(QDateTime::currentMSecsSinceEpoch())["reliability"].toObject();
        QVERIFY(counts.isEmpty()); // The initial recording was deliberately canceled.
    }
    void automaticEnter() {
        for (auto mode : {Dictation::Mode::Toggle, Dictation::Mode::Hold}) {
            Fixture f;
            QVERIFY(f.history.open());
            QVERIFY(f.d.start(instantPrefs(), mode, true).isEmpty());
            QVERIFY(f.d.stop().isEmpty());
            QCOMPARE(f.d.automaticEnter(), mode == Dictation::Mode::Toggle);
            f.audio();
            f.api.done("ok");
            QCOMPARE(f.insert.size(), 1);
            QCOMPARE(f.insert.first()[2].toBool(), mode == Dictation::Mode::Toggle);
        }
        Fixture explicitSend;
        QVERIFY(explicitSend.history.open());
        QVERIFY(explicitSend.d.start(instantPrefs(), Dictation::Mode::Toggle, true).isEmpty());
        QVERIFY(explicitSend.d.stop(true).isEmpty());
        QVERIFY(!explicitSend.d.automaticEnter());
    }
    void toggle() {
        Fixture f;
        QVERIFY(f.history.open());
        QVERIFY(f.d.start(instantPrefs()).isEmpty());
        QVERIFY(!f.d.start(instantPrefs()).isEmpty());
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
    void microphoneComparisons() {
        QueueFixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
        prefs["paste"] = false;
        prefs["keepText"] = false;
        prefs["warmSeconds"] = 15;
        prefs["preRoll"] = true;
        prefs["screenEnabled"] = true;
        prefs["cleanup"] = true;
        for (const auto mode : {Dictation::Mode::StartupBenchmark, Dictation::Mode::CompareFormats}) {
            for (const bool stop : {false, true}) {
                QCOMPARE(f.q.start(prefs, mode), QString{});
                QVERIFY(f.q.testing());
                QVERIFY(!f.q.canStart(true));
                QCOMPARE(f.q.mode(), mode);
                QCOMPARE(f.q.current()->preferences(), prefs);
                QVERIFY(!f.q.current()->wantsImage());
                QVERIFY(f.capture.last()[2].toString().isEmpty());
                QVERIFY(f.history.page().isEmpty());
                if (stop)
                    QCOMPARE(f.q.cancel(), QString{});
                f.q.captured(f.capture.last()[0].toULongLong(), 0, {});
                QCOMPARE(f.q.state(), Dictation::State::Idle);
                QVERIFY(f.history.page().isEmpty());
                QVERIFY(f.providers.last()->sent.isEmpty());
                QVERIFY(f.insert.isEmpty());
            }
        }
        // Unknown fields must still be rejected by the settings validator.
        prefs["timedComparison"] = true;
        QVERIFY(!f.q.start(prefs, Dictation::Mode::Test).isEmpty());
    }
    void canceledAudioRetention() {
        for (int mode = 0; mode < 4; ++mode) {
            Fixture f;
            QVERIFY(f.history.open());
            auto prefs = instantPrefs();
            QVERIFY(prefs["keepCanceledAudio"].toBool());
            if (mode == 1) prefs["keepCanceledAudio"] = false;
            if (mode == 2) prefs["keepAudio"] = false;
            if (mode == 3) prefs["keepText"] = false;
            QVERIFY(f.d.start(prefs).isEmpty());
            const auto id = f.d.id();
            QVERIFY(f.d.cancel().isEmpty());
            f.audio();
            QVERIFY(f.api.sent.isEmpty());
            QVERIFY(f.insert.isEmpty());
            QVERIFY(f.history.recover());
            const auto item = f.history.get(id);
            if (mode == 1 || mode == 2) {
                QVERIFY(item.isEmpty());
                QVERIFY(!QFile::exists(f.history.audioPath(id)));
                continue;
            }
            QCOMPARE(item["status"].toString(), "completed");
            QVERIFY(item["hasAudio"].toBool());
            QCOMPARE(item["bytes"].toInteger(), 8192);
            QVERIFY(item["text"].toString().isEmpty());
            QVERIFY(item["request"].toObject().isEmpty());
            auto current = instantPrefs();
            if (mode == 3) current["keepAudio"] = false;
            QVERIFY(f.d.retranscribe(id, current).isEmpty());
            QCOMPARE(f.d.id(), id);
            QTRY_COMPARE(f.api.sent.size(), 1);
            f.api.done("later");
            QCOMPARE(f.history.lastText(), "later");
            QCOMPARE(f.history.page().size(), 1);
            QCOMPARE(f.history.get(id)["created"], item["created"]);
            QCOMPARE(f.history.get(id)["text"].toString(), "later");
            QVERIFY(f.history.get(id)["hasAudio"].toBool());
        }
    }
    void microphoneTestEndsWithoutAnUpload() {
        Fixture f;
        QVERIFY(f.history.open());
        QVERIFY(f.d.start(instantPrefs(), Dictation::Mode::Test).isEmpty());
        f.d.received(f.tag(), {{1}, 9 * BytesPerSecond});
        QCOMPARE(f.stop.size(), 0);
        f.d.received(f.tag(), {{1}, 10 * BytesPerSecond});
        f.d.received(f.tag(), {{1}, 11 * BytesPerSecond});
        QCOMPARE(f.stop.size(), 1);
        f.audio();
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(f.history.page().isEmpty());
        QVERIFY(f.d.start(instantPrefs()).isEmpty());
        f.d.received(f.tag(), {{1}, 12 * BytesPerSecond});
        QCOMPARE(f.d.state(), Dictation::State::Recording);
    }
    void testAndCancel() {
        Fixture f;
        QVERIFY(f.history.open());
        QVERIFY(f.d.start(instantPrefs(), Dictation::Mode::Test).isEmpty());
        QVERIFY(!f.d.stop(true).isEmpty());
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(f.history.page().isEmpty());
        QVERIFY(f.d.start(instantPrefs(), Dictation::Mode::Hold).isEmpty());
        QVERIFY(!f.d.stop(true).isEmpty());
        const auto held = f.d.id();
        QVERIFY(f.d.cancel().isEmpty());
        f.audio();
        QVERIFY(f.history.get(held)["hasAudio"].toBool());
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(f.d.start(instantPrefs()).isEmpty());
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        QVERIFY(f.d.cancel().isEmpty());
        QVERIFY(f.api.stopped);
        const auto old = f.api.tokens.first();
        QVERIFY(f.d.start(instantPrefs()).isEmpty());
        QVERIFY(f.d.stop().isEmpty());
        f.audio();
        emit f.api.completed(old, {"old", {}});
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
        auto p = instantPrefs();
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
        QVERIFY(f.d.start(instantPrefs()).isEmpty());
        f.d.captured(f.tag(), 0, "Microphone disconnected.");
        QCOMPARE(f.ended.first()[1].toString(), "Microphone disconnected.");
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(!f.d.busy());
        QVERIFY(f.d.start(instantPrefs()).isEmpty());
        QVERIFY(f.d.stop().isEmpty());
        f.d.captured(f.tag(), 4, {});
        QVERIFY(f.api.sent.isEmpty());
        QVERIFY(!f.d.busy());
    }
    void retryAfterSwitch() {
        Fixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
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
        QVERIFY(f.d.retryCurrent(id, instantPrefs()).isEmpty());
        QVERIFY(f.d.id() != id);
        QTRY_COMPARE(f.api.sent.size(), 3);
        QCOMPARE(f.api.sent.last().request["provider"].toString(), "openai");
        QCOMPARE(f.api.sent.last().request["model"].toString(), "gpt-transcribe");
        f.api.done("recovered");
        QCOMPARE(f.history.lastText(), "recovered");
        const auto counts=f.history.stats(QDateTime::currentMSecsSinceEpoch())["reliability"].toObject();
        QCOMPARE(counts["count"].toInt(),1);
        QCOMPARE(counts["historyRecovered"].toInt(),1);
        QVERIFY(f.history.get(id)["hasAudio"].toBool());
        QVERIFY(f.insert.isEmpty());
    }
    void checkpointAndVersions() {
        Fixture f;
        QVERIFY(f.history.open());
        auto prefs = instantPrefs();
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
        QVERIFY(f.d.retranscribe(id, instantPrefs()).isEmpty());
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
