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
    struct Track {
        QString id;
        Normalizer converter;
        QAudioSource source;
        QPointer<QIODevice> stream;
        QByteArray pcm;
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
            pcm.append(chunk.constData(), std::min<qsizetype>(chunk.size(), 8*BytesPerSecond-pcm.size()));
        }
    };
    std::vector<std::unique_ptr<Track>> inputs;
    QElapsedTimer clock;
    QTimer limit;
    QBuffer sample;
    std::unique_ptr<QAudioOutput> output;
    std::unique_ptr<QMediaPlayer> player;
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
        player.reset();
        output.reset();
        sample.close();
        sample.setData({});
    }
    void start(const QStringList& allowed) {
        clear();
        for (const auto& input : QMediaDevices::audioInputs()) {
            const auto id = QString::fromLatin1(input.id().toBase64(QByteArray::Base64UrlEncoding));
            if (allowed.contains(id))
                inputs.push_back(std::make_unique<Track>(input,id));
        }
        clock.start();
        limit.start(8000);
    }
    QVariantMap poll() {
        const auto elapsed = clock.isValid() ? clock.elapsed() : 8000;
        const bool done = elapsed >= 7500 || !limit.isActive();
        if (done && limit.isActive()) stopInputs();
        QVariantList rows;
        for (auto& t : inputs) {
            if (!done) t->read();
            const auto pcm = QByteArrayView(t->pcm);
            const auto q = analyzeSignal(done ? pcm : pcm.last(std::min<qsizetype>(pcm.size(),3200)));
            const auto coverage = std::min(1.,double(pcm.size())/(7.5*BytesPerSecond));
            const bool usable = !t->interrupted && coverage >= .75;
            const bool clear = usable && !q.weak() && q.level > -57 && q.level-q.floor >= 6 && q.voiced >= .04;
            rows.append(QVariantMap{{"id",t->id},{"level",std::clamp((q.level+65)/60,0.,1.)},
                {"playable",!pcm.isEmpty()},{"clear",clear},{"score",q.score()-40*(1-coverage)},
                {"detail",!usable ? "Incomplete audio" : !clear ? "Speech unclear" :
                    q.clipped>.005 ? "Distortion detected" : q.level-q.floor<12 ? "Background noise" : "Clear signal"}});
        }
        return {{"done",done},{"elapsed",elapsed},{"rows",rows}};
    }
    void play(const QString& id) {
        player.reset();
        sample.close();
        for (const auto& t : inputs) {
            if (t->id != id || t->pcm.isEmpty() || limit.isActive()) continue;
            sample.setData(waveHeader(t->pcm.size())+t->pcm);
            sample.open(QIODevice::ReadOnly);
            if (!output) output=std::make_unique<QAudioOutput>();
            player=std::make_unique<QMediaPlayer>();
            player->setAudioOutput(output.get());
            player->setSourceDevice(&sample,QUrl("memory:/sample.wav"));
            player->play();
            return;
        }
    }
};
}
