#pragma once
#include "audio/signal_quality.h"
#include "audio/wave.h"
#include <QAudioOutput>
#include <QAudioSource>
#include <QBuffer>
#include <QElapsedTimer>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QPointer>
#include <QTimer>
#include <QVariant>
#include <memory>

namespace kol {
// Owned by the library window. No files, history entries, providers or usage counters.
class MicComparison {
    static constexpr int durationMs = 3750;
    static constexpr int sampleBytes = durationMs * BytesPerSecond / 1000;
    struct Track {
        QString id;
        Normalizer converter;
        QAudioSource source;
        QPointer<QIODevice> stream;
        QByteArray pcm;
        QBuffer sample;
        std::unique_ptr<QAudioOutput> output;
        std::unique_ptr<QMediaPlayer> player;
        bool interrupted = false;
        explicit Track(const QAudioDevice& input, const QString& key)
            : id(key), converter(input.preferredFormat()), source(input,input.preferredFormat()) {
            if (converter.usable())
                stream = source.start();
        }
        void read() {
            if (!stream || source.error() != QAudio::NoError) {
                interrupted = true;
                return;
            }
            const auto chunk = converter.convert(stream->readAll());
            pcm.append(chunk.constData(), std::min<qsizetype>(chunk.size(), sampleBytes - pcm.size()));
        }
    };
    std::vector<std::unique_ptr<Track>> inputs;
    QElapsedTimer clock;
    QTimer limit;
    void stopInputs() {
        limit.stop();
        for (auto& t : inputs) {
            t->read();
            t->source.stop();
        }
    }
  public:
    MicComparison() {
        limit.setSingleShot(true);
        QObject::connect(&limit,&QTimer::timeout,&limit,[this] { stopInputs(); });
    }
    void clear() {
        limit.stop();
        inputs.clear();
    }
    void start(const QStringList& allowed) {
        clear();
        for (const auto& input : QMediaDevices::audioInputs()) {
            const auto id = QString::fromLatin1(input.id().toBase64(QByteArray::Base64UrlEncoding));
            if (allowed.contains(id))
                inputs.push_back(std::make_unique<Track>(input,id));
        }
        clock.start();
        limit.start(durationMs + 250);
    }
    QVariantMap poll() {
        const auto elapsed = clock.isValid() ? clock.elapsed() : durationMs;
        const bool done = elapsed >= durationMs || !limit.isActive();
        if (done && limit.isActive()) stopInputs();
        QVariantList rows;
        for (auto& t : inputs) {
            if (!done) t->read();
            const auto pcm = QByteArrayView(t->pcm);
            const auto q = analyzeSignal(done ? pcm : pcm.last(std::min<qsizetype>(pcm.size(),3200)));
            const auto coverage = std::min(1.,double(pcm.size())/sampleBytes);
            const bool usable = !t->interrupted && coverage >= .75;
            const bool clear = usable && !q.weak() && q.level > -57 && q.level-q.floor >= 6 && q.voiced >= .04;
            rows.append(QVariantMap{{"id",t->id},{"level",std::clamp((q.level+65)/60,0.,1.)},
                {"playable",!pcm.isEmpty()},{"clear",clear},{"score",q.score()-40*(1-coverage)},
                {"detail",!usable ? "Incomplete audio" : !clear ? "Speech unclear" :
                    q.clipped>.005 ? "Distortion detected" : q.level-q.floor<12 ? "Background noise" : "Clear signal"}});
        }
        return {{"done",done},{"elapsed",elapsed},{"durationMs",durationMs},{"rows",rows}};
    }
    QString playingMic() const {
        for (const auto& t : inputs)
            if (t->player && t->player->isPlaying()) return t->id;
        return {};
    }
    QMediaPlayer* preview(const QString& id) {
        if (limit.isActive()) return nullptr;
        for (const auto& t : inputs) {
            if (t->id != id || t->pcm.isEmpty()) continue;
            for (const auto& other : inputs)
                if (other != t && other->player && other->player->isPlaying())
                    other->player->pause();
            // Keep each preview's position when switching between microphones.
            if (!t->player) {
                t->sample.setData(waveHeader(t->pcm.size()) + t->pcm);
                if (!t->sample.open(QIODevice::ReadOnly)) return nullptr;
                t->output = std::make_unique<QAudioOutput>();
                t->player = std::make_unique<QMediaPlayer>();
                t->player->setAudioOutput(t->output.get());
                t->player->setSourceDevice(&t->sample, QUrl("memory:/sample.wav"));
            }
            return t->player.get();
        }
        return nullptr;
    }
};
}
