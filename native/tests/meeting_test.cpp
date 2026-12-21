#include "audio/wave.h"
#include "core/settings.h"
#include "meetings/store.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace kol;
namespace {
const QJsonObject prefs = {
    {"provider", "example"}, {"model", "fast"}, {"computer", true}, {"captions", true}};
constexpr int second = BytesPerSecond;
} // namespace

class MeetingTest final : public QObject {
    Q_OBJECT
  private slots:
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
        QVERIFY(store.recover());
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
        const auto newest = store.lines(id);
        QCOMPARE(newest.size(), 80);
        QCOMPARE(newest.first().toObject()["text"], "5");
        QCOMPARE(newest.last().toObject()["text"], "84");
        const auto earlier = store.lines(id, newest.first().toObject()["position"].toInteger());
        QCOMPARE(earlier.size(), 5);
        QCOMPARE(earlier.first().toObject()["text"], "0");
        QVERIFY(store.erase(id));
    }
};

QTEST_GUILESS_MAIN(MeetingTest)
#include "meeting_test.moc"
