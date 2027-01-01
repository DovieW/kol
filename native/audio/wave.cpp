#include "wave.h"
#include "compressed.h"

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
    if (!usable() || input.isEmpty())
        return {};
    const auto stride = format_.bytesPerFrame();
    // Drivers generally supply aligned, complete frames. Only stage a block
    // when carrying partial frames or aligning an unusual device read.
    const bool staged = !pending_.isEmpty() || input.size() % stride ||
                        quintptr(input.data()) % format_.bytesPerSample();
    if (staged) {
        pending_.append(input.data(), input.size());
        input = QByteArrayView(pending_).first(pending_.size() / stride * stride);
    }
    if (input.isEmpty())
        return {};
    const auto rate = format_.sampleRate();
    const auto channels = format_.channelCount();
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
    if (rate == SampleRate && channels == 1 && format_.sampleFormat() == QAudioFormat::Int16) {
        QByteArray result(input.data(), input.size());
        if (staged)
            pending_.remove(0, input.size());
        return result;
    }
#endif
    // Include the fractional frame carried over from the previous block.
    const auto samples = (phase_ + qint64(input.size() / stride) * SampleRate) / rate;
    QByteArray result(samples * 2, Qt::Uninitialized);
    auto* dest = result.data();
    const auto sampleBytes = format_.bytesPerSample();
    const auto convertFrames = [&](auto read) {
        for (qsizetype frame = 0; frame < input.size(); frame += stride) {
            double value = 0;
            for (int ch = 0; ch < channels; ++ch) {
                const auto sample = read(input.data() + frame + ch * sampleBytes);
                if (std::isfinite(sample))
                    value += std::clamp(sample, -1.f, 1.f);
            }
            sum_ += value / channels;
            ++count_;
            phase_ += SampleRate;
            if (phase_ < rate)
                continue;
            const auto sample = qint16(std::clamp(std::lround(sum_ * 32767.0 / count_), -32768L, 32767L));
            do {
                qToLittleEndian(sample, dest);
                dest += 2;
                phase_ -= rate;
            } while (phase_ >= rate);
            sum_ = 0;
            count_ = 0;
        }
    };
    // Select the reader once per block for device and common WAV formats.
    if (format_.sampleFormat() == QAudioFormat::Int16)
        convertFrames([](const char* p) { return qFromUnaligned<qint16>(p) / 32767.f; });
    else if (format_.sampleFormat() == QAudioFormat::Float)
        convertFrames([](const char* p) { return qFromUnaligned<float>(p); });
    else
        convertFrames([this](const char* p) { return format_.normalizedSampleValue(p); });
    Q_ASSERT(!samples || dest == result.constData() + result.size());
    if (staged)
        pending_.remove(0, input.size());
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

bool WaveWriter::open(const QString& path, bool buffer) {
    if (file_.isOpen())
        return false;
    file_.setFileName(path);
    size_ = flushed_ = 0;
    pending_.clear();
    buffering_ = buffer;
    hasSignal_ = false;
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
    if (buffering_)
        pending_.append(pcm);
    else if (file_.write(pcm.data(), pcm.size()) != pcm.size())
        return false;
    // Signed PCM silence is all zero bytes. Stop checking at the first nonzero sample.
    if (!hasSignal_)
        hasSignal_ = std::any_of(pcm.begin(), pcm.end(), [](char byte) { return byte != 0; });
    size_ += pcm.size();
    return buffering_ || size_ - flushed_ < BytesPerSecond / 5 || flush();
}

bool WaveWriter::commitBuffer() {
    if (!buffering_)
        return true;
    if (file_.write(pending_) != pending_.size())
        return false;
    pending_.clear();
    buffering_ = false;
    return flush();
}

bool WaveWriter::flush() {
    if (buffering_ || !file_.isOpen() || !file_.flush())
        return false;
    flushed_ = size_;
    return true;
}

bool WaveWriter::finish(bool discardBuffer) {
    if (!file_.isOpen())
        return false;
    if (discardBuffer && buffering_) {
        pending_.clear();
        size_ = 0;
        file_.close();
        return true;
    }
    const bool ok = commitBuffer() && finalize(file_, size_) && size_ > 0;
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
    if (path.endsWith(".opus")) return opusBytes(path);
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
    if (path.endsWith(".opus")) {
        const auto n = std::min(limit, total - offset);
        const auto pcm = opusPcm(path, offset, n);
        return pcm.size() == n ? waveHeader(n) + pcm : QByteArray{};
    }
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
