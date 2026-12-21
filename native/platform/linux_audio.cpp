#include "computer_audio.h"
#include <QProcess>
#include <QStandardPaths>

namespace kol {
namespace {
// PulseAudio and PipeWire's Pulse server expose a monitor of the default
// output. Let the server downmix/resample once and keep the pipe small.
class PulseMonitor final : public ComputerAudio {
  public:
    explicit PulseMonitor(std::shared_ptr<MeetingMix> mix) : ComputerAudio(std::move(mix)) {}
    ~PulseMonitor() override {
        process_.disconnect(this);
        if (process_.state() != QProcess::NotRunning) {
            process_.kill();
            process_.waitForFinished(1000);
        }
    }
    void start() override {
        const auto path = QStandardPaths::findExecutable("parec");
        if (path.isEmpty()) {
            emit failed("Install pulseaudio-utils to include computer audio.");
            return;
        }
        connect(&process_, &QProcess::readyReadStandardOutput, this, [this] {
            bytes_ += process_.readAllStandardOutput();
            const auto n = bytes_.size() / 2 * 2;
            if (!n)
                return;
            mix_->push(QByteArrayView(bytes_).first(n));
            bytes_.remove(0, n);
            if (!ready_) {
                ready_ = true;
                emit ready();
            }
        });
        connect(&process_, &QProcess::errorOccurred, this, [this] { stopped(); });
        connect(&process_, &QProcess::finished, this, [this] { stopped(); });
        process_.setStandardErrorFile(QProcess::nullDevice());
        process_.start(path, {"--device=@DEFAULT_MONITOR@", "--client-name=Kol meeting", "--raw",
                              "--format=s16le", "--channels=1", "--rate=16000", "--latency-msec=40",
                              "--process-time-msec=20"});
    }

  private:
    void stopped() {
        if (failed_)
            return;
        failed_ = true;
        emit failed("Computer audio stopped. Check the system output and PulseAudio or PipeWire.");
    }
    QProcess process_;
    QByteArray bytes_;
    bool ready_ = false, failed_ = false;
};
} // namespace
std::unique_ptr<ComputerAudio> ComputerAudio::create(std::shared_ptr<MeetingMix> mix) {
    return std::make_unique<PulseMonitor>(std::move(mix));
}
} // namespace kol
