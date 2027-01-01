#include "capture.h"
#include "meetings/mix.h"
#include <QAudioSource>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QMediaDevices>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include <memory>
#include <utility>

namespace kol {
namespace {
QString deviceId(const QAudioDevice& device) {
    return QString::fromLatin1(device.id().toBase64(QByteArray::Base64UrlEncoding));
}
QAudioFormat speechFormat() {
    QAudioFormat format;
    format.setChannelCount(1);
    format.setSampleRate(SampleRate);
    format.setSampleFormat(QAudioFormat::Int16);
    return format;
}
QJsonArray describe(const QList<QAudioDevice>& inputs, bool labels = false);
struct FormatProbe {
    QAudioDevice device;
    QJsonArray direct, native, repeatOff, repeatCurrent, coverage;
    QJsonObject startup;
    int offRate = 0, currentRate = 0, reused = 0;
    bool benchmark() const { return !startup.isEmpty(); }
    bool repeat() const { return benchmark() && step() % 2; }
    QElapsedTimer clock;
    int step() const { return int(direct.size() + native.size() + repeatOff.size() + repeatCurrent.size()); }
    // Reverse order in the middle pair to limit the effect of the first open.
    bool useNative() const { const auto pair = benchmark() ? step() / 2 : step();
        return pair == 1 || pair == 2 || pair == 5; }
};
} // namespace

class CaptureWorker final : public QObject {
  public:
    explicit CaptureWorker(Capture& owner) : owner_(owner) {}
    void start(quint64 generation, const QJsonObject& preferences, const QString& path,
               QElapsedTimer trigger, std::shared_ptr<MeetingMix> mix) {
        if (probe_ || (source_ && !warm_)) {
            emit owner_.finished(generation, 0, "Another recording is in progress.");
            return;
        }
        trigger_ = trigger;
        timings_ = {{"dispatch", trigger_.elapsed()}};
        mix_ = std::move(mix);
        if (warm_ && (mix_ || !preferences["warmSeconds"].toInt() ||
                      prefs_["nativeInput"] != preferences["nativeInput"] ||
                      prefs_["preRoll"] != preferences["preRoll"]))
            releaseInput();
        generation_ = generation;
        prefs_ = preferences;
        waveformEnabled_ = !prefs_["skipWaveform"].toBool();
        failed_.clear();
        if (!writer_.open(path, !mix_ && prefs_["minimumDictationMs"].toInt() > 0)) {
            releaseInput();
            emit owner_.finished(generation, 0, "Cannot prepare the recording. Check free disk space.");
            return;
        }
        openNext("Microphone unavailable. Check Audio settings.");
    }
    // This is one exclusive mic test, using the recording backend and
    // normalizer. Never open a writer, retain samples, or switch devices.
    void compareFormats(quint64 generation, const QJsonObject& preferences) {
        if (probe_ || (source_ && !warm_)) {
            emit owner_.finished(generation, 0, "Another recording is in progress.");
            return;
        }
        releaseInput();
        generation_ = generation;
        mix_.reset();
        prefs_ = {};
        const auto inputs = QMediaDevices::audioInputs();
        current_ = Capture::candidates(describe(inputs), preferences).value(0);
        probe_ = std::make_unique<FormatProbe>();
        probe_->startup = preferences["startup"].toObject();
        for (const auto& input : inputs)
            if (deviceId(input) == current_)
                probe_->device = input;
        const auto& device = probe_->device;
        if (device.isNull())
            return finishProbe("No enabled microphone is available.");
        if (probe_->benchmark()) {
            const auto& options = probe_->startup;
            if (!options["warmSeconds"].toInt() && !options["preRoll"].toBool() &&
                !options["readySound"].toBool() && !options["nativeInput"].toBool())
                return finishProbe("All startup options are off. The configurations match.");
        } else if (!device.isFormatSupported(speechFormat()) || device.preferredFormat() == speechFormat())
            return finishProbe("Both settings use the same format on this microphone.");
        beginTrial();
    }
    void cool() {
        prefs_["warmSeconds"] = 0;
        if (warm_)
            releaseInput();
    }
    void devicesChanged() {
        if (probe_)
            return finishProbe("Microphones changed. Run the comparison again.");
        if (warm_)
            return releaseInput();
        if (!source_)
            return;
        for (const auto& input : QMediaDevices::audioInputs())
            if (deviceId(input) == current_)
                return;
        recover("The microphone disconnected.");
    }
    void openNext(const QString& error) {
        const auto inputs = QMediaDevices::audioInputs();
        const auto available = Capture::candidates(describe(inputs), prefs_);
        timings_["discovery"] = trigger_.elapsed();
        // Do not carry samples across a change in the effective device.
        if (warm_ && (available.value(0) != current_ || !stream_ || source_->error() != QAudio::NoError ||
                      !deadline_->isActive()))
            releaseInput();
        for (const auto& id : available) {
            if (failed_.contains(id))
                continue;
            for (const auto& input : inputs) {
                if (id != deviceId(input))
                    continue;
                current_ = id;
                const bool reused = warm_;
                if (reused) {
                    // Drain pending OS buffers while still idle. Without explicit pre-roll
                    // no audio received before the new request may enter the writer.
                    drain();
                    normalizer_ = std::make_unique<Normalizer>(source_->format());
                    setWarm(false);
                    arm();
                }
                if (reused || openInput(input)) {
                    timings_["reused"] = reused;
                    timings_["rate"] = source_->format().sampleRate();
                    timings_["opened"] = trigger_.elapsed();
                    // An absent preferred mic is routine at startup. Only report a
                    // switch if another input already contributed to this recording.
                    emit owner_.opened(generation_, id, writer_.size() > 0);
                    if (!drain())
                        stop(generation_, "Cannot save audio. Check free disk space.");
                    return;
                }
                releaseInput();
                failed_.insert(id);
            }
        }
        writer_.finish();
        emit owner_.finished(generation_, writer_.size(), error);
    }
    void setWarm(bool value) {
        if (value == warm_)
            return;
        warm_ = value;
        emit owner_.warmChanged(value);
    }
    void recover(const QString& error) {
        if (probe_)
            return finishProbe("No audio received. Check the microphone and try again.");
        if (warm_)
            return releaseInput();
        if (!source_)
            return;
        if (stream_ && stream_->isOpen() && !drain()) {
            stop(generation_, "Cannot save audio. Check free disk space.");
            return;
        }
        failed_.insert(current_);
        releaseInput();
        openNext(error);
    }
    void releaseInput() {
        if (!source_)
            return;
        deadline_->stop();
        setWarm(false);
        preRoll_.clear();
        preview_.clear();
        normalizer_.reset();
        warmUntil_ = QDeadlineTimer{};
        auto* source = std::exchange(source_, nullptr);
        stream_ = nullptr;
        source->stop();
        source->deleteLater();
    }
    bool openInput(const QAudioDevice& input) {
        const auto epoch = ++epoch_;
        auto format = speechFormat();
        const auto preferred = input.preferredFormat();
        bool native = prefs_["nativeInput"].toBool() || !input.isFormatSupported(format);
#ifdef Q_OS_MACOS
        // Core Audio may accept a 16 kHz stream but deliver no buffers
        // when converting from the built-in mic. Let Normalizer resample.
        // The explicit comparison must still exercise both formats.
        if ((!probe_ || probe_->benchmark()) && preferred.sampleRate() != SampleRate && Normalizer(preferred).usable())
            native = true;
#endif
        if (native)
            format = preferred;
        normalizer_ = std::make_unique<Normalizer>(format);
        if (!normalizer_->usable())
            return false;
        source_ = new QAudioSource(input, format, this);
        source_->setBufferSize(format.bytesForDuration(100000));
        deadline_ = new QTimer(source_);
        deadline_->setTimerType(Qt::PreciseTimer);
        deadline_->setSingleShot(true);
        connect(deadline_, &QTimer::timeout, this, [this, epoch] {
            if (epoch == epoch_)
                recover("The microphone stopped delivering audio. The partial recording was kept.");
        });
        connect(
            source_, &QAudioSource::stateChanged, this,
            [this, epoch](auto state) {
                if (!source_ || epoch != epoch_)
                    return;
                if (state == QAudio::StoppedState || source_->error() != QAudio::NoError)
                    recover("The audio input was interrupted. Check the microphone before retrying.");
            },
            Qt::QueuedConnection);
        stream_ = source_->start();
        if (!stream_ || source_->error() != QAudio::NoError)
            return false;
        arm();
        connect(
            stream_, &QIODevice::readyRead, this,
            [this, epoch] {
                if (epoch == epoch_ && source_ && !drain())
                    stop(generation_, "Cannot save audio. Check free disk space.");
            },
            Qt::QueuedConnection);
        return true;
    }
    void arm() {
        preview_.clear();
        first_ = true;
        clock_.start();
        deadline_->start(4000);
    }
    void commitBuffer(quint64 generation) {
        if (generation == generation_ && source_ && !warm_ && !writer_.commitBuffer())
            stop(generation, "Cannot save audio. Check free disk space.");
    }
    void stop(quint64 generation, QString reason = {}, Capture::AfterStop policy = Capture::AfterStop::Release) {
        if (probe_ && generation == generation_)
            return finishProbe("Comparison stopped.");
        if (warm_ || !source_ || generation != generation_)
            return;
        deadline_->stop();
        if (reason.isEmpty() &&
            (!drain() || normalizer_->hasPartialFrame() || source_->error() != QAudio::NoError))
            reason = "The recording ended with incomplete audio.";
        if (mix_ && writer_.size() > 0 && writer_.flush())
            emit owner_.checkpoint(generation_, writer_.size(), mix_->hasSpeech());
        if (!writer_.finish(policy == Capture::AfterStop::Discard) && reason.isEmpty())
            reason = writer_.size() ? "Could not finish saving audio." : "No audio received.";
        const bool resume = policy == Capture::AfterStop::ResumeWarm;
        if (!mix_ && !resume && reason.isEmpty() && writer_.digitalSilence())
            reason = "The microphone recorded only silence. Check mute or choose another microphone and record again.";
        const int seconds = prefs_["warmSeconds"].toInt();
        // Cancel can only restore an existing warm interval on this same stream.
        // Keep the original deadline even across repeated short recordings.
        if (policy == Capture::AfterStop::StartWarm)
            warmUntil_.setRemainingTime(seconds * 1000, Qt::PreciseTimer);
        const auto remaining = warmUntil_.remainingTime();
        if (!mix_ && policy != Capture::AfterStop::Release && seconds > 0 && remaining > 0 &&
            reason.isEmpty() && !first_) {
            preRoll_.clear();
            preview_.clear();
            normalizer_ = std::make_unique<Normalizer>(source_->format());
            setWarm(true);
            deadline_->start(int(remaining));
        } else {
            releaseInput();
        }
        emit owner_.finished(generation, writer_.size(), reason);
    }
    void shutdown() {
        cool();
        stop(generation_, "Recording interrupted by shutdown.");
    }

  private:
    void finishProbe(const QString& message = {}) {
        const QJsonObject result{{"device", current_},
                                 {"direct", probe_->direct},
                                 {"native", probe_->native},
                                 {"rate", probe_->device.preferredFormat().sampleRate()},
                                 {"startup", probe_->startup},
                                 {"offRate", probe_->offRate},
                                 {"currentRate", probe_->currentRate},
                                 {"repeatOff", probe_->repeatOff},
                                 {"repeatCurrent", probe_->repeatCurrent},
                                 {"coverage", probe_->coverage},
                                 {"reused", probe_->reused},
                                 {"message", message}};
        releaseInput();
        probe_.reset();
        emit owner_.formatResult(generation_, result);
        emit owner_.finished(generation_, 0, {});
    }
    void beginTrial() {
        const bool current = probe_->useNative();
        prefs_ = current ? probe_->startup : QJsonObject{};
        if (!probe_->benchmark())
            prefs_["nativeInput"] = current;
        // Empty queued buffers as idle data, never as the first live sample.
        if (warm_ && stream_)
            drain();
        probe_->clock.start();
        if (probe_->benchmark()) {
            const auto inputs = QMediaDevices::audioInputs();
            const auto found = std::find_if(inputs.begin(), inputs.end(),
                                           [this](const auto& input) { return deviceId(input) == current_; });
            if (found == inputs.end())
                return finishProbe("Microphone disconnected.");
            probe_->device = *found;
        }
        if (warm_ && (!source_ || !stream_ || source_->error() != QAudio::NoError || !deadline_->isActive()))
            releaseInput();
        if (probe_->repeat() && current)
            probe_->coverage.append(int(preRoll_.bytes().size() * 1000 / BytesPerSecond));
        if (warm_) {
            ++probe_->reused;
            preRoll_.clear();
            normalizer_ = std::make_unique<Normalizer>(source_->format());
            setWarm(false);
            arm();
        } else if (!openInput(probe_->device)) {
            return finishProbe("Could not open the microphone for comparison.");
        }
        drain();
    }
    void completeTrial() {
        const auto ms = probe_->clock.elapsed();
        const bool current = probe_->useNative();
        const bool repeat = probe_->repeat();
        auto& samples = repeat ? (current ? probe_->repeatCurrent : probe_->repeatOff)
                               : (current ? probe_->native : probe_->direct);
        samples.append(ms);
        (current ? probe_->currentRate : probe_->offRate) = source_->format().sampleRate();
        if (!repeat && prefs_["warmSeconds"].toInt() > 0) {
            normalizer_ = std::make_unique<Normalizer>(source_->format());
            setWarm(true);
            deadline_->start(prefs_["warmSeconds"].toInt() * 1000);
        } else {
            releaseInput();
        }
        const int total = probe_->benchmark() ? 12 : 6;
        emit owner_.formatResult(generation_, {{"device", current_}, {"step", probe_->step()},
                                               {"total", total}, {"cue", prefs_["readySound"].toBool()}});
        if (probe_->step() == total)
            return finishProbe();
        QTimer::singleShot(150, this, [this, generation = generation_] {
            if (probe_ && generation == generation_)
                beginTrial();
        });
    }
    bool drain() {
        if (!stream_)
            return false;
        const auto raw = stream_->readAll();
        if (raw.isEmpty())
            return true;
        if (warm_ && !prefs_["preRoll"].toBool())
            return true;
        auto pcm = normalizer_->convert(raw);
        if (pcm.isEmpty())
            return true;
        if (probe_ && !warm_) {
            completeTrial();
            return true;
        }
        if (warm_) {
            preRoll_.push(pcm);
            return true;
        }
        if (first_) {
            timings_["buffer"] = trigger_.elapsed();
            timings_["preRollMs"] = int(preRoll_.bytes().size() * 1000 / BytesPerSecond);
            if (!preRoll_.bytes().isEmpty()) {
                if (!writer_.append(preRoll_.bytes()))
                    return false;
                preRoll_.clear();
            }
        }
        const bool boundary = mix_ && mix_->mix(pcm);
        if (!writer_.append(pcm))
            return false;
        if (first_) {
            timings_["saved"] = trigger_.elapsed();
            emit owner_.ready(generation_, current_, timings_);
        }
        deadline_->start(3000);
        if (mix_) {
            if (boundary) {
                if (!writer_.flush())
                    return false;
                emit owner_.checkpoint(generation_, writer_.size(), mix_->hasSpeech());
                mix_->resetSpan();
            }
            if (first_ || clock_.elapsed() >= 120 || boundary) {
                emit owner_.meetingProgress(generation_, writer_.flushed(), mix_->hasSpeech());
                first_ = false;
                clock_.restart();
            }
            return true;
        }
        if (waveformEnabled_) {
            preview_.append(pcm);
            if (preview_.size() > WaveWindowBytes)
                preview_.remove(0, preview_.size() - WaveWindowBytes);
        }
        if (first_ || clock_.elapsed() >= 33) {
            emit owner_.received(generation_, Levels{waveform(preview_, 28), writer_.size()});
            first_ = false;
            clock_.restart();
        }
        return true;
    }
    Capture& owner_;
    quint64 generation_ = 0, epoch_ = 0;
    QJsonObject prefs_;
    QSet<QString> failed_;
    QString current_;
    QAudioSource* source_ = nullptr;
    QPointer<QIODevice> stream_;
    QTimer* deadline_ = nullptr;
    QDeadlineTimer warmUntil_;
    QElapsedTimer clock_, trigger_;
    QJsonObject timings_;
    PreRoll preRoll_;
    bool warm_ = false, waveformEnabled_ = true;
    QByteArray preview_;
    bool first_ = true;
    WaveWriter writer_;
    std::shared_ptr<MeetingMix> mix_;
    std::unique_ptr<Normalizer> normalizer_;
    std::unique_ptr<FormatProbe> probe_;
};

Capture::Capture(QObject* parent) : QObject(parent), worker_(new CaptureWorker(*this)) {
    worker_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
    thread_.setObjectName("Kol audio");
    thread_.start();
}
Capture::~Capture() {
    QMetaObject::invokeMethod(worker_, &CaptureWorker::shutdown, Qt::BlockingQueuedConnection);
    thread_.quit();
    thread_.wait();
}
namespace {
QJsonArray describe(const QList<QAudioDevice>& inputs, bool labels) {
    QJsonArray devices;
    for (const auto& device : inputs) {
        if (!labels) {
            devices.append(QJsonObject{{"id", deviceId(device)}, {"default", device.isDefault()}});
            continue;
        }
        QString name = device.description();
        int count = 0;
        int index = 0;
        for (const auto& other : inputs) {
            if (other.description().compare(device.description(), Qt::CaseInsensitive) == 0) {
                ++count;
                if (device.id() == other.id())
                    index = count;
            }
        }
        if (count > 1) {
            name.prepend(QString("#%1 · ").arg(index));
#ifdef Q_OS_LINUX
            // PulseAudio USB source names often include a receiver serial.
            const auto id = QString::fromUtf8(device.id());
            if (id.startsWith("alsa_input.usb-")) {
                const auto serial = id.section("-0", 0, 0).section('_', -1);
                if (serial.size() >= 5 && serial.at(0).isLetter() && serial.at(1).isDigit())
                    name += " · …" + serial.right(5);
            }
#endif
        }
        devices.append(
            QJsonObject{{"id", deviceId(device)}, {"name", name}, {"default", device.isDefault()}});
    }
    return devices;
}
} // namespace
QJsonArray Capture::devices() {
    return describe(QMediaDevices::audioInputs(), true);
}
QStringList Capture::candidates(const QJsonArray& devices, const QJsonObject& prefs, QString* automatic) {
    QStringList available, result, priority;
    QString system;
    for (const auto& value : devices) {
        const auto device = value.toObject();
        const auto id = device["id"].toString();
        available.append(id);
        if (device["default"].toBool())
            system = id;
    }
    for (const auto& value : prefs["microphones"].toArray()) {
        const auto mic = value.toObject();
        const auto id = mic["id"].toString();
        if (!mic["enabled"].toBool())
            available.removeAll(id);
        else
            priority.append(id);
    }
    const auto add = [&](const QString& id) {
        if (available.contains(id) && !result.contains(id))
            result.append(id);
    };
    const auto selected = prefs["device"].toString();
    if (!prefs["micFallback"].toBool(true)) {
        if (automatic)
            *automatic = available.contains(system) ? system : QString{};
        add(selected.isEmpty() ? system : selected);
        return result;
    }
    for (const auto& id : priority)
        add(id);
    add(system);
    for (const auto& id : available)
        add(id);
    // The Automatic entry still needs the actual default's usage count
    // while a different input is pinned.
    if (automatic)
        *automatic = result.value(0);
    if (!selected.isEmpty() && result.removeOne(selected))
        result.prepend(selected);
    return result;
}
void Capture::compareFormats(quint64 generation, const QJsonObject& preferences) {
    const QJsonObject prefs{{"startup", preferences["startup"]},
                            {"device", preferences["device"]},
                            {"micFallback", preferences["micFallback"]},
                            {"microphones", preferences["microphones"]}};
    QMetaObject::invokeMethod(worker_,
                              [=, worker = worker_] { worker->compareFormats(generation, prefs); });
}
void Capture::devicesChanged() {
    QMetaObject::invokeMethod(worker_, &CaptureWorker::devicesChanged);
}
void Capture::start(quint64 generation, const QJsonObject& preferences, const QString& path,
                    QElapsedTimer trigger, std::shared_ptr<MeetingMix> mix) {
    if (!trigger.isValid())
        trigger.start();
    QJsonObject prefs;
    for (const auto* key : {"device", "micFallback", "microphones", "warmSeconds", "preRoll",
                            "nativeInput", "skipWaveform", "minimumDictationMs"})
        prefs[key] = preferences[key];
    QMetaObject::invokeMethod(
        worker_, [=, worker = worker_] { worker->start(generation, prefs, path, trigger, mix); });
}
void Capture::commitBuffer(quint64 generation) {
    QMetaObject::invokeMethod(worker_, [=, worker = worker_] { worker->commitBuffer(generation); });
}
void Capture::cool() {
    QMetaObject::invokeMethod(worker_, &CaptureWorker::cool);
}
void Capture::stop(quint64 generation, AfterStop policy) {
    QMetaObject::invokeMethod(worker_,
                              [=, worker = worker_] { worker->stop(generation, {}, policy); });
}
} // namespace kol
