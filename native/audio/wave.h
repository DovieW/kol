#pragma once

#include <QAudioFormat>
#include <QFile>
#include <QString>
#include <QVector>

namespace kol {
constexpr int SampleRate = 16000;
constexpr int BytesPerSecond = SampleRate * 2;
constexpr qint64 WaveHeaderSize = 44;
constexpr int WaveWindowBytes = BytesPerSecond / 3;
constexpr qint64 ChunkBytes = 600 * BytesPerSecond;

struct Levels {
    QVector<float> bars;
    qint64 bytes = 0;
    qint64 milliseconds() const { return bytes * 1000 / BytesPerSecond; }
};

// Stateful across device reads, including partial/interleaved PCM frames.
class Normalizer {
  public:
    explicit Normalizer(QAudioFormat format);
    bool usable() const;
    QByteArray convert(QByteArrayView input);
    bool hasPartialFrame() const { return !pending_.isEmpty(); }

  private:
    QAudioFormat format_;
    QByteArray pending_;
    int phase_ = 0;
    double sum_ = 0;
    int count_ = 0;
};

QByteArray waveHeader(qint64 bytes);
QVector<float> waveform(QByteArrayView pcm, int bars);
bool repairWave(const QString& path);
QByteArray wavePart(const QString& path, qint64 offset, qint64 limit = ChunkBytes);
qint64 audioBytes(const QString& path);

class WaveWriter {
  public:
    bool open(const QString& path, bool buffer = false);
    bool commitBuffer();
    bool append(QByteArrayView pcm);
    bool flush();
    bool finish(bool discardBuffer = false);
    qint64 size() const { return size_; }
    bool digitalSilence() const { return size_ > 0 && !hasSignal_; }
    qint64 flushed() const { return flushed_; }

  private:
    QFile file_;
    QByteArray pending_;
    bool buffering_ = false;
    qint64 size_ = 0;
    qint64 flushed_ = 0;
    bool hasSignal_ = false;
};
} // namespace kol
Q_DECLARE_METATYPE(kol::Levels)
