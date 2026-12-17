#include "dictation.h"
#include "history.h"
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
    connect(&provider_, &Provider::completed, this, &Dictation::result);
}
void Dictation::set(State state) {
    state_ = state;
    emit changed(state);
}
void Dictation::reset(const QString& message) {
    if (live_)
        live_->cancel();
    live_ = nullptr;
    liveError_.clear();
    ++token_;
    const auto finished = id_;
    id_.clear();
    parts_.clear();
    request_ = {};
    send_ = paste_ = false;
    bytes_ = 0;
    mode_ = Mode::Toggle;
    const bool cancelled = state_ == State::Cancelling;
    set(State::Idle);
    emit ended(finished, message, cancelled);
}
QString Dictation::start(const QJsonObject& prefs, Mode mode, bool autoEnter) {
    if (busy())
        return active;
    if (const auto problem = validate(prefs); !problem.isEmpty())
        return problem;
    auto snapshot = requestSnapshot(prefs);
    if (mode == Mode::Test)
        snapshot["keepAudio"] = snapshot["keepText"] = false;
    const auto key = newId();
    if (!history_.start(key, snapshot, QDateTime::currentMSecsSinceEpoch()))
        return storage;
    id_ = key;
    mode_ = mode;
    request_ = snapshot;
    paste_ = prefs["paste"].toBool() && mode != Mode::Test;
    send_ = autoEnter && paste_ && mode == Mode::Toggle;
    ++token_;
    set(State::Starting);
    if (mode == Mode::Test) {
        QTimer::singleShot(15000, this, [this, session = token_] {
            if (session == token_ && capturing())
                stop();
        });
    }
    emit beginCapture(token_, prefs["device"].toString(), history_.audioPath(id_));
    if (mode != Mode::Test && modelInfo(request_["provider"].toString(), request_["model"].toString())["live"].toBool()) {
        live_ = new Live(this);
        connect(live_, &Live::preview, this, &Dictation::preview);
        connect(live_, &Live::finished, this, [this, tag = token_](QString text, QString error) {
            if (tag != token_ || !live_)
                return;
            live_ = nullptr;
            if (state_ != State::Transcribing) {
                liveError_ = error;
                if (capturing())
                    stop();
                return;
            }
            if (!error.isEmpty())
                return fail(error);
            parts_.append(text);
            finalizeTranscript();
        });
        live_->start(request_, history_.audioPath(id_));
    }
    return {};
}
QString Dictation::stop(bool send) {
    if (!capturing())
        return "No active recording.";
    if (send && (mode_ != Mode::Toggle || !paste_))
        return "Stop and Send requires a toggled recording and automatic paste.";
    send_ = send_ || send;
    set(State::Stopping);
    emit endCapture(token_);
    return {};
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
    } else if (state_ == State::Inserting) {
        set(State::Cancelling);
        emit cancelInsertion();
        reset();
    } else {
        set(State::Cancelling);
        provider_.cancel();
        const auto saved = history_.transition(id_, "failed", bytes_,
            "Stopped locally. A request already received by the provider may still be charged.");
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
    if (live_)
        live_->pump();
    if (mode_ == Mode::Test && sample.milliseconds() >= 10000)
        stop();
}
void Dictation::captured(quint64 token, qint64 bytes, const QString& error) {
    if (token != token_ || (!capturing() && state_ != State::Stopping && state_ != State::Cancelling))
        return;
    bytes_ = bytes;
    if (state_ == State::Cancelling || mode_ == Mode::Test) {
        const auto message = state_ == State::Cancelling ? QString{}
                             : error.isEmpty() ? QString("Microphone test complete. No audio was sent.")
                                               : error;
        reset(history_.erase(id_) ? message : storage);
        return;
    }
    if (!error.isEmpty() || !bytes || state_ != State::Stopping ||
        bytes != audioBytes(history_.audioPath(id_))) {
        fail(!error.isEmpty() ? error : "Recording interrupted. Check the microphone and local storage.");
        return;
    }
    if (!history_.transition(id_, "transcribing", bytes)) {
        fail(storage);
        return;
    }
    if (!liveError_.isEmpty())
        return fail(liveError_);
    if (live_) {
        set(State::Transcribing);
        live_->pump(bytes);
        return;
    }
    upload();
}
QString Dictation::retryCurrent(const QString& id, const QJsonObject& preferences) {
    if (busy())
        return active;
    const auto row = history_.get(id);
    if (row["status"] != "failed" && row["status"] != "interrupted")
        return "Only interrupted or failed recordings can be retried.";
    // Never mix checkpoints from different accounts, models or languages.
    const auto previous = row["request"].toObject();
    if (previous == requestSnapshot(preferences) && previous["keepText"].toBool())
        return retry(id);
    return retranscribe(id, preferences);
}
QString Dictation::retry(const QString& id) {
    if (busy())
        return active;
    const auto row = history_.get(id);
    const auto snapshot = row["request"].toObject();
    const auto bytes = audioBytes(history_.audioPath(id));
    if (bytes <= 0 || bytes != row["bytes"].toInteger() || !snapshot["keepText"].toBool() ||
        !snapshot["keepAudio"].toBool() || !snapshot.contains("hint"))
        return "No saved retry state. Re-transcribe with current settings if audio is available.";
    if (modelInfo(snapshot["provider"].toString(), snapshot["model"].toString())["live"].toBool())
        return "Select GPT Transcribe and re-transcribe the saved recording.";
    const auto parts = history_.parts(id);
    if (parts.size() > (bytes + ChunkBytes - 1) / ChunkBytes || !history_.retry(id))
        return "Only interrupted or failed recordings can be retried.";
    request_ = snapshot;
    id_ = id;
    bytes_ = bytes;
    parts_ = parts;
    upload();
    return {};
}
QString Dictation::retranscribe(const QString& id, const QJsonObject& preferences) {
    if (busy())
        return active;
    if (const auto problem = validate(preferences); !problem.isEmpty())
        return problem;
    if (!preferences["keepText"].toBool())
        return "Enable saving text before creating another history version.";
    if (modelInfo(preferences["provider"].toString(), preferences["model"].toString())["live"].toBool())
        return "Choose a non-live model for saved audio.";
    const auto from = history_.audioPath(id);
    if (!history_.get(id)["hasAudio"].toBool())
        return "No saved audio.";
    auto next = newId();
    auto snapshot = requestSnapshot(preferences);
    if (!history_.start(next, snapshot, QDateTime::currentMSecsSinceEpoch()))
        return storage;
    id_ = next;
    request_ = snapshot;
    const auto to = history_.audioPath(id_);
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
    const auto raw = parts_.join("\n");
    if (!history_.setRaw(id_, raw)) {
        fail(storage);
        return;
    }
    if (!request_["cleanup"].toBool()) {
        complete();
        return;
    }
    if (!history_.transition(id_, "cleaning", bytes_)) {
        fail(storage);
        return;
    }
    set(State::Cleaning);
    provider_.start(++token_, {true, request_, {}, raw});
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
    const auto audio = wavePart(path, offset);
    if (audio.isEmpty()) {
        fail("Cannot read the saved recording.");
        return;
    }
    set(State::Transcribing);
    provider_.start(++token_, {false, request_, audio, {}});
}
void Dictation::result(quint64 token, const Outcome& response) {
    if (token != token_)
        return;
    if (state_ == State::Cleaning) {
        complete(response.text,
                 response.error.isEmpty() ? QString() : "Cleanup failed. " + response.error);
        return;
    }
    if (state_ != State::Transcribing)
        return;
    if (!response.error.isEmpty() || response.text.isEmpty()) {
        fail(response.error.isEmpty() ? "Empty result." : response.error);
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
    if (!history_.finish(id_, cleaned, error)) {
        reset(storage);
        return;
    }
    if (!paste_) {
        reset(error);
        return;
    }
    const auto text = cleaned.isEmpty() ? parts_.join("\n") : cleaned;
    if (text.trimmed().isEmpty()) {
        reset("Nothing to paste.");
        return;
    }
    notice_ = error;
    set(State::Inserting);
    const auto tag = ++token_;
    emit insert(tag, text, send_ && error.isEmpty());
    QTimer::singleShot(6000, this, [this, tag] {
        if (tag != token_ || state_ != State::Inserting)
            return;
        emit cancelInsertion();
        reset("Could not verify insertion. Check the destination before pasting again.");
    });
}
void Dictation::inserted(quint64 token, const QString& message) {
    if (state_ == State::Inserting && token == token_)
        reset(notice_.isEmpty() ? message : message.isEmpty() ? notice_ : notice_ + " " + message);
}
} // namespace kol
