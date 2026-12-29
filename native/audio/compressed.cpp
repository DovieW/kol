#include "compressed.h"
#include "wave.h"
#include <QFileInfo>
#include <QFutureWatcher>
#include <QRandomGenerator>
#include <QTemporaryFile>
#include <QtConcurrent/QtConcurrentRun>
#include <QtEndian>
#include <ogg/ogg.h>
#include <opus.h>
#include <array>
#include <algorithm>
#include <cstring>
#include <memory>

namespace kol {
namespace {
// A constrained Ogg Opus profile. One second per full page allows constant
// time seeking without an index or scanning hours of audio for a waveform.
constexpr int samples = SampleRate / 50; // 20 ms
constexpr int packetBytes = 60; // 24 kbit/s CBR
constexpr int pageFrames = 50;
constexpr int pageBytes = 27 + pageFrames * (1 + packetBytes);
constexpr int ticks = 48000 / SampleRate; // Ogg granules are always 48 kHz
constexpr int headBytes = 19;
constexpr int tagsBytes = 19;
constexpr int dataOffset = 2 * 28 + headBytes + tagsBytes;
constexpr qint64 maxSamples = (0xffffffffLL - 36) / 2;

struct Stream {
    ogg_stream_state state{};
    bool ready = ogg_stream_init(&state, int(QRandomGenerator::global()->generate())) == 0;
    ~Stream() { if (ready) ogg_stream_clear(&state); }
    bool send(QFile& out, unsigned char* bytes, int size, qint64 index, qint64 end, bool last,
              bool flush) {
        ogg_packet packet{bytes, size, index == 0, last, end, index};
        if (ogg_stream_packetin(&state, &packet)) return false;
        if (!flush) return true;
        ogg_page page{};
        if (ogg_stream_flush(&state, &page) != 1) return false;
        return out.write(reinterpret_cast<char*>(page.header), page.header_len) == page.header_len &&
               out.write(reinterpret_cast<char*>(page.body), page.body_len) == page.body_len;
    }
};
bool encode(QFile& in, QFile& out, qint64 count) {
    int err = OPUS_OK;
    std::unique_ptr<OpusEncoder, decltype(&opus_encoder_destroy)> enc(
        opus_encoder_create(SampleRate, 1, OPUS_APPLICATION_VOIP, &err), opus_encoder_destroy);
    Stream stream;
    int delay = 0;
    if (!stream.ready || !enc || err != OPUS_OK ||
        opus_encoder_ctl(enc.get(), OPUS_SET_BITRATE(24000)) != OPUS_OK ||
        opus_encoder_ctl(enc.get(), OPUS_SET_VBR(0)) != OPUS_OK ||
        opus_encoder_ctl(enc.get(), OPUS_GET_LOOKAHEAD(&delay)) != OPUS_OK ||
        delay < 0 || delay >= samples || !in.seek(WaveHeaderSize)) return false;

    unsigned char head[headBytes] = {'O','p','u','s','H','e','a','d',1,1};
    qToLittleEndian<quint16>(delay * ticks, head + 10);
    qToLittleEndian<quint32>(SampleRate, head + 12);
    unsigned char tags[tagsBytes] = {'O','p','u','s','T','a','g','s',3,0,0,0,'K','o','l'};
    if (!stream.send(out, head, headBytes, 0, 0, false, true) ||
        !stream.send(out, tags, tagsBytes, 1, 0, false, true)) return false;
    const auto frames = (count + delay + samples - 1) / samples;
    for (qint64 i = 0; i < frames; ++i) {
        std::array<opus_int16, samples> pcm{};
        const auto n = std::clamp<qint64>(count - samples * i, 0, samples);
        if (n && in.read(reinterpret_cast<char*>(pcm.data()), n * 2) != n * 2) return false;
        qFromLittleEndian<opus_int16>(pcm.data(), n, pcm.data());
        unsigned char packet[packetBytes];
        if (opus_encode(enc.get(), pcm.data(), samples, packet, packetBytes) != packetBytes) return false;
        const bool last = i + 1 == frames;
        const qint64 end = last ? count + delay : (i + 1) * samples;
        if (!stream.send(out, packet, packetBytes, i + 2, end * ticks, last,
                         last || (i + 1) % pageFrames == 0)) return false;
    }
    return out.flush();
}

// libogg checks the checksum and segment table before any packet is decoded.
// Only accept our own bounded profile, never arbitrary Ogg attachments.
class Reader {
    QFile file;
    ogg_sync_state sync{};
    ogg_page page{};
    int serial = 0;
    qint64 pages = 0, delay = 0, length = 0;
    bool read(int size, int seq) {
        ogg_sync_reset(&sync);
        auto* buf = ogg_sync_buffer(&sync, size);
        if (!buf || file.read(buf, size) != size || ogg_sync_wrote(&sync, size) ||
            ogg_sync_pageseek(&sync, &page) != size || ogg_page_version(&page) != 0 ||
            ogg_page_continued(&page) || ogg_page_pageno(&page) != seq) return false;
        if (!seq) serial = ogg_page_serialno(&page);
        return ogg_page_serialno(&page) == serial;
    }
    bool load(int i) {
        const auto pos = dataOffset + qint64(i) * pageBytes;
        const bool last = i + 1 == pages;
        const int size = last ? int(file.size() - pos) : pageBytes;
        if (size < 27 + 1 + packetBytes || size > pageBytes || !file.seek(pos) || !read(size, i + 2) ||
            bool(ogg_page_eos(&page)) != last || ogg_page_bos(&page)) return false;
        const auto frameCount = page.header[26];
        if (frameCount < 1 || frameCount > pageFrames || page.body_len != frameCount * packetBytes)
            return false;
        for (int j = 0; j < frameCount; ++j)
            if (page.header[27+j] != packetBytes) return false;
        const qint64 end = (qint64(i) * pageFrames + frameCount) * samples;
        const auto granule = ogg_page_granulepos(&page);
        if (granule <= (end - samples) * ticks || granule > end * ticks || granule % ticks ||
            (!last && granule != end * ticks)) return false;
        if (last) length = granule / ticks - delay;
        return true;
    }
  public:
    Reader() { ogg_sync_init(&sync); }
    ~Reader() { ogg_sync_clear(&sync); }
    qint64 open(const QString& path) {
        file.setFileName(path);
        if (QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly) ||
            file.size() <= dataOffset || file.size() > 0xffffffffLL ||
            !read(28 + headBytes, 0) || !ogg_page_bos(&page) || page.body_len != headBytes ||
            std::memcmp(page.body, "OpusHead\1\1", 10) ||
            qFromLittleEndian<quint32>(page.body + 12) != SampleRate || page.body[18]) return -1;
        const int skip = qFromLittleEndian<quint16>(page.body + 10);
        if (skip % ticks || skip >= ticks * samples || !read(28 + tagsBytes, 1) ||
            page.body_len != tagsBytes || std::memcmp(page.body, "OpusTags", 8)) return -1;
        delay = skip / ticks;
        pages = (file.size() - dataOffset + pageBytes - 1) / pageBytes;
        if (!load(int(pages - 1)) || length <= 0 || length > maxSamples) return -1;
        return length * 2;
    }
    bool verify() {
        for (int i = 0; i < pages; ++i)
            if (!load(i)) return false;
        return true;
    }
    QByteArray decode(qint64 first, qint64 count) {
        int err = OPUS_OK;
        std::unique_ptr<OpusDecoder, decltype(&opus_decoder_destroy)> dec(
            opus_decoder_create(SampleRate, 1, &err), opus_decoder_destroy);
        if (!dec || err != OPUS_OK) return {};
        first += delay;
        const auto end = first + count;
        // Decode at least 80 ms before a seek to rebuild predictor state.
        const auto start = std::max<qint64>(0, first / samples - 4);
        QByteArray out(count * 2, Qt::Uninitialized);
        for (auto i = start; i * samples < end; ++i) {
            if ((i == start || i % pageFrames == 0) && !load(int(i / pageFrames))) return {};
            const auto j = i % pageFrames;
            std::array<opus_int16, samples> pcm;
            if (j >= page.header[26] ||
                opus_decode(dec.get(), page.body + packetBytes * j, packetBytes,
                            pcm.data(), samples, 0) != samples) return {};
            const auto a = std::max(i * samples, first), b = std::min((i + 1) * samples, end);
            if (a < b) qToLittleEndian<opus_int16>(pcm.data() + (a - i * samples), b - a,
                                                  out.data() + 2 * (a - first));
        }
        return out;
    }
};
struct Pending {
    QString name;
    ~Pending() { if (!name.isEmpty()) QFile::remove(name); }
};
using Staged = std::shared_ptr<Pending>;
Staged stage(const QString& wav, qint64 bytes) {
    QFile in(wav);
    QTemporaryFile temp(wav + ".packing-XXXXXX");
    if (QFileInfo(wav).isSymLink() || !in.open(QIODevice::ReadOnly) ||
        !temp.open() || !encode(in, temp, bytes / 2)) return {};
    Reader check;
    if (check.open(temp.fileName()) != bytes || !check.verify()) return {};
    auto result = std::make_shared<Pending>();
    result->name = temp.fileName();
    temp.setAutoRemove(false);
    return result;
}
}

QString opusPath(const QString& wav) {
    return wav.endsWith(".wav") ? wav.chopped(4) + ".opus" : QString{};
}
QString savedAudioPath(const QString& wav) {
    const auto packed = opusPath(wav);
    return !packed.isEmpty() && !QFileInfo::exists(wav) && QFileInfo::exists(packed) ? packed : wav;
}
qint64 opusBytes(const QString& path) { return Reader().open(path); }
QByteArray opusPcm(const QString& path, qint64 offset, qint64 count) {
    Reader reader;
    if (offset < 0 || offset % 2 || count <= 0 || count % 2 || count > ChunkBytes ||
        reader.open(path) - count < offset) return {};
    return reader.decode(offset / 2, count / 2);
}
void compressRecording(QObject* owner, const QString& wav, std::function<void()> changed) {
    const auto dest = opusPath(wav);
    if (dest.isEmpty() || QFileInfo::exists(dest)) return;
    const auto bytes = audioBytes(wav);
    if (bytes <= 0) return;
    auto* job = new QFutureWatcher<Staged>(owner);
    QObject::connect(job, &QFutureWatcherBase::finished, owner, [job, wav, bytes, dest, changed] {
        job->deleteLater();
        const auto staged = job->result();
        // Only publish while the source is still retained. A failed move or an
        // open player on Windows must leave the original intact.
        if (!staged || audioBytes(wav) != bytes || !QFile::rename(staged->name, dest)) return;
        staged->name.clear();
        if (!QFile::remove(wav)) {
            QFile::remove(dest);
            return;
        }
        if (changed) changed();
    });
    job->setFuture(QtConcurrent::run(stage, wav, bytes));
}
}
