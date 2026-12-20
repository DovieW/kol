#include "capture.h"
#include <QAudioSource>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QMediaDevices>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <memory>
#include <utility>

namespace kol {
namespace {
QString deviceId(const QAudioDevice& device) {
    return QString::fromLatin1(device.id().toBase64(QByteArray::Base64UrlEncoding));
}
} // namespace

class CaptureWorker final : public QObject {
  public:
    explicit CaptureWorker(Capture& owner) : owner_(owner) {}
    void start(quint64 generation, const QJsonObject& preferences, const QString& path) {
        if (source_) {
            emit owner_.finished(generation, 0, "Another recording is in progress.");
            return;
        }
        generation_ = generation;
        prefs_ = preferences;
        failed_.clear();
        if (!writer_.open(path)) {
            emit owner_.finished(generation, 0, "Cannot prepare the recording. Check free disk space.");
            return;
        }
        openNext("Microphone unavailable. Check Audio settings.");
    }
    void devicesChanged() {
        if (!source_)
            return;
        for (const auto& input : QMediaDevices::audioInputs())
            if (deviceId(input) == current_)
                return;
        recover("The microphone disconnected.");
    }
    void openNext(const QString& error) {
        const auto inputs = QMediaDevices::audioInputs();
        const auto available = Capture::candidates(Capture::devices(), prefs_);
        for (const auto& id : available) {
            if (failed_.contains(id))
                continue;
            for (const auto& input : inputs) {
                if (id != deviceId(input))
                    continue;
                current_ = id;
                if (openInput(input)) {
                    const bool fallback = !failed_.isEmpty() || (!prefs_["device"].toString().isEmpty() &&
                                                                 prefs_["device"] != id);
                    emit owner_.opened(generation_, id, fallback);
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
    void recover(const QString& error) {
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
        auto* source = std::exchange(source_, nullptr);
        stream_ = nullptr;
        source->stop();
        source->deleteLater();
    }
    bool openInput(const QAudioDevice& input) {
        const auto epoch = ++epoch_;
        QAudioFormat format;
        format.setChannelCount(1);
        format.setSampleRate(SampleRate);
        format.setSampleFormat(QAudioFormat::Int16);
        if (!input.isFormatSupported(format))
            format = input.preferredFormat();
        normalizer_ = std::make_unique<Normalizer>(format);
        if (!normalizer_->usable())
            return false;
        source_ = new QAudioSource(input, format, this);
        source_->setBufferSize(format.bytesForDuration(100000));
        deadline_ = new QTimer(source_);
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
        preview_.clear();
        first_ = true;
        clock_.start();
        deadline_->start(4000);
        connect(
            stream_, &QIODevice::readyRead, this,
            [this, epoch] {
                if (epoch == epoch_ && source_ && !drain())
                    stop(generation_, "Cannot save audio. Check free disk space.");
            },
            Qt::QueuedConnection);
        return true;
    }
    void stop(quint64 generation, QString reason = {}) {
        if (!source_ || generation != generation_)
            return;
        deadline_->stop();
        if (reason.isEmpty() &&
            (!drain() || normalizer_->hasPartialFrame() || source_->error() != QAudio::NoError))
            reason = "The recording ended with incomplete audio.";
        releaseInput();
        if (!writer_.finish() && reason.isEmpty())
            reason = writer_.size() ? "Could not finish saving audio." : "No audio received.";
        emit owner_.finished(generation, writer_.size(), reason);
    }
    void shutdown() { stop(generation_, "Recording interrupted by shutdown."); }

  private:
    bool drain() {
        if (!stream_)
            return false;
        const auto raw = stream_->readAll();
        if (raw.isEmpty())
            return true;
        const auto pcm = normalizer_->convert(raw);
        if (pcm.isEmpty())
            return true;
        if (!writer_.append(pcm))
            return false;
        deadline_->start(3000);
        preview_.append(pcm);
        if (preview_.size() > WaveWindowBytes)
            preview_.remove(0, preview_.size() - WaveWindowBytes);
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
    QElapsedTimer clock_;
    QByteArray preview_;
    bool first_ = true;
    WaveWriter writer_;
    std::unique_ptr<Normalizer> normalizer_;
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
QJsonArray Capture::devices() {
    QJsonArray devices;
    const auto inputs = QMediaDevices::audioInputs();
    for (const auto& device : inputs) {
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
        devices.append(QJsonObject{
            {"id", deviceId(device)}, {"name", name}, {"default", device.isDefault()}});
    }
    return devices;
}
QStringList Capture::candidates(const QJsonArray& devices, const QJsonObject& prefs) {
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
        add(selected.isEmpty() ? system : selected);
        return result;
    }
    add(selected);
    for (const auto& id : priority)
        add(id);
    add(system);
    for (const auto& id : available)
        add(id);
    return result;
}
void Capture::devicesChanged() {
    QMetaObject::invokeMethod(worker_, &CaptureWorker::devicesChanged);
}
void Capture::start(quint64 generation, const QJsonObject& preferences, const QString& path) {
    QJsonObject prefs;
    for (const auto* key : {"device", "micFallback", "microphones"})
        prefs[key] = preferences[key];
    QMetaObject::invokeMethod(worker_, [=, worker = worker_] { worker->start(generation, prefs, path); });
}
void Capture::stop(quint64 generation) {
    QMetaObject::invokeMethod(worker_, [=, worker = worker_] { worker->stop(generation); });
}
} // namespace kol
