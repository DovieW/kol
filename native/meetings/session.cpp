#include "session.h"
#include "audio/compressed.h"
#include "core/settings.h"
#include <QAudioDevice>
#include <QMediaDevices>
#include <QPointer>
#include <cmath>

namespace kol {
namespace {
QJsonObject speech(const QJsonObject& prefs) {
    auto local = prefs;
    local["cleanup"] = false;
    return requestSnapshot(local);
}
double level(int peak) {
    return std::log1p(double(peak) / 192.0) / std::log1p(32768. / 192.);
}
} // namespace
MeetingSession::MeetingSession(MeetingStore& store, const Settings* settings)
    : store_(store), provider_(settings), tx_(store_, provider_) {
    connect(&tx_, &MeetingTranscription::changed, this, &MeetingSession::changed);
    connect(&tx_, &MeetingTranscription::line, this, &MeetingSession::line);
    connect(&tx_, &MeetingTranscription::preview, this, &MeetingSession::preview);
}
MeetingSession::~MeetingSession() {
    computer_.reset();
    input_.reset();
}
QJsonObject MeetingSession::status() const {
    if (id_.isEmpty())
        return {};
    return {{"id", id_},
            {"phase", phase_},
            {"recording", recording()},
            {"mic", mic_},
            {"muted", mix_ && mix_->micMuted()},
            {"system", system_},
            {"computerMuted", mix_ && mix_->computerMuted()},
            {"bytes", position()},
            {"issue", issue_},
            {"systemIssue", systemIssue_},
            {"transcription", tx_.status()}};
}
QString MeetingSession::start(const QString& id, const QJsonObject& prefs, bool computer, bool captions) {
    if (recording())
        return "Pause the current meeting first.";
    const auto request = speech(prefs);
    if (tx_.active() && (id_ != id || !captions || !tx_.matches(request)))
        return "Finish or stop the previous transcription first.";
    const QJsonObject options = {
        {"provider", prefs["provider"]},
        {"model", prefs["model"]},
        {"profile", prefs["activeProfile"].toString().isEmpty() ? "global" : prefs["activeProfile"]},
        {"computer", computer},
        {"captions", captions}};
    if (!store_.begin(id, options, take_))
        return "This draft couldn’t be opened for recording.";
    if (id_ != id)
        used_.clear();
    id_ = id;
    issue_.clear();
    systemIssue_.clear();
    mic_.clear();
    flushed_ = 0;
    phase_ = "starting";
    system_ = computer ? "starting" : "off";
    input_ = std::make_unique<Capture>();
    if (tx_.active())
        tx_.resume();
    else if (captions)
        tx_.start(id_, request, true);
    else
        tx_.cancel();
    mix_ = std::make_shared<MeetingMix>(captions && tx_.realtime());
    ++generation_;
    connect(input_.get(), &Capture::ready, this, [this](quint64 token, const QString& device) {
        if (token != generation_ || !input_)
            return;
        if (phase_ == "starting")
            phase_ = "recording";
        mic_ = device;
        if (!used_.contains(device)) {
            used_.insert(device);
            emit microphone(device);
        }
        emit changed();
    });
    connect(input_.get(), &Capture::opened, this, [this](quint64 token, const QString& device, bool) {
        if (token != generation_ || !input_)
            return;
        mic_ = device;
        emit changed();
    });
    connect(input_.get(), &Capture::meetingProgress, this,
            [this](quint64 token, qint64 bytes, bool audible) {
                if (token != generation_ || !input_)
                    return;
                flushed_ = bytes;
                tx_.progress(take_, bytes, audible);
                emit meter({{"id", id_},
                            {"bytes", position()},
                            {"mic", level(mix_->micLevel())},
                            {"computer", level(mix_->computerLevel())}});
            });
    connect(input_.get(), &Capture::checkpoint, this, [this](quint64 token, qint64 bytes, bool speech) {
        if (token == generation_ && input_)
            checkpoint(bytes, speech);
    });
    connect(input_.get(), &Capture::finished, this,
            [this](quint64 token, qint64 bytes, const QString& error) {
                if (token == generation_ && input_)
                    finish(bytes, error);
            });
    auto audio = prefs;
    audio["warmSeconds"] = 0;
    audio["preRoll"] = false;
    input_->start(generation_, audio, store_.wave(id_, take_.part), {}, mix_);
    if (computer) {
        mutedByUser_ = false;
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX)
        // WASAPI loopback and Pulse monitors follow a specific endpoint.
        // Watch only while capturing computer sound. A headset switch
        // must leave the microphone clock, draft and captions running.
        auto* outputs = new QMediaDevices(input_.get());
        connect(outputs, &QMediaDevices::audioOutputsChanged, outputs,
                [this, previous = QMediaDevices::defaultAudioOutput().id()]() mutable {
                    if (phase_ != "starting" && phase_ != "recording")
                        return;
                    const auto current = QMediaDevices::defaultAudioOutput().id();
                    if (current == previous)
                        return;
                    previous = current;
                    startComputer();
                    emit changed();
                });
#endif
        startComputer();
    }
    emit changed();
    return {};
}
void MeetingSession::startComputer() {
    system_ = "starting";
    systemIssue_.clear();
    computer_.reset();
    mix_->muteComputer(mutedByUser_);
    computer_ = ComputerAudio::create(mix_);
    // A failed device can still have a signal queued after being replaced.
    const QPointer<ComputerAudio> monitor(computer_.get());
    connect(
        computer_.get(), &ComputerAudio::ready, this,
        [this, monitor] {
            if (!monitor || monitor != computer_.get())
                return;
            system_ = "on";
            emit changed();
        },
        Qt::QueuedConnection);
    connect(
        computer_.get(), &ComputerAudio::failed, this,
        [this, monitor](const QString& message) {
            if (!monitor || monitor != computer_.get())
                return;
            system_ = "failed";
            systemIssue_ = message;
            computer_.reset();
            mix_->muteComputer(true);
            emit changed();
        },
        Qt::QueuedConnection);
    computer_->start();
}
void MeetingSession::checkpoint(qint64 bytes, bool speech) {
    if (bytes <= take_.covered || !issue_.isEmpty())
        return;
    flushed_ = bytes;
    if (!store_.checkpoint(take_, bytes, speech)) {
        issue_ = "Couldn’t save a meeting checkpoint. Check free disk space.";
        pause();
        return;
    }
    if (take_.captions)
        tx_.committed();
}
QString MeetingSession::pause(bool finish) {
    if (!input_)
        return "This meeting is already paused.";
    if (phase_ == "finishing" || phase_ == "pausing")
        return {};
    phase_ = finish ? "finishing" : "pausing";
    input_->stop(generation_);
    computer_.reset();
    emit changed();
    return {};
}
void MeetingSession::finish(qint64 bytes, QString error) {
    computer_.reset();
    input_.reset();
    mix_.reset();
    mic_.clear();
    system_ = "off";
    if (issue_.isEmpty())
        issue_ = error;
    flushed_ = qMax(take_.covered, bytes);
    const bool completed = phase_ == "finishing" && issue_.isEmpty() && flushed_ > 0;
    phase_ = completed ? "completed" : "draft";
    if (!store_.close(take_, flushed_, completed, issue_)) {
        issue_ = "Couldn’t finalize this draft. Check free space and reopen Kol to recover it.";
        phase_ = "draft";
    } else if (flushed_ > 0) {
        compressRecording(this, store_.wave(id_, take_.part), [this] { emit audioChanged(); });
    }
    tx_.captureEnded();
    emit changed();
    emit closed();
}
QString MeetingSession::mute(bool computer, bool muted) {
    if (!mix_ || (phase_ != "recording" && phase_ != "starting"))
        return "Resume recording first.";
    if (computer) {
        if (system_ == "off")
            return "Enable computer audio when resuming.";
        mutedByUser_ = muted;
        mix_->muteComputer(muted);
        if (!muted && system_ == "failed")
            startComputer();
    } else
        mix_->muteMic(muted);
    emit changed();
    return {};
}
QString MeetingSession::retry(const QString& id, const QJsonObject& prefs) {
    if (tx_.active() || (recording() && id_ != id))
        return "Finish the current transcription first.";
    const auto state = store_.summary(id);
    if (state.isEmpty() || (!store_.pending(id) && !(recording() && take_.captions)))
        return "No missing captions to transcribe.";
    if (!recording()) {
        id_ = id;
        phase_ = state["status"].toString();
        take_ = {};
        flushed_ = state["bytes"].toInteger();
        issue_ = state["warning"].toString();
        systemIssue_.clear();
    }
    tx_.start(id, speech(prefs), recording());
    return {};
}
void MeetingSession::stopTranscription() {
    tx_.cancel();
}
void MeetingSession::devicesChanged() {
    if (input_)
        input_->devicesChanged();
}
void MeetingSession::forget(const QString& id) {
    if (id_ != id || recording())
        return;
    id_.clear();
    tx_.cancel();
}
} // namespace kol
