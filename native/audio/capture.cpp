#include "capture.h"
#include <QAudioSource>
#include <QElapsedTimer>
#include <QMediaDevices>
#include <QJsonObject>
#include <utility>
#include <QPointer>
#include <QTimer>
#include <memory>

namespace kol {
namespace {
QString deviceId(const QAudioDevice& device) {
    return QString::fromLatin1(device.id().toBase64(QByteArray::Base64UrlEncoding));
}
} // namespace

class CaptureWorker final : public QObject {
  public:
    explicit CaptureWorker(Capture& owner) : owner_(owner) {}
    void start(quint64 generation, const QString& device, const QString& path) {
        if (source_) {
            emit owner_.finished(generation, 0, "Another recording is in progress.");
            return;
        }
        generation_ = generation;
        QAudioDevice input;
        if (device.isEmpty())
            input = QMediaDevices::defaultAudioInput();
        else
            for (const auto& candidate : QMediaDevices::audioInputs()) {
                if (deviceId(candidate) == device) {
                    input = candidate;
                    break;
                }
            }
        if (input.isNull()) {
            emit owner_.finished(generation, 0, "Microphone unavailable. Check Audio settings.");
            return;
        }
        QAudioFormat format;
        format.setChannelCount(1);
        format.setSampleRate(SampleRate);
        format.setSampleFormat(QAudioFormat::Int16);
        if (!input.isFormatSupported(format))
            format = input.preferredFormat();
        normalizer_ = std::make_unique<Normalizer>(format);
        if (!normalizer_->usable() || !writer_.open(path)) {
            emit owner_.finished(
                generation, 0, "Cannot prepare the recording. Check the microphone and free disk space.");
            return;
        }
        source_ = new QAudioSource(input, format, this);
        source_->setBufferSize(format.bytesForDuration(100000));
        deadline_ = new QTimer(source_);
        deadline_->setSingleShot(true);
        connect(deadline_, &QTimer::timeout, this, [this, generation] {
            stop(generation, "The microphone stopped delivering audio. The partial recording was kept.");
        });
        connect(
            source_, &QAudioSource::stateChanged, this,
            [this, generation](auto state) {
                if (!source_ || generation != generation_)
                    return;
                if (state == QAudio::StoppedState || source_->error() != QAudio::NoError)
                    stop(generation,
                         "The audio input was interrupted. Check the microphone before retrying.");
            },
            Qt::QueuedConnection);
        stream_ = source_->start();
        if (!stream_ || source_->error() != QAudio::NoError) {
            stop(generation, "Cannot open the microphone. Check its permissions.");
            return;
        }
        preview_.clear();
        first_ = true;
        clock_.start();
        deadline_->start(4000);
        connect(
            stream_, &QIODevice::readyRead, this,
            [this, generation] {
                if (generation == generation_ && source_ && !drain())
                    stop(generation, "Cannot save audio. Check free disk space.");
            },
            Qt::QueuedConnection);
        if (!drain())
            stop(generation, "Cannot save audio. Check free disk space.");
    }
    void stop(quint64 generation, QString reason = {}) {
        if (!source_ || generation != generation_)
            return;
        deadline_->stop();
        if (reason.isEmpty() &&
            (!drain() || normalizer_->hasPartialFrame() || source_->error() != QAudio::NoError))
            reason = "The recording ended with incomplete audio.";
        auto* source = std::exchange(source_, nullptr);
        stream_ = nullptr;
        source->stop();
        source->deleteLater();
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
        constexpr int window = BytesPerSecond / 3;
        preview_.append(pcm);
        if (preview_.size() > window)
            preview_.remove(0, preview_.size() - window);
        if (first_ || clock_.elapsed() >= 33) {
            emit owner_.received(generation_, Levels{waveform(preview_, 28), writer_.size()});
            first_ = false;
            clock_.restart();
        }
        return true;
    }
    Capture& owner_;
    quint64 generation_ = 0;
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
void Capture::start(quint64 generation, const QString& device, const QString& path) {
    QMetaObject::invokeMethod(worker_,
                              [=, worker = worker_] { worker->start(generation, device, path); });
}
void Capture::stop(quint64 generation) {
    QMetaObject::invokeMethod(worker_, [=, worker = worker_] { worker->stop(generation); });
}
} // namespace kol
