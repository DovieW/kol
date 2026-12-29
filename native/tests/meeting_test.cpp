#include "audio/wave.h"
#include "audio/compressed.h"
#include "core/settings.h"
#include "meetings/mix.h"
#include "meetings/session.h"
#include "meetings/store.h"
#include "meetings/transcription.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

using namespace kol;
namespace {
const QJsonObject prefs = {
    {"provider", "example"}, {"model", "fast"}, {"computer", true}, {"captions", true}};
constexpr int second = BytesPerSecond;
class FakeProvider final : public Provider {
  public:
    QList<QByteArray> uploads;
    quint64 last = 0;
    void start(quint64 token, Submission job) override {
        last = token;
        uploads.append(job.audio.mid(WaveHeaderSize));
    }
    void answer(Outcome result) { emit completed(last, result); }
};
} // namespace

class MeetingTest final : public QObject {
    Q_OBJECT
  private slots:
#ifdef Q_OS_LINUX
    void virtualAudio() {
        // Never open a host microphone or monitor. Use a private PulseAudio
        // server with a dedicated silent source and a generated output tone.
        if (!qEnvironmentVariableIsSet("KOL_TEST_MEETING_AUDIO"))
            QSKIP("Opt-in isolated PulseAudio test");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("sound");
        qputenv("PULSE_SERVER", "unix:" + path.toUtf8());
        qputenv("PULSE_RUNTIME_PATH", dir.filePath("pulse").toUtf8());
        qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
        qputenv("XDG_CONFIG_HOME", dir.filePath("config").toUtf8());
        // Exercise the same lightweight audio backend as the Linux tray.
        qputenv("QT_MEDIA_BACKEND", "fallback");
        qputenv("QT_AUDIO_BACKEND", "pulseaudio");
        QProcess sound;
        QStringList args{
            "-n",
            "--daemonize=no",
            "--exit-idle-time=-1",
            "-L",
            "module-native-protocol-unix socket=" + path + " auth-anonymous=1",
            "-L",
            "module-null-source source_name=kol_meeting_input rate=16000 channels=1 max_latency_msec=10",
            "-L",
            "module-null-sink sink_name=kol_meeting_output rate=16000 channels=1",
            "-L",
            "module-null-source source_name=kol_format_input rate=48000 channels=1 max_latency_msec=10"};
        const auto modules = qEnvironmentVariable("KOL_PULSE_MODULES");
        if (!modules.isEmpty())
            args.prepend("--dl-search-path=" + modules);
        sound.setProcessChannelMode(QProcess::ForwardedChannels);
        sound.start("pulseaudio", args);
        QVERIFY(sound.waitForStarted());
        QTRY_VERIFY(QFileInfo::exists(path));
        const auto device =
            QString::fromLatin1(QByteArray("kol_meeting_input").toBase64(QByteArray::Base64UrlEncoding));
        const QJsonObject opts{{"device", device},
                               {"micFallback", false},
                               {"provider", "openai"},
                               {"model", "gpt-transcribe"}};
        QTRY_VERIFY(!Capture::candidates(Capture::devices(), opts).isEmpty());
        const auto other =
            QString::fromLatin1(QByteArray("kol_format_input").toBase64(QByteArray::Base64UrlEncoding));
        const QJsonObject chosen{{"device", other}, {"micFallback", false}};
        QTRY_VERIFY(!Capture::candidates(Capture::devices(), chosen).isEmpty());
        {
            Capture input;
            QSignalSpy done(&input, &Capture::finished);
            QSignalSpy samples(&input, &Capture::formatResult);
            QSignalSpy active(&input, &Capture::received);
            input.compareFormats(1, chosen);
            QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 17000);
            QCOMPARE(done.last()[1].toLongLong(), 0);
            QVERIFY(!samples.isEmpty());
            const auto result = samples.last()[1].toJsonObject();
            QVERIFY2(result["message"].toString().isEmpty(), qPrintable(result["message"].toString()));
            QCOMPARE(result["rate"].toInt(), 48000);
            QCOMPARE(result["native"].toArray().size(), 3);
            QCOMPARE(result["direct"].toArray().size(), 3);
            QCOMPARE(result["device"].toString(), other);
            QVERIFY(active.isEmpty());
            samples.clear();
            input.compareFormats(2, chosen);
            QTRY_VERIFY(!samples.isEmpty());
            input.stop(2);
            QTRY_COMPARE(done.size(), 2);
            QVERIFY(samples.last()[1].toJsonObject()["message"].toString().contains("stopped"));
            const auto count = samples.size();
            QTest::qWait(300);
            QCOMPARE(samples.size(), count);
            auto benchmark = chosen;
            benchmark["startup"] = QJsonObject{{"warmSeconds", 300}, {"preRoll", true}};
            input.compareFormats(3, benchmark);
            QTRY_COMPARE_WITH_TIMEOUT(done.size(), 3, 30000);
            const auto report = samples.last()[1].toJsonObject();
            QCOMPARE(report["reused"].toInt(), 3);
            QCOMPARE(report["coverage"].toArray().size(), 3);
            QCOMPARE(report["repeatCurrent"].toArray().size(), 3);
            QCOMPARE(report["repeatOff"].toArray().size(), 3);
            QCOMPARE(report["currentRate"], report["offRate"]);
            QCOMPARE(done.last()[1].toLongLong(), 0);
            benchmark["startup"] = QJsonObject{{"warmSeconds", 0}};
            input.compareFormats(4, benchmark);
            QTRY_COMPARE(done.size(), 4);
            QVERIFY(samples.last()[1].toJsonObject()["message"].toString().contains("match"));
            benchmark["startup"] = QJsonObject{{"warmSeconds", 600}, {"preRoll", true}};
            benchmark["device"] = "missing";
            input.compareFormats(5, benchmark);
            QTRY_COMPARE(done.size(), 5);
            QVERIFY(samples.last()[1].toJsonObject()["message"].toString().contains("available"));
            samples.clear();
            benchmark["device"] = other;
            input.compareFormats(6, benchmark);
            QTRY_VERIFY(samples.size() >= 3);
            input.stop(6);
            QTRY_COMPARE(done.size(), 6);
            QVERIFY(samples.last()[1].toJsonObject()["message"].toString().contains("stopped"));
            QVERIFY(active.isEmpty());
        }
        {
            // A pinned USB receiver may stay unplugged across many dictations.
            Capture input;
            QSignalSpy opened(&input, &Capture::opened);
            QSignalSpy ready(&input, &Capture::ready);
            QSignalSpy done(&input, &Capture::finished);
            const QJsonObject fallback{{"device", "absent"}, {"micFallback", true}};
            for (int i = 1; i <= 2; ++i) {
                input.start(i, fallback, dir.filePath(QString("fallback-%1.wav").arg(i)));
                QTRY_COMPARE(ready.size(), i);
                QCOMPARE(opened.size(), i);
                QVERIFY(!opened.last()[2].toBool());
                input.stop(i);
                QTRY_COMPARE(done.size(), i);
                QVERIFY(done.last()[2].toString().contains("only silence"));
            }
        }
        MeetingStore store(dir.path());
        QVERIFY(store.open());
        const auto id = newId();
        QVERIFY(store.create(id, "Synthetic input", 1));
        MeetingSession session(store);
        QSignalSpy levels(&session, &MeetingSession::meter);
        QSignalSpy opened(&session, &MeetingSession::microphone);
        QCOMPARE(session.start(id, opts, true, false), QString{});
        QTRY_COMPARE(session.status()["phase"].toString(), "recording");
        QProcess play;
        play.start("pacat", {"--playback", "--raw", "--channels=1", "--rate=16000", "--format=s16le",
                             "--device=kol_meeting_output"});
        QVERIFY(play.waitForStarted());
        QByteArray tone(second * 7, 0);
        for (int i = 0; i < tone.size(); i += 2)
            qToLittleEndian(qint16(9000 * std::sin(i * 0.1)), tone.data() + i);
        QCOMPARE(play.write(tone), tone.size());
        play.closeWriteChannel();
        QTRY_VERIFY(session.status()["system"] != "starting");
        QVERIFY2(session.status()["system"] == "on",
                 qPrintable(session.status()["systemIssue"].toString()));
        QTRY_VERIFY(!levels.isEmpty() &&
                    levels.last().first().toJsonObject()["computer"].toDouble() > .4);
        QVERIFY(session.mute(true, true).isEmpty());
        QVERIFY(session.mute(false, true).isEmpty());
        // Move the default output to a different sink mid-recording.
        // Playing on the new sink must stay silent until unmuted.
        QCOMPARE(QProcess::execute("pactl", {"load-module", "module-null-sink",
                                             "sink_name=kol_headset", "rate=16000", "channels=1"}), 0);
        QCOMPARE(QProcess::execute("pactl", {"set-default-sink", "kol_headset"}), 0);
        QProcess headset;
        headset.start("pacat", {"--playback", "--raw", "--channels=1", "--rate=16000", "--format=s16le",
                                "--device=kol_headset"});
        QVERIFY(headset.waitForStarted());
        QCOMPARE(headset.write(tone), tone.size());
        headset.closeWriteChannel();
        play.kill();
        play.waitForFinished(2000);
        const auto unmuted = session.position();
        QTRY_VERIFY(session.position() >= unmuted + second);
        QCOMPARE(levels.last().first().toJsonObject()["computer"].toDouble(), 0.);
        QVERIFY(session.status()["computerMuted"].toBool());
        QVERIFY(session.mute(true, false).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(levels.last().first().toJsonObject()["computer"].toDouble() > .4, 6000);
        QVERIFY(session.mute(true, true).isEmpty());
        const auto muted = session.position();
        QTRY_VERIFY(session.position() >= muted + second);
        QVERIFY(session.pause().isEmpty());
        QTRY_VERIFY(!session.recording());
        QCOMPARE(store.summary(id)["status"], "draft");
        const auto saved = wavePart(store.wave(id, 1), 0);
        QVERIFY(!saved.isEmpty());
        QVERIFY(saved.mid(WaveHeaderSize).count(char(0)) < saved.size() - WaveHeaderSize);
        QCOMPARE(saved.last(second / 2), QByteArray(second / 2, 0));
        headset.kill();
        headset.waitForFinished(2000);
        QVERIFY(session.start(id, opts, false, false).isEmpty());
        QTRY_VERIFY(session.position() > saved.size());
        QVERIFY(session.pause(true).isEmpty());
        QTRY_VERIFY(!session.recording());
        QCOMPARE(opened.size(), 1);
        QCOMPARE(store.summary(id)["status"], "completed");
        QCOMPARE(store.detail(id)["files"].toArray().size(), 2);
        QCOMPARE(store.pending(id), 0);
        sound.terminate();
        QVERIFY(sound.waitForFinished(3000));
    }
#endif
    void offlineGapFill() {
        QTemporaryDir dir;
        MeetingStore store(dir.path());
        QVERIFY(store.open());
        const auto id = newId();
        MeetingTake take;
        QVERIFY(store.create(id, "Network test", 1));
        QVERIFY(store.begin(id, prefs, take));
        FakeProvider fake;
        MeetingTranscription tx(store, fake);
        QSignalSpy lines(&tx, &MeetingTranscription::line);
        tx.start(id, prefs, true);
        WaveWriter writer;
        QVERIFY(writer.open(store.wave(id, take.part)));
        for (int i = 1; i <= 3; ++i) {
            QVERIFY(writer.append(QByteArray(second, char(i))));
            QVERIFY(store.checkpoint(take, second * i, true));
            tx.committed();
            if (i == 1)
                fake.answer({"first", {}});
            if (i == 2)
                fake.answer({{}, "Offline", ProviderFailure::Unconfirmed});
        }
        QCOMPARE(fake.uploads.size(), 2);
        QCOMPARE(store.pending(id), 2);
        QVERIFY(tx.status()["reconnecting"].toBool());
        QVERIFY(writer.finish());
        QVERIFY(store.close(take, 3 * second, true));
        tx.captureEnded();
        QTRY_COMPARE(fake.uploads.size(), 3);
        QCOMPARE(fake.uploads[0], QByteArray(second, 1));
        QCOMPARE(fake.uploads[1], QByteArray(second, 2));
        QCOMPARE(fake.uploads[2], fake.uploads[1]);
        fake.answer({"second", {}});
        QTRY_COMPARE(fake.uploads.size(), 4);
        QCOMPARE(fake.uploads[3], QByteArray(second, 3));
        fake.answer({"third", {}});
        QTRY_VERIFY(!tx.active());
        QCOMPARE(store.pending(id), 0);
        QCOMPARE(lines.size(), 3);
        QString error;
        QCOMPARE(store.text(id, false, error), "first\nsecond\nthird");
    }
    void noDuplicateOnLateResult() {
        QTemporaryDir dir;
        MeetingStore store(dir.path());
        QVERIFY(store.open());
        const auto id = newId();
        MeetingTake take;
        QVERIFY(store.create(id, "Late test", 1));
        QVERIFY(store.begin(id, prefs, take));
        WaveWriter writer;
        QVERIFY(writer.open(store.wave(id, 1)));
        QVERIFY(writer.append(QByteArray(second, 'm')));
        QVERIFY(writer.finish());
        QVERIFY(store.close(take, second, false));
        FakeProvider fake;
        MeetingTranscription tx(store, fake);
        tx.start(id, prefs, false);
        const auto first = fake.last;
        tx.cancel();
        fake.answer({"late", {}});
        QCOMPARE(store.pending(id), 1);
        tx.start(id, prefs, false);
        emit fake.completed(first, {"late", {}});
        QCOMPARE(store.pending(id), 1);
        fake.answer({{}, "Access denied", ProviderFailure::AccessDenied});
        QVERIFY(!tx.active());
        QCOMPARE(tx.status()["issue"], "Access denied");
        tx.start(id, prefs, false);
        fake.answer({{}, "No speech", ProviderFailure::NoSpeech});
        QCOMPARE(store.pending(id), 0);
        QVERIFY(store.captions(id, false)["lines"].toArray().isEmpty());
    }
    void mixer() {
        MeetingMix mix;
        auto pcm = [](int v, int bytes = 2) {
            QByteArray data(bytes, 0);
            for (int i = 0; i < bytes; i += 2)
                qToLittleEndian<qint16>(qint16(v), data.data() + i);
            return data;
        };
        auto mic = pcm(30000);
        mix.push(pcm(5000));
        QVERIFY(!mix.mix(mic));
        QCOMPARE(mic, pcm(32767));
        QCOMPARE(mix.micLevel(), 30000);
        QCOMPARE(mix.computerLevel(), 5000);
        QVERIFY(mix.hasSpeech());
        mix.muteMic(true);
        mic = pcm(30000);
        mix.push(pcm(-9000));
        mix.mix(mic);
        QCOMPARE(mic, pcm(-9000));
        mix.push(pcm(99));
        mix.muteComputer(true);
        mix.push(pcm(78));
        mic = pcm(30000);
        mix.mix(mic);
        QCOMPARE(mic, pcm(0));
        mix.muteComputer(false);
        mix.muteMic(false);
        mic = pcm(21000);
        mix.mix(mic);
        QCOMPARE(mic, pcm(21000));
        mix.muteMic(true);
        mix.push(pcm(76, second));
        mic = pcm(1234, MeetingMix::capacity + 2);
        mix.mix(mic);
        QCOMPARE(mic, pcm(76, MeetingMix::capacity) + pcm(0));
        mix.resetSpan();
        mic = pcm(4567, second * 5);
        QVERIFY(mix.mix(mic));
        QVERIFY(!mix.hasSpeech());
        QCOMPARE(mic, pcm(0, second * 5));
        mix.muteMic(false);
        mix.resetSpan();
        mic = pcm(-1000, second * 5);
        QVERIFY(!mix.mix(mic));
        mic = pcm(0, second / 2);
        QVERIFY(mix.mix(mic));
        QVERIFY(mix.hasSpeech());
    }

    void crashAndResume() {
        QTemporaryDir dir;
        const auto id = newId();
        MeetingTake take;
        {
            MeetingStore store(dir.path());
            QVERIFY(store.open());
            QVERIFY(store.create(id, "Working group", 10000));
            QVERIFY(store.begin(id, prefs, take));
            MeetingTake extra;
            QVERIFY(!store.begin(id, prefs, extra));
            QVERIFY(!store.erase(id));
            QVERIFY(!store.finishDraft(id));
            WaveWriter w;
            QVERIFY(w.open(store.wave(id, take.part)));
            QVERIFY(w.append(QByteArray(5 * second, 's')));
            QVERIFY(store.checkpoint(take, 5 * second, false)); // Silence
            QCOMPARE(store.pending(id), 0);
            QVERIFY(w.append(QByteArray(7 * second, 'x')));
            QVERIFY(store.checkpoint(take, 12 * second, true));
            const auto span = store.next(id);
            QCOMPARE(span.position, 5 * second);
            QCOMPARE(store.read(span), QByteArray(7 * second, 'x'));
            QVERIFY(store.resolve(span, "First caption", prefs));
            QVERIFY(!store.resolve(span, "duplicate", prefs));
            QVERIFY(store.edit(id, "Roadmap", "Café", 0));
            QVERIFY(!store.edit(id, "Stale edit", "Lost!", 0));
            QVERIFY(w.append(QByteArray(15 * second, 'y')));
            // Simulate exit before the next checkpoint and WAV length update.
        }
        MeetingStore store(dir.path());
        QVERIFY(store.open());
        QFile partial(store.wave(id, 1) + ".packing-abcdef");
        QFile unrelated(store.wave(id, 1) + ".packing-keep");
        QVERIFY(partial.open(QIODevice::WriteOnly));
        QVERIFY(unrelated.open(QIODevice::WriteOnly));
        partial.close();
        unrelated.close();
        QVERIFY(store.recover());
        QVERIFY(!partial.exists());
        QVERIFY(unrelated.exists());
        QVERIFY(store.recover());
        auto row = store.detail(id);
        QCOMPARE(row["title"], "Roadmap");
        QCOMPARE(row["notes"], "Café");
        QCOMPARE(row["status"], "draft");
        QCOMPARE(row["seconds"], 27);
        QCOMPARE(row["words"], 2);
        QCOMPARE(row["captions"], true);
        QCOMPARE(row["files"].toArray().size(), 1);
        QCOMPARE(row["lines"].toArray().size(), 1);
        QCOMPARE(audioBytes(store.wave(id, 1)), 27 * second);
        QCOMPARE(store.pending(id), 2);
        const auto gap = store.next(id);
        QCOMPARE(gap.offset, 12 * second);
        QCOMPARE(gap.bytes, 12 * second);
        QCOMPARE(store.read(gap), QByteArray(12 * second, 'y'));
        // Seeking pending captions in a packed take uses the same PCM offsets.
        const auto source = store.wave(id, 1);
        compressRecording(this, source, {});
        QTRY_COMPARE_WITH_TIMEOUT(store.wave(id, 1), opusPath(source), 5000);
        QCOMPARE(store.read(gap).size(), gap.bytes);
        QCOMPARE(audioBytes(store.wave(id, 1)), 27 * second);
        QVERIFY(store.resolve(gap, "Recovered", prefs));
        QVERIFY(store.resolve(store.next(id), "tail", prefs));
        QVERIFY(store.begin(id, prefs, take));
        QCOMPARE(take.base, 27 * second);
        QCOMPARE(take.part, 2);
        WaveWriter w;
        QVERIFY(w.open(store.wave(id, 2)));
        QVERIFY(w.append(QByteArray(second, 'z')));
        QVERIFY(w.finish());
        QVERIFY(store.close(take, second, true));
        QVERIFY(!store.begin(id, prefs, take));
        const auto last = store.next(id);
        QCOMPARE(last.position, 27 * second);
        QCOMPARE(last.offset, 0);
        QCOMPARE(store.read(last), QByteArray(second, 'z'));
        QString error;
        QVERIFY(store.text(id, true, error).contains("0:00:27  [Pending transcription]"));
        QVERIFY(store.resolve(last, "new words", prefs));
        QVERIFY(store.revise(id, last.position, "new words", "Three new words"));
        QVERIFY(!store.revise(id, last.position, "new words", "discard"));
        QCOMPARE(store.pending(id), 0);
        QCOMPARE(store.text(id, false, error), "First caption\nRecovered\ntail\nThree new words");
        row = store.detail(id);
        QCOMPARE(row["words"], 7);
        QCOMPARE(row["seconds"], 28);
        QCOMPARE(row["status"], "completed");
        QCOMPARE(row["files"].toArray().size(), 2);
        MeetingStore reader(dir.path());
        QVERIFY(reader.open(true));
        QCOMPARE(reader.page({{"search", "CAFE\u0301"}}).size(), 1);
        QCOMPARE(reader.page({{"search", "CAPTION"}}).size(), 1);
        QVERIFY(reader.page({{"search", "Lost!"}}).isEmpty());
        QCOMPARE(
            reader
                .page({{"filters", QJsonObject{{"secondsMin", 28}, {"wordsMax", 7}, {"model", "FAST"}}}})
                .size(),
            1);
        QVERIFY(reader.page({{"filters", QJsonObject{{"secondsMin", 29}}}}).isEmpty());
        QVERIFY(reader.page({{"before", QJsonObject{{"started", 10000}, {"id", id}}}}).isEmpty());
        const auto path = store.folder(id);
        QVERIFY(store.erase(id));
        QVERIFY(!QDir(path).exists());
        QVERIFY(reader.detail(id).isEmpty());
    }

    void localOnly() {
        QTemporaryDir dir;
        MeetingStore store(dir.path());
        QVERIFY(store.open());
        const auto id = newId();
        QVERIFY(!store.create("../../outside", "Sample", 1));
        QVERIFY(store.wave(id, 0).isEmpty());
        QVERIFY(store.image(id, "../outside").isEmpty());
        QVERIFY(store.create(id, "Local only", 1));
        MeetingTake take;
        QVERIFY(store.begin(id, {}, take));
        WaveWriter w;
        QVERIFY(w.open(store.wave(id, 1)));
        QVERIFY(w.append(QByteArray(60 * second, 'g')));
        QVERIFY(w.finish());
        QVERIFY(store.checkpoint(take, 30 * second, true));
        QVERIFY(store.close(take, 60 * second, false));
        QCOMPARE(store.pending(id), 0);
        QVERIFY(store.finishDraft(id));
        const auto key = newId();
        QFile image(store.image(id, key));
        QVERIFY(!store.attach(id, key, 0));
        QVERIFY(image.open(QIODevice::WriteOnly));
        image.close();
        QVERIFY(store.attach(id, key, 100));
        QCOMPARE(store.detail(id)["images"].toArray().size(), 1);
        QVERIFY(!store.removeImage(id, "../outside"));
        QVERIFY(store.removeImage(id, key));
        QVERIFY(!image.exists());
        QVERIFY(store.detail(id)["images"].toArray().isEmpty());
        QVERIFY(store.erase(id));
    }

    void longOfflineMeeting() {
        // Replay metadata for two continuous two-hour takes. No need to
        // allocate 460 MB of audio to verify paging and the recovery queue.
        QTemporaryDir dir;
        MeetingStore store(dir.path());
        QVERIFY(store.open());
        const auto id = newId();
        QVERIFY(store.create(id, "Offline", 1234));
        MeetingTake take;
        const qint64 turn = 12LL * second;
        const int count = 1200;
        for (int part = 0; part < 2; ++part) {
            QVERIFY(store.begin(id, prefs, take));
            QCOMPARE(take.base, turn * count / 2 * part);
            QVERIFY(store.close(take, turn * count / 2, part == 1));
        }
        QCOMPARE(store.pending(id), count);
        QString error;
        QCOMPARE(store.text(id, false, error).count("[Pending transcription]"), count);
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < count; ++i) {
            const auto span = store.next(id);
            QCOMPARE(span.position, i * turn);
            QCOMPARE(span.offset, (i % (count / 2)) * turn);
            QCOMPARE(span.part, i < count / 2 ? 1 : 2);
            QVERIFY(store.resolve(span, "Phrase " + QString::number(i), prefs));
        }
        const auto backfill = timer.restart();
        QVERIFY(!store.next(id));
        const auto detail = store.detail(id);
        QCOMPARE(detail["pending"].toInt(), 0);
        QCOMPARE(detail["words"].toInt(), 2 * count);
        QCOMPARE(detail["seconds"].toInt(), 14400);
        QCOMPARE(detail["lines"].toArray().size(), 80);
        QCOMPARE(detail["lines"].toArray().first().toObject()["position"].toInteger(), 0);
        QCOMPARE(detail["hasEarlier"], false);
        QCOMPARE(detail["hasLater"], true);
        auto cursor = -1LL;
        for (int i = 0; i < count; i += 80) {
            const auto slice = store.captions(id, true, cursor);
            const auto page = slice["lines"].toArray();
            QCOMPARE(page.size(), 80);
            QCOMPARE(page.first().toObject()["position"].toInteger(), i * turn);
            QCOMPARE(slice["hasEarlier"].toBool(), i > 0);
            QCOMPARE(slice["hasLater"].toBool(), i + 80 < count);
            cursor = page.last().toObject()["position"].toInteger();
        }
        QCOMPARE(cursor, (count - 1) * turn);
        cursor = -1;
        for (int i = count; i > 0; i -= 80) {
            const auto slice = store.captions(id, false, cursor);
            QCOMPARE(slice["hasEarlier"].toBool(), i > 80);
            QCOMPARE(slice["hasLater"].toBool(), i < count);
            const auto page = slice["lines"].toArray();
            QCOMPARE(page.size(), 80);
            QCOMPARE(page.last().toObject()["position"].toInteger(), (i - 1) * turn);
            cursor = page.first().toObject()["position"].toInteger();
        }
        QCOMPARE(cursor, 0);
        QVERIFY(store.captions(id, false, cursor)["lines"].toArray().isEmpty());
        QVERIFY(store.revise(id, turn, "Phrase 1", "A revised phrase"));
        QCOMPARE(store.summary(id)["words"].toInt(), 2 * count + 1);
        QCOMPARE(store.page({{"search", "revised"}}).size(), 1);
        const auto transcript = store.text(id, true, error);
        QVERIFY(error.isEmpty());
        QVERIFY(transcript.contains("2:00:00  Phrase 600"));
        QVERIFY(transcript.endsWith("3:59:48  Phrase 1199"));
        qInfo() << "Four hours of metadata, 1200 caption commits in" << backfill
                << "ms, page traversal, edit, search and export in" << timer.elapsed() << "ms";
        QVERIFY(store.erase(id));
    }
    void longMeetingHasBoundedPages() {
        QTemporaryDir dir;
        MeetingStore store(dir.path());
        QVERIFY(store.open());
        const auto id = newId();
        QVERIFY(store.create(id, "Planning", 1));
        MeetingTake take;
        QVERIFY(store.begin(id, prefs, take));
        QVERIFY(store.close(take, 1020LL * second, false));
        QCOMPARE(store.pending(id), 85);
        for (int i = 0; i < 85; ++i)
            QVERIFY(store.resolve(store.next(id), QString::number(i), prefs));
        const auto page = store.detail(id);
        const auto opening = page["lines"].toArray();
        QCOMPARE(opening.size(), 80);
        QCOMPARE(opening.first().toObject()["text"], "0");
        const auto tail = store.captions(id, true, opening.last().toObject()["position"].toInteger());
        QCOMPARE(tail["lines"].toArray().size(), 5);
        QCOMPARE(tail["hasLater"], false);
        MeetingTake resumed;
        QVERIFY(store.begin(id, prefs, resumed));
        const auto active = store.detail(id);
        QCOMPARE(active["hasEarlier"], true);
        QCOMPARE(active["hasLater"], false);
        const auto newest = active["lines"].toArray();
        QCOMPARE(newest.size(), 80);
        QCOMPARE(newest.first().toObject()["text"], "5");
        QCOMPARE(newest.last().toObject()["text"], "84");
        const auto earlier =
            store.captions(id, false, newest.first().toObject()["position"].toInteger())["lines"]
                .toArray();
        QVERIFY(store.close(resumed, 0, true));
        QCOMPARE(earlier.size(), 5);
        QCOMPARE(earlier.first().toObject()["text"], "0");
        QVERIFY(store.erase(id));
    }
};

QTEST_GUILESS_MAIN(MeetingTest)
#include "meeting_test.moc"
