#include "wave_import.h"
#include "wave.h"
#include <QFileInfo>
#include <QtEndian>
#include <algorithm>
#include <cstring>

namespace kol {
namespace {
int le16(const QByteArray& data, int offset) {
    return qFromLittleEndian<quint16>(data.constData() + offset);
}
qint64 le32(const QByteArray& data, int offset) {
    return qFromLittleEndian<quint32>(data.constData() + offset);
}

bool parseFormat(const QByteArray& data, WaveSource& info) {
    if (data.size() < 16)
        return false;
    auto codec = le16(data, 0);
    const auto channels = le16(data, 2);
    const auto rate = le32(data, 4);
    const auto bits = le16(data, 14);
    // WAVE_FORMAT_EXTENSIBLE. Only the PCM and IEEE float subtypes have
    // the same uncompressed frame layout as their classic RIFF equivalents.
    if (codec == 0xfffe) {
        if (data.size() < 40 || le16(data, 16) < 22 ||
            data.mid(26, 14) != QByteArray::fromHex("000000001000800000aa00389b71"))
            return false;
        codec = le16(data, 24);
    }
    if (channels < 1 || channels > 32 || rate < 8000 || rate > 384000 ||
        le16(data, 12) != channels * bits / 8)
        return false;
    QAudioFormat::SampleFormat type = QAudioFormat::Unknown;
    if (codec == 1) {
        if (bits == 8)
            type = QAudioFormat::UInt8;
        if (bits == 16)
            type = QAudioFormat::Int16;
        if (bits == 24 || bits == 32)
            type = QAudioFormat::Int32;
    } else if (codec == 3 && (bits == 32 || bits == 64))
        type = QAudioFormat::Float;
    if (type == QAudioFormat::Unknown)
        return false;
    info.bits = bits;
    info.format.setChannelCount(channels);
    info.format.setSampleRate(int(rate));
    info.format.setSampleFormat(type);
    return true;
}
QByteArray unpack(const QByteArray& block, int bits) {
    if (bits != 24 && bits != 64)
        return block;
    const auto count = block.size() / (bits / 8);
    QByteArray out(count * 4, Qt::Uninitialized);
    const auto* data = block.constData();
    for (qsizetype i = 0; i < count; ++i) {
        if (bits == 24) {
            // Left align the signed sample in an Int32.
            out[4 * i] = 0;
            std::memcpy(out.data() + 4 * i + 1, data + 3 * i, 3);
        } else {
            double number;
            std::memcpy(&number, data + 8 * i, 8);
            const float sample = float(number);
            std::memcpy(out.data() + 4 * i, &sample, 4);
        }
    }
    return out;
}
} // namespace
WaveSource inspectWave(const QFileInfo& input) {
    QFile file(input.filePath());
    if (!input.isFile() || input.isSymLink() || !file.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
        return {};
    // One 44-byte read covers ordinary PCM. QFile's default read-ahead
    // otherwise fetches audio for each header and again on a seek to zero.
    const auto head = file.read(WaveHeaderSize);
    if (head.size() != WaveHeaderSize || !head.startsWith("RIFF") || head.mid(8, 4) != "WAVE")
        return {};
    const auto part = [&](qint64 offset, qint64 size) {
        if (offset + size <= head.size())
            return head.mid(offset, size);
        if (file.pos() != offset && !file.seek(offset))
            return QByteArray{};
        return file.read(size);
    };
    const auto end = le32(head, 4) + 8;
    if (end > input.size())
        return {};
    WaveSource info;
    qint64 pos = 12;
    for (int index = 0; pos + 8 <= end && index < 256; ++index) {
        const auto chunk = part(pos, 8);
        if (chunk.size() != 8)
            return {};
        const auto bytes = le32(chunk, 4);
        pos += 8;
        if (bytes > end - pos)
            return {};
        if (chunk.startsWith("fmt ")) {
            if (info.bits || !parseFormat(part(pos, std::min<qint64>(bytes, 40)), info))
                return {};
        } else if (chunk.startsWith("data")) {
            if (!bytes || info.size)
                return {};
            info.offset = pos;
            info.size = bytes;
        }
        pos += bytes + (bytes % 2);
        if (info.bits && info.size)
            break;
    }
    if (!info.bits || !info.size)
        return {};
    const int stride = info.bits / 8 * info.format.channelCount();
    if (info.size % stride)
        return {};
    info.pcmBytes = 2 * ((info.size / stride) * SampleRate / info.format.sampleRate());
    if (!info.pcmBytes || waveHeader(info.pcmBytes).isEmpty())
        return {};
    info.canonical = info.offset == WaveHeaderSize && info.size == info.pcmBytes &&
                     input.size() == info.size + WaveHeaderSize && head == waveHeader(info.size);
    return info;
}
bool convertWave(const QString& path, const WaveSource& info, const QString& out,
                 const std::function<bool()>& cancelled) {
    QFile in(path);
    if (!info.valid() || QFileInfo(path).isSymLink() || !in.open(QIODevice::ReadOnly) ||
        !in.seek(info.offset))
        return false;
    WaveWriter writer;
    if (!writer.open(out))
        return false;
    Normalizer converter(info.format);
    const int blockSize = 4096 * info.bits / 8 * info.format.channelCount();
    bool done = true;
    for (qint64 left = info.size; left > 0;) {
        const auto amount = std::min<qint64>(left, blockSize);
        const auto block = in.read(amount);
        if ((cancelled && cancelled()) || block.size() != amount ||
            !writer.append(info.canonical ? block : converter.convert(unpack(block, info.bits)))) {
            done = false;
            break;
        }
        left -= amount;
    }
    const auto saved = writer.finish();
    if (saved && done && writer.size() == info.pcmBytes && !converter.hasPartialFrame())
        return true;
    QFile::remove(out);
    return false;
}
} // namespace kol
