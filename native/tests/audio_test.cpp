#include "audio/capture.h"
#include "audio/compressed.h"
#include "audio/wave.h"
#include "audio/wave_import.h"
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

using namespace kol;

class AudioTest final : public QObject {
    Q_OBJECT
  private slots:
    void bufferedCapture() {
        QTemporaryDir tmp;
        WaveWriter writer;
        const QByteArray pcm(BytesPerSecond, 'x');
        for (int mode : {0, 1, 2}) {
            const auto path = tmp.filePath(QString::number(mode) + ".wav");
            QVERIFY(writer.open(path, true));
            QVERIFY(writer.append(pcm));
            QCOMPARE(writer.size(), pcm.size());
            QCOMPARE(QFileInfo(path).size(), WaveHeaderSize);
            if (mode == 2) {
                QVERIFY(writer.commitBuffer());
                QCOMPARE(writer.flushed(), pcm.size());
                QVERIFY(writer.append(pcm));
            }
            QVERIFY(writer.finish(mode == 0));
            QCOMPARE(QFileInfo(path).size(), WaveHeaderSize + mode * pcm.size());
            if (mode)
                QCOMPARE(audioBytes(path), mode * pcm.size());
        }
    }
    void compressedAudio() {
        QTemporaryDir tmp;
        for (int frames : {1, 160, 216, 320, 15896, 16000, 34000, 160000}) {
            const auto path = tmp.filePath(QString::number(frames)+".wav");
            WaveWriter writer;
            QVERIFY(writer.open(path));
            QByteArray pcm(frames * 2, Qt::Uninitialized);
            for (int i = 0; i < frames; ++i)
                qToLittleEndian<qint16>(qint16(18000 * qSin(i * .12)), pcm.data() + 2*i);
            QVERIFY(writer.append(pcm));
            QVERIFY(writer.finish());
            bool published = false;
            compressRecording(this, path, [&] { published = true; });
            QTRY_VERIFY_WITH_TIMEOUT(published, 3000);
            const auto packed = savedAudioPath(path);
            QCOMPARE(packed, opusPath(path));
            QVERIFY(!QFileInfo::exists(path));
            QCOMPARE(audioBytes(packed), pcm.size());
            const auto wav = wavePart(packed, 0);
            QCOMPARE(wav.size(), pcm.size() + WaveHeaderSize);
            QCOMPARE(wav.left(WaveHeaderSize), waveHeader(pcm.size()));
            if (frames > 30000) {
                QVERIFY(QFileInfo(packed).size() < pcm.size()/8);
                const auto section = wavePart(packed, 31000, 10000);
                QCOMPARE(section.size(), WaveHeaderSize + 10000);
                QVERIFY(section.mid(WaveHeaderSize) != QByteArray(10000, 0));
                QVERIFY(opusPcm(packed, pcm.size()-2, 4).isEmpty());
                QCOMPARE(wavePart(packed, pcm.size()-2).size(), WaveHeaderSize+2);
                QFile broken(packed);
                QVERIFY(broken.open(QIODevice::ReadWrite));
                QVERIFY(broken.seek(170));
                const auto byte = broken.read(1)[0];
                QVERIFY(broken.seek(170));
                QVERIFY(broken.putChar(char(byte ^ 1)));
                broken.close();
                QVERIFY(wavePart(packed, 0).isEmpty());
            }
        }
    }
    void deletedDuringCompression() {
        QTemporaryDir tmp;
        const auto path = tmp.filePath("removed.wav");
        WaveWriter writer;
        QVERIFY(writer.open(path));
        QVERIFY(writer.append(QByteArray(BytesPerSecond, 0)));
        QVERIFY(writer.finish());
        compressRecording(this, path, [] { QFAIL("Deleted recording was published"); });
        QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
        QVERIFY(QFile::remove(path));
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(QDir(tmp.path()).entryList(QDir::Files).isEmpty());
    }
    void kolbooWaveFormats() {
        QTemporaryDir tmp;
        const auto input=tmp.filePath("source.wav");
        const auto out=tmp.filePath("converted.wav");
        for (const auto rate:{16000,44100,48000,64000,96000}) for (int bits:{8,16,24,32,64}) {
            const int stride=2*bits/8;
            const int bytes=rate*stride;
            auto header=waveHeader(bytes);
            qToLittleEndian<quint16>(bits>=32?3:1,header.data()+20);
            qToLittleEndian<quint16>(2,header.data()+22);
            qToLittleEndian<quint32>(rate,header.data()+24);
            qToLittleEndian<quint32>(bytes,header.data()+28);
            qToLittleEndian<quint16>(stride,header.data()+32);
            qToLittleEndian<quint16>(bits,header.data()+34);
            header.insert(36,QByteArray("JUNK\x01\x00\x00\x00X\0",10));
            qToLittleEndian<quint32>(header.size()+bytes-8,header.data()+4);
            QFile data(input);
            QVERIFY(data.open(QIODevice::WriteOnly));
            QCOMPARE(data.write(header),header.size());
            QCOMPARE(data.write(QByteArray(bytes,0)),bytes);
            data.close();
            const auto desc=inspectWave(QFileInfo(input));
            QVERIFY(!desc.canonical);
            QCOMPARE(desc.format.sampleRate(),rate);
            QCOMPARE(desc.pcmBytes,BytesPerSecond);
            QVERIFY(convertWave(input,desc,out));
            QCOMPARE(audioBytes(out),BytesPerSecond);
            QVERIFY(!convertWave(input,desc,out));
            QVERIFY(QFile::remove(out));
            QVERIFY(!convertWave(input,desc,out,[]{return true;}));
            QVERIFY(!QFileInfo::exists(out));
            QVERIFY(data.resize(bytes-1));
            QVERIFY(!inspectWave(QFileInfo(input)).valid());
        }
    }
    void preRollWindow() {
        PreRoll roll;
        roll.push(QByteArray(BytesPerSecond, 'a'));
        QCOMPARE(roll.bytes().size(), BytesPerSecond / 2);
        roll.push("bb");
        QVERIFY(roll.bytes().endsWith("abb"));
        QCOMPARE(roll.bytes().size(), BytesPerSecond / 2);
        roll.clear();
        QVERIFY(roll.bytes().isEmpty());
    }
    void fallbackOrder() {
        QJsonArray devices{QJsonObject{{"id", "a"}, {"default", true}}, QJsonObject{{"id", "b"}},
                           QJsonObject{{"id", "c"}}, QJsonObject{{"id", "d"}}};
        QJsonObject p{{"device", "c"},
                      {"micFallback", true},
                      {"microphones", QJsonArray{QJsonObject{{"id", "b"}, {"enabled", true}},
                                                 QJsonObject{{"id", "d"}, {"enabled", false}}}}};
        QString automatic;
        QCOMPARE(Capture::candidates(devices, p, &automatic), QStringList({"c", "b", "a"}));
        QCOMPARE(automatic, "b");
        p["device"] = "missing";
        QCOMPARE(Capture::candidates(devices, p), QStringList({"b", "a", "c"}));
        p["micFallback"] = false;
        QVERIFY(Capture::candidates(devices, p, &automatic).isEmpty());
        QCOMPARE(automatic, "a");
        QVERIFY(Capture::candidates({}, p, &automatic).isEmpty());
        QVERIFY(automatic.isEmpty());
        p["device"] = "";
        QCOMPARE(Capture::candidates(devices, p), QStringList({"a"}));
    }
    void normalization() {
        QAudioFormat format;
        format.setSampleRate(48000);
        format.setChannelCount(2);
        format.setSampleFormat(QAudioFormat::Int16);
        Normalizer whole(format), split(format);
        QByteArray raw;
        for (int i = 0; i < 4800; ++i) {
            const qint16 pair[] = {16384, 0};
            raw.append(reinterpret_cast<const char*>(pair), sizeof(pair));
        }
        const auto expected = whole.convert(raw);
        QCOMPARE(expected.size(), 3200);
        QVERIFY(qAbs(qFromLittleEndian<qint16>(expected.data()) - 8192) <= 1);
        QByteArray pieces;
        for (int i = 0; i < raw.size(); i += 13)
            pieces += split.convert(raw.mid(i, 13));
        QCOMPARE(pieces, expected);
        QVERIFY(!split.hasPartialFrame());
        split.convert("a");
        QVERIFY(split.hasPartialFrame());
        QVERIFY(!Normalizer(QAudioFormat{}).usable());
        format.setSampleRate(8000);
        QCOMPARE(Normalizer(format).convert(raw).size(), raw.size());
    }
    void deviceBlocks() {
        // Have a channel, a sample and a non-integral resampling period
        // straddle different reads. A chunk boundary cannot start a new clock.
        QRandomGenerator random(1234);
        for (const auto rate : {8000, 16000, 44100, 48000, 64000, 96000, 384000}) {
            for (const auto type : {QAudioFormat::Int16, QAudioFormat::Float, QAudioFormat::Int32}) {
                for (const int channels : {1, 2}) {
                    QAudioFormat format;
                    format.setSampleRate(rate);
                    format.setSampleFormat(type);
                    format.setChannelCount(channels);
                    QByteArray data(format.bytesPerFrame() * (rate / 10), Qt::Uninitialized);
                    for (qsizetype i = 0; i < data.size(); i += 4)
                        qToUnaligned(random.generate(), data.data() + i);
                    Normalizer whole(format), split(format);
                    const auto reference = whole.convert(data);
                    QCOMPARE(reference.size(), BytesPerSecond / 10);
                    if (rate == SampleRate && channels == 1 && type == QAudioFormat::Int16)
                        QCOMPARE(reference, data);
                    QByteArray result;
                    for (auto part = QByteArrayView(data); !part.isEmpty();) {
                        const auto n = qMin(qsizetype(random.bounded(1, 2048)), part.size());
                        result += split.convert(part.first(n));
                        part = part.sliced(n);
                    }
                    QCOMPARE(result, reference);
                    QVERIFY(!split.hasPartialFrame());
                }
            }
        }
    }
    void levels() {
        QByteArray pcm(1000, 0);
        QCOMPARE(waveform(pcm, 10), QVector<float>(10, 0));
        qToLittleEndian(qint16(-32768), pcm.data() + 80);
        qToLittleEndian(qint16(328), pcm.data() + 140);
        const auto bars = waveform(pcm, 10);
        QCOMPARE(bars[0], 1.f);
        QVERIFY(bars[1] > 0.1f && bars[1] < 0.3f);
        QCOMPARE(bars[2], 0.f);
        QVERIFY(waveform({}, 3).isEmpty());
    }
    void digitalSilence() {
        QTemporaryDir dir;
        WaveWriter writer;
        QVERIFY(writer.open(dir.filePath("quiet.wav")));
        QVERIFY(!writer.digitalSilence());
        QVERIFY(writer.append(QByteArray(BytesPerSecond, 0)));
        QVERIFY(writer.digitalSilence());
        QVERIFY(writer.append(QByteArray::fromHex("0100")));
        QVERIFY(writer.append(QByteArray(BytesPerSecond, 0)));
        QVERIFY(writer.finish());
        QVERIFY(!writer.digitalSilence());
        QVERIFY(writer.open(dir.filePath("silent.wav")));
        QVERIFY(writer.append(QByteArray(BytesPerSecond, 0)));
        QVERIFY(writer.finish());
        QVERIFY(writer.digitalSilence());
    }
    void persistence() {
        QTemporaryDir dir;
        QString path = dir.filePath("sound.wav");
        WaveWriter writer;
        QVERIFY(writer.open(path));
        QVERIFY(!writer.open(path));
        QVERIFY(!writer.append("1"));
        const QByteArray pcm(8192, 'a');
        QVERIFY(writer.append(pcm));
        QVERIFY(writer.finish());
        QCOMPARE(audioBytes(path), pcm.size());
        const auto source = inspectWave(QFileInfo(path));
        QVERIFY(source.canonical);
        QCOMPARE(source.offset, WaveHeaderSize);
        QCOMPARE(source.pcmBytes, pcm.size());
        QCOMPARE(wavePart(path, 0), waveHeader(8192) + pcm);
        QCOMPARE(wavePart(path, 8190, 4), waveHeader(2) + pcm.last(2));
        QVERIFY(wavePart(path, 1).isEmpty());
        QVERIFY(wavePart(path, 8192).isEmpty());
        QVERIFY(!writer.open(path));
    }
    void crashRecovery() {
        QTemporaryDir dir;
        QString path = dir.filePath("unfinished.wav");
        {
            WaveWriter writer;
            QVERIFY(writer.open(path));
            QVERIFY(writer.append(QByteArray(9900, 'z')));
        }
        QFile partial(path);
        QVERIFY(partial.open(QIODevice::Append));
        QCOMPARE(partial.write("!"), 1);
        partial.close();
        QCOMPARE(audioBytes(path), -1);
        QVERIFY(!inspectWave(QFileInfo(path)).valid());
        QVERIFY(repairWave(path));
        QCOMPARE(audioBytes(path), 9900);
        QCOMPARE(wavePart(path, 0).mid(44), QByteArray(9900, 'z'));
        QVERIFY(repairWave(path));
        QVERIFY(partial.open(QIODevice::WriteOnly));
        partial.write(QByteArray(128, '!'));
        partial.close();
        QVERIFY(!repairWave(path));
        QCOMPARE(partial.size(), 128);
        QVERIFY(!repairWave(dir.filePath("absent")));
    }
};
QTEST_GUILESS_MAIN(AudioTest)
#include "audio_test.moc"
