#include "dictation.h"
#include "audio/compressed.h"
#include "audio/signal_quality.h"
#include "profiles.h"
#include "history.h"
#include "library_filter.h"
#include "providers/live.h"
#include "settings.h"
#include <QDateTime>
#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrentRun>

namespace kol {
namespace {
const QString active = "Another operation is still in progress.";
const QString storage = "Local storage is unavailable. Check permissions and free disk space.";
} // namespace
Dictation::Dictation(History& history, Provider& provider, QObject* parent)
    : QObject(parent), history_(history), provider_(provider) {
    watch(provider_, false);
    connect(&provider_, &Provider::preview, this, [this](const QString& text) {
        // A partial edit from the losing stream may differ from the winning text.
        if (!racing_)
            emit preview(text);
    });
}
void Dictation::watch(Provider& provider, bool second) {
    connect(&provider, &Provider::milestone, this, [this, second](quint64 token, const QString& name) {
        auto& call = second ? peerCall_ : call_;
        if (token == token_ && pending_[second] && clock_.isValid() && !call.contains(name))
            call[name] = clock_.nsecsElapsed() / 1e6;
    });
    connect(&provider, &Provider::completed, this, [this, second](quint64 token, const Outcome& response) {
        result(token, response, second);
    });
    connect(&provider, &Provider::progress, this, [this, second](quint64 token, const QString& phase) {
        if (token != token_ || !pending_[second] || (second && pending_[0]) || detail_ == phase)
            return;
        detail_ = phase;
        emit detailChanged();
    });
}
void Dictation::markTiming(const QString& name) {
    if (!original_.isEmpty()) {
        if (name == "stop")
            sinceStop_.start();
        if (name == "dispatch") {
            outcome_["dispatched"] = true;
            if (sinceStop_.isValid() && !outcome_.contains("dispatchMs"))
                outcome_["dispatchMs"] = sinceStop_.elapsed();
        } else if (name == "verified" || name == "blocked" || name == "copied") {
            outcome_[name] = true;
        }
    }
    if (clock_.isValid() && !timing_.contains(name))
        timing_[name] = clock_.nsecsElapsed() / 1e6;
}
void Dictation::captureTiming(const QJsonObject& timing) {
    if (clock_.isValid())
        timing_["mic"] = timing;
}
void Dictation::beginCall(bool cleanup) {
    if (clock_.isValid())
        call_ = {{"cleanup", cleanup}, {"start", clock_.nsecsElapsed() / 1e6}};
}
// End the sample at the first interruption. Time spent waiting for a person
// to retry is not network or paste latency.
void Dictation::saveTiming() {
    if (!clock_.isValid())
        return;
    if (timing_.contains("stop") && state_ != State::Cancelling) {
        timing_["calls"] = calls_;
        timing_["platform"] = QSysInfo::kernelType();
        timing_["version"] = 1;
        history_.recordLatency(id_, timing_);
    }
    clock_.invalidate();
    timing_ = {};
    calls_ = {};
    call_ = {};
}
void Dictation::set(State state) {
    detail_.clear();
    state_ = state;
    emit changed(state);
}
// Only update an existing failed dictation on a History retry. Creating a
// new version of a successful recording or importing a clip is not a new job.
void Dictation::recoverFrom(const QString& id) {
    const auto prior = history_.outcome(id);
    if (prior["finished"].toBool() && !prior["completed"].toBool()) {
        original_ = id;
        outcome_ = prior;
        outcome_["historyAttempt"] = true;
    }
}
void Dictation::saveOutcome(bool finished, bool success) {
    if (original_.isEmpty())
        return;
    const bool history = outcome_.value("historyAttempt").toBool();
    if (!history) {
        outcome_["audioMs"] = qMax(0LL, qRound64(double(bytes_) * 1000 / BytesPerSecond));
        outcome_["provider"] = request_["provider"];
        outcome_["model"] = request_["model"];
        if (state_ == State::Cancelling && !outcome_.value("issue").toBool()) {
            history_.recordOutcome(original_, {});
            return;
        }
    } else if (!success) {
        return;
    }
    outcome_["sequence"] = outcome_.value("sequence").toInteger() + 1;
    outcome_["finished"] = finished;
    outcome_["completed"] = success;
    outcome_["firstTry"] = success && !history && !outcome_.value("issue").toBool();
    outcome_["historyRecovered"] = history && success;
    outcome_["manualRecovered"] = success && !history && outcome_.value("manual").toBool();
    outcome_["unconfirmed"] = outcome_.value("dispatched").toBool() && !outcome_.value("verified").toBool();
    history_.recordOutcome(original_, outcome_);
}

void Dictation::reset(QString message) {
    saveOutcome(true, message.isEmpty() && state_ != State::Cancelling && outcome_.value("ready").toBool());
    outcome_ = {};
    original_.clear();
    sinceStop_.invalidate();
    saveTiming();
    if (live_)
        live_->cancel();
    live_ = nullptr;
    liveError_.clear();
    retriedSpeech_ = false;
    providerFailure_ = ProviderFailure::None;
    ++token_;
    const auto finished = id_;
    id_.clear();
    image_.clear();
    imageError_.clear();
    imageRequested_ = false;
    imageSkipped_ = replacementImage_ = false;
    manualImage_ = false;
    retryingImage_ = false;
    issue_ = Issue::None;
    notice_.clear();
    delivery_.clear();
    parts_.clear();
    request_ = {};
    preferences_ = {};
    automaticEnter_ = send_ = paste_ = copyOnly_ = false;
    bytes_ = 0;
    mode_ = Mode::Toggle;
    const bool cancelled = state_ == State::Cancelling;
    set(State::Idle);
    emit ended(finished, message, cancelled);
}
QString Dictation::start(const QJsonObject& prefs, Mode mode, bool autoEnter, const QString& matchedApp) {
    if (busy())
        return active;
    if (const auto problem = validateValues(prefs); !problem.isEmpty())
        return problem;
    const bool test = testing(mode);
    if (!test && !prefs["paste"].toBool() && !prefs["keepText"].toBool())
        return "History-only dictation requires Save text. Enable it or choose paste or copy in "
               "Shortcuts.";
    QElapsedTimer startClock;
    startClock.start();
    auto snapshot = requestSnapshot(prefs);
    if (!test && prefs["keepText"].toBool() && !matchedApp.isEmpty())
        snapshot["matchedApp"]=matchedApp;
    if (test)
        snapshot["keepAudio"] = snapshot["keepText"] = false;
    const auto key = newId();
    // The comparison worker times fresh buffers in memory. Give it neither a
    // history row nor an audio path, even while trials are still running.
    if (!comparing(mode) && !history_.start(key, snapshot, QDateTime::currentMSecsSinceEpoch()))
        return storage;
    id_ = key;
    if (!test) {
        original_ = key;
        outcome_ = {{"created",QDateTime::currentMSecsSinceEpoch()},{"version",KOL_VERSION}};
    }
    if (!test && snapshot["keepText"].toBool())
        clock_ = startClock;
    recordingClock_ = startClock;
    discardShort_ = false;
    mode_ = mode;
    request_ = snapshot;
    preferences_ = prefs;
    imageRequested_ = !test && snapshot["cleanup"].toBool() &&
                      prefs["screenEnabled"].toBool() && prefs["screenMode"] != "off";
    manualImage_ = imageRequested_ && prefs["screenMode"].toString().startsWith("area");
    paste_ = prefs["paste"].toBool() && !test;
    copyOnly_ = paste_ && prefs["plasmaPaste"] == "copy";
    automaticEnter_ = send_ = autoEnter && paste_ && !copyOnly_ && mode == Mode::Toggle;
    ++token_;
    set(State::Starting);
    if (test) {
        // Twelve trials can each take up to four seconds on slow devices.
        const int timeout = comparing(mode) ? 60000 : 15000;
        QTimer::singleShot(timeout, this, [this, session = token_] {
            if (session == token_ && capturing())
                stop();
        });
    }
    // Live reads from the beginning of the WAV. Delay the first upload until
    // the recording qualifies, without losing the first syllable.
    pendingLive_ = !test &&
        modelInfo(request_["provider"].toString(), request_["model"].toString())["live"].toBool();
    emit beginCapture(token_, prefs["device"].toString(), comparing(mode) ? QString{} : history_.audioPath(id_));
    if (pendingLive_ && capturing() && !prefs["minimumDictationMs"].toInt())
        startLive();
    return {};
}
void Dictation::startLive() {
    pendingLive_ = false;
    live_ = new Live(this);
    markTiming("liveStart");
    connect(live_, &Live::milestone, this, [this, tag = token_](const QString& name) {
        if (tag == token_ && live_)
            markTiming(name);
    });
    connect(live_, &Live::preview, this, &Dictation::preview);
    connect(live_, &Live::finished, this, [this, tag = token_](QString text, QString error) {
        if (tag != token_ || !live_)
            return;
        Outcome usage;
        usage.readUsage(live_->usage());
        live_ = nullptr;
        if (!error.isEmpty()) {
            outcome_["issue"] = true;
            outcome_["speechFailed"] = true;
            providerFailure_ = ProviderFailure::Live;
            emit transcriptionFailed(providerFailure_);
        }
        if (state_ != State::Transcribing) {
            liveError_ = error;
            if (capturing())
                stop();
            return;
        }
        if (!error.isEmpty())
            return queued_ ? pause(Issue::Transcription, error) : fail(error);
        if (request_["keepText"].toBool())
            history_.recordUsage(id_, false, request_["model"].toString(), usage.inputTokens,
                                 usage.outputTokens, usage.totalTokens, usage.costUsd);
        parts_.append(text);
        finalizeTranscript();
    });
    live_->start(request_, history_.audioPath(id_));
}
QString Dictation::stop(bool send) {
    if (!capturing())
        return "No active recording.";
    if (send && mode_ != Mode::Toggle)
        return "Stop and Send requires a toggled recording.";
    // Measure at stop, before microphone shutdown. Pre-roll and a slow
    // device drain must never turn a tap into a dictation.
    if (!testing(mode_) && recordingClock_.elapsed() < preferences_["minimumDictationMs"].toInt()) {
        discardShort_ = true;
        return cancel();
    }
    if (pendingLive_)
        startLive();
    if (send) {
        automaticEnter_ = false;
        send_ = paste_ && !copyOnly_;
    }
    markTiming("stop");
    set(State::Stopping);
    emit endCapture(token_);
    return {};
}
void Dictation::retarget(const Resolution& destination) {
    if (state_ != State::Stopping || testing(mode_))
        return;

    // An image belongs to a particular destination, even if both destinations
    // use the same provider. Never carry it across a change of window or tab.
    image_.clear();
    imageError_.clear();
    imageRequested_ = manualImage_ = replacementImage_ = false;
    preferences_["screenMode"] = "off";
    if (!destination.error.isEmpty() || destination.values.isEmpty())
        return;

    // Only change work that has not started. In particular never re-send live
    // audio or try to use a streaming-only model for a completed recording.
    auto next = preferences_;
    const auto& target = destination.values;
    auto pending = cleanupKeys() + QStringList{"cleanup", "cleanupProfile", "replacements", "activeProfile"};
    auto live = [](const QJsonObject& p) {
        return modelInfo(p["provider"].toString(), p["model"].toString())["live"].toBool();
    };
    const bool keepSpeech = live(preferences_) || live(target);
    if (!keepSpeech)
        pending << "provider" << "model" << "language" << "vocabulary";
    for (const auto& key : pending)
        next.insert(key, target.value(key));
    if (!next["featureCleanup"].toBool())
        next["cleanup"] = false;
    if (!destination.explicitScreen || imageSkipped_ || !next["screenEnabled"].toBool() ||
        !next["cleanup"].toBool())
        next["screenMode"] = "off";
    if (!validateValues(next).isEmpty())
        return;
    preferences_ = next;
    request_ = requestSnapshot(next);
    // Vocabulary can be scoped to a speech model and is also used to build
    // cleanup instructions. Retain the original speech hint independently.
    if (keepSpeech && request_["cleanup"].toBool())
        request_["cleanupPrompt"] = requestSnapshot(target)["cleanupPrompt"];
    if (next["keepText"].toBool() && !destination.app.isEmpty())
        request_["matchedApp"] = destination.app;
    imageRequested_ = replacementImage_ = next["screenMode"] != "off";
    manualImage_ = imageRequested_ && next["screenMode"].toString().startsWith("area");
}
QString Dictation::cancel() {
    if (!busy())
        return "No active dictation.";
    if (state_ == State::Cancelling)
        return {};
    if (capturing() || state_ == State::Stopping || state_ == State::Copying) {
        if (live_) {
            live_->cancel();
            live_ = nullptr;
        }
        const auto stop = capturing();
        set(State::Cancelling);
        if (stop)
            emit endCapture(token_);
    } else if (state_ == State::Inserting || state_ == State::Waiting || issue_ == Issue::Paste ||
               issue_ == Issue::Enter || issue_ == Issue::Clipboard || issue_ == Issue::Copy) {
        const auto inserting = state_ == State::Inserting;
        set(State::Cancelling);
        if (inserting)
            emit cancelInsertion();
        reset();
    } else {
        const auto issue = issue_;
        const bool selecting = state_ == State::Selecting;
        set(State::Cancelling);
        if (live_)
            live_->cancel();
        cancelRequests();
        const auto saved = issue == Issue::Cleanup || issue == Issue::Screenshot || selecting
                               ? history_.finish(id_, {}, "Cleanup skipped.")
                               : history_.transition(id_, "failed", bytes_,
                                                     (issue == Issue::Transcription || issue == Issue::WeakSignal)
                                                         ? notice_
                                                         : "Stopped locally. A request already received "
                                                           "by the provider may still be charged.");
        reset(saved ? QString{} : storage);
    }
    return {};
}
void Dictation::received(quint64 token, const Levels& sample) {
    if (token != token_ || !capturing())
        return;
    if (state_ == State::Starting)
        set(State::Recording);
    emit levels(sample);
    if (pendingLive_ && recordingClock_.elapsed() >= preferences_["minimumDictationMs"].toInt())
        startLive();
    if (live_)
        live_->pump();
    if (mode_ == Mode::Test && sample.milliseconds() >= 10000)
        stop();
}
void Dictation::captured(quint64 token, qint64 bytes, const QString& error) {
    if (token != token_ || (!capturing() && state_ != State::Stopping && state_ != State::Cancelling))
        return;
    markTiming("captured");
    bytes_ = bytes;
    if (state_ == State::Cancelling && !discardShort_ && !testing(mode_) && preferences_["keepAudio"].toBool() &&
        preferences_["keepCanceledAudio"].toBool(true) && bytes > 0 &&
        bytes == audioBytes(history_.audioPath(id_))) {
        reset(history_.finishAudioOnly(id_, bytes) ? QString{} : storage);
        return;
    }
    if (state_ == State::Cancelling || testing(mode_)) {
        const auto message = state_ == State::Cancelling ? QString{}
                             : error.isEmpty() ? QString("Microphone test complete. No audio was sent.")
                                               : error;
        reset((comparing(mode_) || history_.erase(id_)) ? message : storage);
        return;
    }
    if (!error.isEmpty() || !bytes || state_ != State::Stopping ||
        bytes != audioBytes(history_.audioPath(id_))) {
        outcome_["microphoneFailed"] = true;
        fail(!error.isEmpty() ? error : "Recording interrupted. Check the microphone and local storage.");
        return;
    }
    if (!history_.beginTranscription(id_, bytes, request_)) {
        fail(storage);
        return;
    }
    saveOutcome(false);
    if (!liveError_.isEmpty())
        return queued_ ? pause(Issue::Transcription, liveError_) : fail(liveError_);
    if (live_) {
        set(State::Transcribing);
        live_->pump(bytes);
        return;
    }
    // Limit work on the UI thread. Never judge a long recording by its opening.
    if (queued_ && bytes >= BytesPerSecond && bytes <= 60 * BytesPerSecond) {
        const auto wav = wavePart(history_.audioPath(id_), 0);
        if (wav.size() == bytes + WaveHeaderSize &&
            analyzeSignal(QByteArrayView(wav).sliced(WaveHeaderSize)).weak())
            return pause(Issue::WeakSignal, "Little speech detected. Audio has not been sent. Check your mic or transcribe anyway.");
    }
    upload();
}
bool Dictation::reuseSpeech(const QJsonObject& previous, const QJsonObject& current) {
    if (!previous["keepText"].toBool() || !previous["keepAudio"].toBool() || !previous.contains("hint") ||
        !current["keepText"].toBool())
        return false;
    const auto provider = current["provider"].toString();
    for (const auto* key : {"provider", "model", "language", "hint"})
        if (previous[key] != current[key])
            return false;
    return previous[provider + "Source"] == current[provider + "Source"] &&
           previous[provider + "Base"] == current[provider + "Base"];
}
QString Dictation::retryCurrent(const QString& id, const QJsonObject& preferences) {
    if (busy())
        return active;
    const auto row = history_.get(id);
    if (row["status"] != "failed" && row["status"] != "interrupted")
        return "Only interrupted or failed recordings can be retried.";
    // Never mix checkpoints from different accounts, models or languages.
    const auto previous = row["request"].toObject();
    if (const auto error = validateValues(preferences); !error.isEmpty())
        return error;
    auto next = requestSnapshot(preferences);
    if (reuseSpeech(previous, next)) {
        // Keep the original row's retention policy. Apply current cleanup and
        // replacements after resuming the matching speech checkpoints.
        next["keepAudio"] = previous["keepAudio"];
        return resume(id, next);
    }
    return retranscribe(id, preferences);
}
QString Dictation::retry(const QString& id) {
    if (busy())
        return active;
    return resume(id, history_.get(id)["request"].toObject());
}
QString Dictation::resume(const QString& id, const QJsonObject& snapshot) {
    const auto row = history_.get(id);
    const auto bytes = audioBytes(history_.audioPath(id));
    if (bytes <= 0 || bytes != row["bytes"].toInteger() || !snapshot["keepText"].toBool() ||
        !snapshot["keepAudio"].toBool() || !snapshot.contains("hint"))
        return "No saved retry state. Re-transcribe with current settings if audio is available.";
    if (modelInfo(snapshot["provider"].toString(), snapshot["model"].toString())["live"].toBool())
        return "Select GPT Transcribe and re-transcribe the saved recording.";
    const auto parts = history_.parts(id);
    if (parts.size() > (bytes + ChunkBytes - 1) / ChunkBytes || !history_.retry(id, snapshot))
        return "Only interrupted or failed recordings can be retried.";
    request_ = snapshot;
    id_ = id;
    recoverFrom(id);
    bytes_ = bytes;
    parts_ = parts;
    upload();
    return {};
}
QString Dictation::retranscribe(const QString& id, const QJsonObject& preferences) {
    if (busy())
        return active;
    if (const auto problem = validateValues(preferences); !problem.isEmpty())
        return problem;
    if (!preferences["keepText"].toBool())
        return "Enable saving text before creating another history version.";
    if (modelInfo(preferences["provider"].toString(), preferences["model"].toString())["live"].toBool())
        return "Choose a non-live model for saved audio.";
    const auto from = history_.audioPath(id);
    const auto row = history_.get(id);
    if (!row["hasAudio"].toBool())
        return "No saved audio.";
    auto snapshot = requestSnapshot(preferences);
    if (row["status"] == "completed" && !row["keepText"].toInt() &&
        row["provider"] == "" && row["model"] == "") {
        const auto bytes = audioBytes(from);
        snapshot["keepAudio"] = true;
        if (!history_.transcribeAudioOnly(id, bytes, snapshot))
            return storage;
        id_ = id;
        request_ = snapshot;
        bytes_ = bytes;
        recoverFrom(id);
        upload();
        return {};
    }
    auto next = newId();
    if (!history_.start(next, snapshot, QDateTime::currentMSecsSinceEpoch()))
        return storage;
    id_ = next;
    recoverFrom(id);
    request_ = snapshot;
    const auto wav = history_.audioPath(id_);
    const auto to = from.endsWith(".opus") ? opusPath(wav) : wav;
    const auto token = ++token_;
    set(State::Copying);
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, token, to] {
        watcher->deleteLater();
        if (token != token_)
            return;
        const auto size = audioBytes(to);
        if (state_ == State::Cancelling || !watcher->result() || size < 1) {
            const bool cancelled = state_ == State::Cancelling;
            reset(history_.erase(id_) && cancelled ? QString{} : storage);
            return;
        }
        bytes_ = size;
        if (!history_.transition(id_, "transcribing", bytes_)) {
            fail(storage);
            return;
        }
        upload();
    });
    watcher->setFuture(QtConcurrent::run([from, to] { return QFile::copy(from, to); }));
    return {};
}
void Dictation::finalizeTranscript() {
    outcome_["transcribed"] = true;
    if (outcome_.value("autoRetry").toBool() && !outcome_.value("manual").toBool() && !outcome_.value("historyAttempt").toBool())
        outcome_["autoRecovered"] = true;
    markTiming("transcript");
    const auto raw = parts_.join("\n");
    if (!history_.setRaw(id_, raw)) {
        fail(storage);
        return;
    }
    markTiming("saved");
    if (!request_["cleanup"].toBool()) {
        complete();
        return;
    }
    if (!history_.transition(id_, "cleaning", bytes_)) {
        fail(storage);
        return;
    }
    clean();
}
void Dictation::clean() {
    if (imageRequested_ && (manualImage_ || replacementImage_) && image_.isEmpty() && imageError_.isEmpty())
        return set(State::Selecting);
    if (imageRequested_ && image_.isEmpty())
        return pause(Issue::Screenshot, imageError_.isEmpty() ? "Screenshot not ready" : imageError_);
    providerFailure_ = ProviderFailure::None;
    set(State::Cleaning);
    beginCall(true);
    submit({true, request_, {}, parts_.join("\n"), image_});
}
void Dictation::upload() {
    const auto offset = parts_.size() * ChunkBytes;
    if (offset >= bytes_)
        return finalizeTranscript();
    const auto path = history_.audioPath(id_);
    if (audioBytes(path) != bytes_) {
        fail("Saved recording changed unexpectedly.");
        return;
    }
    beginCall(false);
    const auto audio = wavePart(path, offset);
    if (audio.isEmpty()) {
        fail("Cannot read the saved recording.");
        return;
    }
    set(State::Transcribing);
    if (clock_.isValid())
        call_["audio"] = clock_.nsecsElapsed() / 1e6;
    submit({false, request_, audio, {}});
}
void Dictation::submit(const Submission& job) {
    const auto tag = ++token_;
    const auto key = job.cleanup ? "raceCleanup" : "raceSpeech";
    racing_ = peer_ && preferences_[key].toBool();
    pending_[0] = true;
    pending_[1] = racing_;
    if (racing_ && clock_.isValid()) {
        timing_[key] = true;
        call_["lane"] = 1;
        peerCall_ = {{"cleanup", job.cleanup}, {"lane", 2}, {"start", call_["start"]}};
    }
    provider_.start(tag, job);
    // Validation and some test transports can complete synchronously.
    if (token_ == tag && pending_[1]) {
        if (clock_.isValid())
            peerCall_["launch"] = clock_.nsecsElapsed() / 1e6;
        peer_->start(tag, job);
    }
}
void Dictation::cancelRequests() {
    pending_[0] = pending_[1] = racing_ = false;
    provider_.cancel();
    if (peer_)
        peer_->cancel();
    call_ = peerCall_ = {};
}
void Dictation::result(quint64 token, const Outcome& response, bool second) {
    if (token != token_ || !pending_[second])
        return;
    pending_[second] = false;
    const bool valid = response.error.isEmpty() && !response.text.trimmed().isEmpty();
    const bool raced = racing_;
    auto& call = second ? peerCall_ : call_;
    if (clock_.isValid() && !call.isEmpty()) {
        call["end"] = clock_.nsecsElapsed() / 1e6;
        call["ok"] = valid;
        calls_.append(call);
        call = {};
    }
    if (!valid && pending_[!second])
        return;
    racing_ = false;
    if (pending_[!second]) {
        pending_[!second] = false;
        auto& loser = second ? call_ : peerCall_;
        if (clock_.isValid()) {
            loser["cancelled"] = clock_.nsecsElapsed() / 1e6;
            calls_.append(loser);
            loser = {};
        }
        (second ? &provider_ : peer_)->cancel();
    }
    if (request_["keepText"].toBool() && valid) {
        const bool cleanup = state_ == State::Cleaning;
        history_.recordUsage(id_, cleanup, request_[cleanup ? "cleanupModel" : "model"].toString(),
                             response.inputTokens, response.outputTokens, response.totalTokens, response.costUsd);
    }
    if (state_ == State::Cleaning) {
        if (!valid) {
            outcome_["issue"] = true;
            outcome_["cleanupFailed"] = true;
        }
        if (queued_ && (!response.error.isEmpty() || response.text.trimmed().isEmpty())) {
            providerFailure_ = response.failure;
            return pause(Issue::Cleanup,
                         response.error.isEmpty() ? "Empty cleanup result." : response.error);
        }
        complete(response.text,
                 response.error.isEmpty() ? QString() : "Cleanup failed. " + response.error);
        return;
    }
    if (state_ != State::Transcribing)
        return;
    if (!valid) {
        outcome_["issue"] = true;
        outcome_["speechFailed"] = true;
        const auto reason =
            response.failure == ProviderFailure::None ? ProviderFailure::Other : response.failure;
        providerFailure_ = reason;
        emit transcriptionFailed(reason);
        const auto message = response.error.isEmpty() ? "Empty result." : response.error;
        const bool unanswered = response.uncertain();
        const bool safeRetry = reason == ProviderFailure::ConnectionFailed ||
                               reason == ProviderFailure::PreflightFailed ||
                               reason == ProviderFailure::RateLimited;
        // An unconfirmed submission may already have been billed. Limit this
        // option to short clips and keep the original transcription request.
        const bool retryShortClip =
            unanswered && bytes_ <= BytesPerSecond * 60 && preferences_["retryUnconfirmed"].toBool();
        if (queued_ && !raced && !retriedSpeech_ && !response.deferRetry && (safeRetry || retryShortClip)) {
            markTiming("retry");
            retriedSpeech_ = true;
            // Invalidate a late response immediately. Cancellation also invalidates
            // the pending timer. The job keeps its original place in the queue.
            QTimer::singleShot(1100, this, [this, pending = ++token_, unanswered, message] {
                if (token_ != pending || state_ != State::Transcribing)
                    return;
                if (unanswered && !preferences_["retryUnconfirmed"].toBool())
                    return pause(Issue::Transcription, message);
                markTiming("retryStart");
                outcome_["autoRetry"] = true;
                emit transcriptionRetried(true);
                upload();
            });
            return;
        }
        if (queued_)
            return pause(Issue::Transcription, message);
        fail(message);
        return;
    }
    if (request_["keepText"].toBool() && !history_.checkpoint(id_, parts_.size(), response.text)) {
        fail(storage);
        return;
    }
    parts_.append(response.text);
    upload();
}
void Dictation::fail(const QString& error) {
    const auto saved = history_.transition(id_, "failed", bytes_, error);
    reset(saved ? error : storage);
}
void Dictation::complete(const QString& cleaned, const QString& error) {
    markTiming("finalize");
    const auto base = cleaned.isEmpty() ? parts_.join("\n") : cleaned;
    const auto text = replaceTerms(base,request_["replacements"].toArray());
    if (!history_.finish(id_, text == base ? cleaned : text, error)) {
        reset(storage);
        return;
    }
    outcome_["ready"] = true;
    outcome_["words"] = wordCount(text);
    outcome_["historyOnly"] = !paste_ && !outcome_.value("historyAttempt").toBool();
    markTiming("ready");
    if (!paste_) {
        reset(error);
        return;
    }
    if (text.trimmed().isEmpty()) {
        reset("Nothing to paste.");
        return;
    }
    image_.clear();
    imageRequested_ = false;
    notice_ = error;
    delivery_ = text;
    if (queued_)
        return set(State::Waiting);
    deliver();
}
void Dictation::waitForClipboard() {
    if (state_ == State::Waiting && copyOnly_)
        pause(Issue::Clipboard, "Paste the previous result before copying the next dictation.");
}
void Dictation::deliver() {
    if (queued_ && state_ != State::Waiting)
        return;
    markTiming("insert");
    set(State::Inserting);
    const auto tag = ++token_;
    emit insert(tag, delivery_, send_ && notice_.isEmpty());
    QTimer::singleShot(6000, this, [this, tag] {
        if (tag != token_ || state_ != State::Inserting)
            return;
        emit cancelInsertion();
        const auto message =
            copyOnly_ ? "Could not verify the copy. Check the clipboard before retrying."
                      : "Could not verify insertion. Check the destination before pasting again.";
        if (queued_)
            pause(copyOnly_ ? Issue::Copy : Issue::Paste, message);
        else
            reset(message);
    });
}
void Dictation::skipDelivery(quint64 token) {
    if (state_ != State::Inserting || token != token_)
        return;
    outcome_["historyOnly"] = true;
    reset(notice_);
}
void Dictation::inserted(quint64 token, const QString& message, bool enterOnly) {
    if (state_ == State::Inserting && token == token_ && (enterOnly || !message.isEmpty()))
        outcome_[copyOnly_ ? "copyFailed" : enterOnly ? "enterFailed" : "pasteFailed"] = true;
    if (state_ == State::Inserting && token == token_ && message.isEmpty())
        markTiming(copyOnly_ ? "copied" : "delivered");
    if (state_ == State::Inserting && token == token_ && queued_ && !message.isEmpty())
        return pause(copyOnly_ ? Issue::Copy : enterOnly ? Issue::Enter : Issue::Paste, message);
    if (state_ == State::Inserting && token == token_)
        reset(notice_.isEmpty() ? message : message.isEmpty() ? notice_ : notice_ + " " + message);
}
void Dictation::pause(Issue issue, const QString& message) {
    if (issue != Issue::Clipboard) {
        outcome_["issue"] = true;
        outcome_["manual"] = true;
        switch (issue) {
        case Issue::Transcription: outcome_["speechFailed"] = true; break;
        case Issue::Cleanup: outcome_["cleanupFailed"] = true; break;
        case Issue::Screenshot: outcome_["screenshotFailed"] = true; break;
        case Issue::Paste: outcome_["pasteFailed"] = true; break;
        case Issue::Copy: outcome_["copyFailed"] = true; break;
        case Issue::Enter: outcome_["enterFailed"] = true; break;
        default: break;
        }
        saveOutcome(false);
    }
    sinceStop_.invalidate();
    saveTiming();
    ++token_;
    issue_ = issue;
    notice_ = message;
    set(State::NeedsAttention);
}
void Dictation::screenshot(QByteArray image, const QString& error) {
    if (!imageRequested_ || state_ == State::Cleaning || issue_ == Issue::Cleanup)
        return;
    if (replacementImage_ && (image.isEmpty() || !error.isEmpty()))
        return omitScreenshot();
    image_ = std::move(image);
    imageError_ = image_.isEmpty() && error.isEmpty() ? QString("Screenshot unavailable") : error;
    if (state_ == State::Selecting || (issue_ == Issue::Screenshot && retryingImage_)) {
        retryingImage_ = false;
        issue_ = Issue::None;
        notice_.clear();
        clean();
    } else if (issue_ == Issue::Screenshot) {
        // The capture finished after we asked for a choice. Keep the gate
        // closed, but report the actual outcome in the recovery banner.
        notice_ = image_.isEmpty() ? imageError_ : QString("Screenshot ready. Use it for cleanup?");
    }
}
void Dictation::omitScreenshot() {
    imageSkipped_ = true;
    if (!imageRequested_)
        return;
    image_.clear();
    imageError_.clear();
    imageRequested_ = false;
    retryingImage_ = false;
    if (state_ == State::Cleaning) {
        // This may still be waiting on a wallet or a broker capability probe.
        // Do not silently submit a second request if dispatch already happened.
        ++token_;
        cancelRequests();
        return pause(Issue::Cleanup, "Screenshot disabled. Retry without it or use the original. The "
                                     "previous request may have been sent.");
    }
    if (issue_ == Issue::Screenshot || state_ == State::Selecting) {
        issue_ = Issue::None;
        notice_.clear();
        clean();
    }
}
void Dictation::disableCleanup() {
    preferences_["featureCleanup"] = false;
    preferences_["cleanup"] = false;
    if (!request_["cleanup"].toBool())
        return;
    request_["cleanup"] = false;
    const auto finishRaw = state_ == State::Cleaning || state_ == State::Selecting ||
                           issue_ == Issue::Screenshot || issue_ == Issue::Cleanup;
    if (state_ == State::Cleaning) {
        ++token_;
        cancelRequests();
    }
    image_.clear();
    imageError_.clear();
    imageRequested_ = retryingImage_ = false;
    if (finishRaw) {
        issue_ = Issue::None;
        notice_.clear();
        complete();
    }
}
void Dictation::enterResult(bool ok) {
    if (issue_ != Issue::Enter)
        return;
    if (ok)
        reset();
    else
        pause(Issue::Enter, "Enter was not sent. Check the destination.");
}
bool Dictation::canChangeSpeech() const {
    return state_ == State::NeedsAttention && issue_ == Issue::Transcription &&
           providerFailure_ == ProviderFailure::MissingKey && parts_.isEmpty() && !live_;
}
QString Dictation::changeSpeech(const QJsonObject& prefs) {
    if (!canChangeSpeech())
        return "This recording can no longer switch models.";
    const auto current = requestSnapshot(prefs);
    const auto provider = current["provider"].toString();
    if (modelInfo(provider, current["model"].toString())["live"].toBool())
        return "Choose a non-live model for recorded audio.";
    // Keep the original cleanup, image consent, delivery and retention settings.
    auto next = request_;
    next["provider"] = provider;
    next["model"] = current["model"];
    next["hint"] = current["hint"];
    for (const auto& key : {provider + "Source", provider + "Base"}) {
        if (next["cleanup"].toBool() && next["cleanupProvider"] == provider && next[key] != current[key])
            return "This would also change cleanup access. Retry from History with current settings.";
        next.insert(key, current[key]);
    }
    if (!history_.beginTranscription(id_, bytes_, next, true))
        return storage;
    request_ = next;
    preferences_["provider"] = provider;
    preferences_["model"] = next["model"];
    return resolve("retry");
}
QString Dictation::resolve(const QString& action) {
    if (state_ != State::NeedsAttention)
        return "This dictation is no longer paused.";
    if (action == "skip")
        return cancel();
    if (action == "omit" && issue_ == Issue::Screenshot) {
        omitScreenshot();
        return {};
    }
    if (action == "raw" && issue_ == Issue::Cleanup) {
        issue_ = Issue::None;
        complete();
        return {};
    }
    if (action == "copy" && issue_ == Issue::Paste) {
        send_ = automaticEnter_ = false;
        copyOnly_ = true;
        issue_ = Issue::None;
        notice_.clear();
        set(State::Waiting);
        return {};
    }
    if (action != "retry" || issue_ == Issue::None)
        return "Choose an available recovery action.";
    if (issue_ == Issue::Enter) {
        emit retryEnter();
        return {};
    }
    if (issue_ == Issue::Screenshot && image_.isEmpty()) {
        retryingImage_ = true;
        if (manualImage_) {
            issue_ = Issue::None;
            notice_.clear();
            set(State::Selecting);
        }
        emit retryImage();
        return {};
    }
    auto stage = issue_;
    if (stage == Issue::Transcription) {
        retriedSpeech_ = true;
        emit transcriptionRetried(false);
    }
    issue_ = Issue::None;
    notice_.clear();
    if (stage == Issue::Paste || stage == Issue::Clipboard || stage == Issue::Copy)
        set(State::Waiting);
    else if (stage == Issue::Cleanup || stage == Issue::Screenshot)
        clean();
    else if (modelInfo(request_["provider"].toString(), request_["model"].toString())["live"].toBool()) {
        set(State::Transcribing);
        startLive();
        if (live_)
            live_->pump(bytes_);
    } else {
        upload();
    }
    return {};
}
} // namespace kol
