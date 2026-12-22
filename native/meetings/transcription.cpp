#include "transcription.h"
#include "audio/wave.h"
#include "core/settings.h"
#include "providers/live.h"
#include <utility>

namespace kol {
MeetingTranscription::MeetingTranscription(MeetingStore& store, Provider& provider, OpenStream openStream)
    : store_(store), provider_(provider),
      openStream_(openStream ? std::move(openStream) : OpenStream{&Live::startStream}) {
    retry_.setSingleShot(true);
    connect(&retry_, &QTimer::timeout, this, &MeetingTranscription::upload);
    connect(&provider_, &Provider::completed, this, [this](quint64 token, const Outcome& result) {
        if (token == token_ && current_)
            complete(result);
    });
}
MeetingTranscription::~MeetingTranscription() {
    stop();
}
void MeetingTranscription::closeLive() {
    streaming_ = false;
    if (!live_)
        return;
    live_->disconnect(this);
    live_->cancel();
    live_ = nullptr;
}
void MeetingTranscription::stop() {
    retry_.stop();
    active_ = recording_ = false;
    current_ = {};
    ++token_;
    closeLive();
    provider_.cancel();
}
void MeetingTranscription::cancel() {
    stop();
    id_.clear();
    trouble_.clear();
    pending_ = 0;
    emit preview({});
    emit changed();
}
void MeetingTranscription::start(const QString& id, const QJsonObject& request, bool recording) {
    stop();
    id_ = id;
    request_ = request;
    failures_ = 0;
    trouble_.clear();
    realtime_ = modelInfo(request["provider"].toString(), request["model"].toString())["live"].toBool();
    recording_ = recording;
    active_ = true;
    committed();
}
QJsonObject MeetingTranscription::status() const {
    return {{"id", id_},
            {"pending", pending_},
            {"active", active_},
            {"sending", bool(current_)},
            {"reconnecting", retry_.isActive()},
            {"realtime", realtime_},
            {"issue", trouble_}};
}
void MeetingTranscription::connectLive() {
    if (live_)
        return;
    live_ = new Live(this);
    connect(live_, &Live::preview, this, &MeetingTranscription::preview);
    connect(live_, &Live::finished, this, [this](const QString&, const QString& error, bool retryable) {
        live_ = nullptr;
        // An idle socket can expire without leaving a gap.
        if (current_ || streaming_)
            failure(error, retryable);
    });
    connect(live_, &Live::chunkReady, this, [this](const QString& text) {
        complete({text, {}, text.isEmpty() ? ProviderFailure::NoSpeech : ProviderFailure::None});
    });
    openStream_(live_, request_);
}
void MeetingTranscription::progress(const MeetingTake& take, qint64 bytes, bool speech) {
    // Advance only as far as this notification. Reading to EOF here could
    // consume part of the next turn if the worker is ahead of the event loop.
    if (!active_ || !realtime_ || !recording_ || current_ || retry_.isActive() || pending_ || !speech ||
        take.id != id_ || bytes <= take.covered)
        return;
    streaming_ = true;
    connectLive();
    if (live_)
        live_->range(store_.wave(id_, take.part), take.covered, bytes, false);
}
void MeetingTranscription::captureEnded() {
    recording_ = false;
    failures_ = 0;
    committed();
}
void MeetingTranscription::committed() {
    if (id_.isEmpty())
        return;
    pending_ = store_.pending(id_);
    if (pending_ < 0)
        return failure("Cannot read pending meeting audio.", false);
    if (active_ && !current_ && !retry_.isActive())
        upload();
    else
        emit changed();
}
void MeetingTranscription::upload() {
    if (!active_ || current_ || retry_.isActive())
        return;
    if (!pending_) {
        if (!recording_)
            stop();
        emit changed();
        return;
    }
    current_ = store_.next(id_);
    if (!current_)
        return failure("Cannot open the next transcription range.", false);
    if (realtime_) {
        connectLive();
        if (live_)
            live_->range(store_.wave(id_, current_.part), current_.offset,
                         current_.offset + current_.bytes, true);
    } else {
        // The source is the flushed, local recording. The largest read is 12s
        // of mono PCM (384 kB), independent of total meeting length.
        const auto pcm = store_.read(current_);
        if (pcm.isEmpty())
            return failure("Part of the recording is unavailable.", false);
        provider_.start(++token_, {false, request_, waveHeader(pcm.size()) + pcm, {}});
    }
    emit changed();
}
void MeetingTranscription::complete(const Outcome& result) {
    if (!active_ || !current_)
        return;
    if (!result.error.isEmpty() && result.failure != ProviderFailure::NoSpeech)
        return failure(result.error, result.uncertain());
    const auto done = current_;
    const auto text = result.text.trimmed();
    if (!store_.resolve(done, text, request_))
        return failure("Couldn’t save captions. Check free disk space before retrying.", false);
    streaming_ = false;
    current_ = {};
    pending_ = qMax(0, pending_ - 1);
    failures_ = 0;
    trouble_.clear();
    emit preview({});
    if (!text.isEmpty())
        emit line({{"id", id_}, {"position", done.position}, {"part", done.part}, {"text", text}});
    // Yield between ranges, including synchronous provider responses.
    QMetaObject::invokeMethod(this, &MeetingTranscription::upload, Qt::QueuedConnection);
}
void MeetingTranscription::failure(const QString& error, bool reconnect) {
    trouble_ = error;
    current_ = {};
    closeLive();
    emit preview({});
    if (reconnect && (recording_ || failures_ < 3)) {
        // Back off while offline. Finish three attempts after recording ends,
        // then leave the saved gap available for an explicit retry.
        retry_.start(qMin(30000, 1000 << qMin(failures_++, 5)));
    } else
        stop();
    emit changed();
}
} // namespace kol
