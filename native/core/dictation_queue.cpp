#include "dictation_queue.h"
#include <QMetaEnum>
#include <QTimer>
#include <utility>

namespace kol {
DictationQueue::DictationQueue(History& history, Factory factory)
    : history_(history), factory_(std::move(factory)) {
}
DictationQueue::~DictationQueue() {
    for (auto* job : jobs_)
        job->disconnect(this);
}
bool DictationQueue::canStart(bool parallel) const {
    return !busy() || (parallel && !exclusive_ && !recording_ && jobs_.size() < 5);
}
Dictation* DictationQueue::current() const {
    return recording_ ? recording_ : front();
}
Dictation* DictationQueue::find(const QString& id) const {
    for (auto* job : jobs_)
        if (!id.isEmpty() && job->id() == id)
            return job;
    return nullptr;
}
QString DictationQueue::quitReason() const {
    if (!busy())
        return {};
    if (capturing())
        return "Stop or cancel the active recording before quitting.";
    if (front()->state() != State::NeedsAttention)
        return "A dictation is processing. Wait for it to finish or cancel it before quitting.";
    switch (front()->issue()) {
    case Dictation::Issue::Cleanup:
        return "Cleanup is paused. Choose Use original to finish with the unedited text, or Retry or "
               "Skip before quitting.";
    case Dictation::Issue::Screenshot:
        return "Screenshot capture is paused. Continue without the screenshot, retry or skip before "
               "quitting.";
    case Dictation::Issue::Clipboard:
        return "A dictation is waiting. Paste the last result, then copy the next one or skip it before "
               "quitting.";
    case Dictation::Issue::WeakSignal:
        return "Audio is paused. Choose Transcribe anyway or Skip before quitting.";
    case Dictation::Issue::Transcription:
        return "Transcription is paused. Retry or skip this dictation before quitting.";
    default:
        return "Delivery is paused. Retry at the destination or choose Skip to abandon delivery before "
               "quitting.";
    }
}
QJsonArray DictationQueue::status() const {
    QJsonArray result;
    for (const auto* job : jobs_) {
        result.append(QJsonObject{
            {"id", job->id()},
            {"active", job == current()},
            {"state", QMetaEnum::fromType<State>().valueToKey(int(job->state()))},
            {"issue", QMetaEnum::fromType<Dictation::Issue>().valueToKey(int(job->issue()))},
            {"failure", QMetaEnum::fromType<ProviderFailure>().valueToKey(int(job->providerFailure()))},
            {"canChangeSpeech", job->canChangeSpeech()},
            {"missingMods", job->canChangeSpeech() && job->speechUsesMods()},
            {"missingProvider", job->canChangeSpeech() ? job->preferences()["provider"].toString() : QString()},
            {"message", job->message()},
            {"detail", job->detail()},
            {"wantsImage", job->wantsImage()},
            {"hasImage", job->hasImage()}});
    }
    return result;
}
QString DictationQueue::begin(bool record, bool parallel,
                              const std::function<QString(Dictation*)>& start) {
    if (!canStart(parallel))
        return jobs_.size() >= 5 ? "Five dictations pending" : "Another operation is still in progress.";
    auto* provider = factory_();
    auto* job = new Dictation(history_, *provider, this);
    provider->setParent(job);
    jobs_.append(job);
    if (record) {
        recording_ = job;
    } else {
        exclusive_ = true;
    }
    connect(job, &Dictation::beginCapture, this,
            [this](quint64 tag, const QString& mic, const QString& path) {
                captureTag_ = tag;
                emit beginCapture(++captureEpoch_, mic, path);
            });
    connect(job, &Dictation::endCapture, this, [this, job] {
        if (job == recording_)
            emit endCapture(captureEpoch_);
    });
    connect(job, &Dictation::levels, this, &DictationQueue::levels);
    connect(job, &Dictation::transcriptionFailed, this, &DictationQueue::transcriptionFailed);
    connect(job, &Dictation::transcriptionRetried, this, &DictationQueue::transcriptionRetried);
    auto showPreview = [this, job](const QString& text) {
        if (job == current())
            emit preview(text);
    };
    connect(job, &Dictation::preview, this, showPreview);
    connect(job, &Dictation::detailChanged, this, [this, job] {
        if (job == current())
            emit changed(state());
    });
    connect(job, &Dictation::changed, this, [this, job](State s) {
        if (s == State::Idle)
            return; // ended removes the job before exposing the next one.
        if (s == State::NeedsAttention && job->issue() == Dictation::Issue::Cleanup)
            emit cleanupFailed(job->providerFailure());
        emit stage(s);
        emit changed(state());
        if (job == front() && s == State::Waiting)
            advance();
    });
    connect(job, &Dictation::insert, this, [this, job](quint64 tag, const QString& text, bool send) {
        Q_ASSERT(job == front() && !delivering_);
        delivering_ = job;
        deliveryTag_ = tag;
        emit insert(++deliveryEpoch_, text, send);
    });
    connect(job, &Dictation::cancelInsertion, this, [this, job] {
        if (job == delivering_) {
            delivering_ = nullptr;
            emit cancelInsertion();
        }
    });
    connect(job, &Dictation::retryImage, this, [this, job] { emit retryImage(job->id()); });
    connect(job, &Dictation::retryEnter, this, [this, job] { emit retryEnter(job->id()); });
    connect(job, &Dictation::ended, this,
            [this, job](const QString& id, const QString& error, bool cancelled) {
                jobs_.removeOne(job);
                if (recording_ == job)
                    recording_ = nullptr;
                if (jobs_.isEmpty())
                    exclusive_ = clipboardInUse_ = false;
                job->deleteLater();
                emit ended(id, error, cancelled);
                emit changed(state());
                advance();
            });
    const auto error = start(job);
    if (!error.isEmpty()) {
        jobs_.removeOne(job);
        if (job == recording_)
            recording_ = nullptr;
        if (jobs_.isEmpty())
            exclusive_ = false;
        delete job;
    }
    return error;
}
void DictationQueue::advance() {
    // Never reenter a platform clipboard callback during the previous delivery.
    QTimer::singleShot(0, this, [this] {
        if (!blocked_ && !delivering_ && front() && front()->state() == State::Waiting) {
            if (clipboardInUse_ && front()->copyOnly())
                front()->waitForClipboard();
            else
                front()->deliver();
        }
    });
}
void DictationQueue::blockDelivery(bool blocked) {
    blocked_ = blocked;
    if (!blocked)
        advance();
}
QString DictationQueue::start(const QJsonObject& prefs, Mode mode, bool send, const QString& matchedApp) {
    return begin(true, !Dictation::testing(mode) && prefs["allowQueue"].toBool(true),
                 [&](Dictation* job) {
                     const bool race = prefs["raceSpeech"].toBool() || prefs["raceCleanup"].toBool();
                     job->queueDelivery(!Dictation::testing(mode) && race ? factory_() : nullptr);
                     return job->start(prefs, mode, send, matchedApp);
                 });
}
QString DictationQueue::stop(bool send) {
    return recording_ ? recording_->stop(send) : "No active recording.";
}
QString DictationQueue::cancel(const QString& id) {
    auto* job = id.isEmpty() ? current() : find(id);
    return job ? job->cancel() : "No active dictation.";
}
QString DictationQueue::resolve(const QString& id, const QString& action) {
    auto* job = find(id);
    if (!job || job != front())
        return "This dictation is not first in line.";
    if (blocked_ && action == "retry" && job->issue() == Dictation::Issue::Enter)
        return "Finish selecting the screenshot before sending Enter.";
    if (job->issue() == Dictation::Issue::Clipboard && action == "retry")
        clipboardInUse_ = false;
    return job->resolve(action);
}
QString DictationQueue::retry(const QString& id) {
    return begin(false, false, [&](Dictation* job) { return job->retry(id); });
}
QString DictationQueue::retryCurrent(const QString& id, const QJsonObject& prefs) {
    return begin(false, false, [&](Dictation* job) { return job->retryCurrent(id, prefs); });
}
QString DictationQueue::retranscribe(const QString& id, const QJsonObject& prefs) {
    return begin(false, false, [&](Dictation* job) { return job->retranscribe(id, prefs); });
}
void DictationQueue::received(quint64 token, const Levels& sample) {
    if (token == captureEpoch_ && recording_)
        recording_->received(captureTag_, sample);
}
void DictationQueue::captured(quint64 token, qint64 bytes, const QString& error) {
    if (token == captureEpoch_ && recording_) {
        auto* job = std::exchange(recording_, nullptr);
        job->captured(captureTag_, bytes, error);
    }
}
void DictationQueue::skipDelivery(quint64 token) {
    if (token == deliveryEpoch_ && delivering_)
        std::exchange(delivering_, nullptr)->skipDelivery(deliveryTag_);
}
void DictationQueue::inserted(quint64 token, const QString& message, bool enterOnly) {
    if (token == deliveryEpoch_ && delivering_) {
        if (delivering_->copyOnly() && message.isEmpty())
            clipboardInUse_ = true;
        std::exchange(delivering_, nullptr)->inserted(deliveryTag_, message, enterOnly);
    }
}
} // namespace kol
