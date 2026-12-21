#include "wave.h"

#include <QDataStream>
#include <QFileInfo>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <limits>

namespace kol {
namespace {
constexpr qint64 MaxBytes = qint64(std::numeric_limits<quint32>::max()) - 36;

bool validBytes(qint64 n) {
    return n >= 0 && n <= MaxBytes && n % 2 == 0;
}

bool isCanonical(const QByteArray& header) {
    // A process can die between either of the two size updates. Independently
    // validate the PCM format and markers; recover length from the file itself.
    const auto reference = waveHeader(0);
    return header.size() == WaveHeaderSize && header.first(4) == reference.first(4) &&
           header.mid(8, 32) == reference.mid(8, 32);
}

bool finalize(QFile& file, qint64 n) {
    const auto header = waveHeader(n);
    return !header.isEmpty() && file.seek(0) && file.write(header) == header.size() && file.flush();
}
} // namespace

Normalizer::Normalizer(QAudioFormat format) : format_(format) {
}
bool Normalizer::usable() const {
    return format_.isValid() && format_.channelCount() <= 64 && format_.sampleRate() <= 768000 &&
           format_.bytesPerFrame() > 0;
}
QByteArray Normalizer::convert(QByteArrayView input) {
    if (!usable())
        return {};
    pending_.append(input.data(), input.size());
    const auto stride = format_.bytesPerFrame();
    const auto size = pending_.size() / stride * stride;
    QByteArray result;
    result.reserve((size / stride * SampleRate / format_.sampleRate() + 1) * 2);
    for (qsizetype frame = 0; frame < size; frame += stride) {
        double value = 0;
        for (int ch = 0; ch < format_.channelCount(); ++ch) {
            const auto sample = format_.normalizedSampleValue(pending_.constData() + frame +
                                                              ch * format_.bytesPerSample());
            if (std::isfinite(sample))
                value += std::clamp(sample, -1.f, 1.f);
        }
        sum_ += value / format_.channelCount();
        ++count_;
        phase_ += SampleRate;
        if (phase_ < format_.sampleRate())
            continue;
        const qint16 sample =
            qToLittleEndian(qint16(std::clamp(std::lround(sum_ * 32767.0 / count_), -32768L, 32767L)));
        do {
            result.append(reinterpret_cast<const char*>(&sample), 2);
            phase_ -= format_.sampleRate();
        } while (phase_ >= format_.sampleRate());
        sum_ = 0;
        count_ = 0;
    }
    pending_.remove(0, size);
    return result;
}

QByteArray waveHeader(qint64 bytes) {
    if (!validBytes(bytes))
        return {};
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + bytes);
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(1) << quint32(SampleRate) << quint32(BytesPerSecond)
           << quint16(2) << quint16(16);
    stream.writeRawData("data", 4);
    stream << quint32(bytes);
    return data;
}

QVector<float> waveform(QByteArrayView pcm, int bars) {
    if (bars <= 0 || pcm.size() < 2)
        return {};
    const qsizetype samples = pcm.size() / 2;
    QVector<float> peaks(bars, 0.f);
    for (qsizetype i = 0; i < samples; ++i) {
        const float sample = std::abs(int(qFromLittleEndian<qint16>(pcm.data() + 2 * i))) / 32768.f;
        auto& peak = peaks[i * bars / samples];
        peak = std::max(peak, sample);
    }
    for (auto& peak : peaks)
        peak = std::clamp(std::log1p(peak * 120.f) / std::log(121.f), 0.f, 1.f);
    return peaks;
}

bool WaveWriter::open(const QString& path) {
    if (file_.isOpen())
        return false;
    file_.setFileName(path);
    size_ = flushed_ = 0;
    if (!file_.open(QIODevice::ReadWrite | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner))
        return false;
    if (finalize(file_, 0))
        return true;
    file_.close();
    return false;
}

bool WaveWriter::append(QByteArrayView pcm) {
    if (!file_.isOpen() || !validBytes(size_ + pcm.size()))
        return false;
    if (file_.write(pcm.data(), pcm.size()) != pcm.size())
        return false;
    size_ += pcm.size();
    return size_ - flushed_ < BytesPerSecond / 5 || flush();
}

bool WaveWriter::flush() {
    if (!file_.isOpen() || !file_.flush())
        return false;
    flushed_ = size_;
    return true;
}

bool WaveWriter::finish() {
    if (!file_.isOpen())
        return false;
    const bool ok = finalize(file_, size_) && size_ > 0;
    file_.close();
    return ok;
}

bool repairWave(const QString& path) {
    QFile file(path);
    if (QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadWrite | QIODevice::ExistingOnly) ||
        !isCanonical(file.read(WaveHeaderSize)))
        return false;
    const auto n = file.size() - WaveHeaderSize;
    if (n < 2 || n > MaxBytes)
        return false;
    if (n % 2 && !file.resize(file.size() - 1))
        return false;
    return finalize(file, n - n % 2);
}

qint64 audioBytes(const QString& path) {
    QFile file(path);
    if (QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly))
        return -1;
    const auto n = file.size() - WaveHeaderSize;
    return validBytes(n) && n > 0 && file.read(WaveHeaderSize) == waveHeader(n) ? n : -1;
}

QByteArray wavePart(const QString& path, qint64 offset, qint64 limit) {
    const auto total = audioBytes(path);
    if (!validBytes(offset) || offset >= total || !validBytes(limit) || !limit || limit > ChunkBytes)
        return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || !file.seek(WaveHeaderSize + offset))
        return {};
    const auto n = std::min(limit, total - offset);
    auto body = file.read(n);
    if (body.size() != n)
        return {};
    body.prepend(waveHeader(n));
    return body;
}
} // namespace kol
