#pragma once
#include "audio/capture.h"
#include "platform/computer_audio.h"
#include "transcription.h"
#include <memory>

namespace kol {
// Lives in the tray. Closing or minimizing the workbench cannot discard a
// recording, and captive dictation shortcuts never drive this state machine.
class MeetingSession final : public QObject {
    Q_OBJECT
  public:
    explicit MeetingSession(MeetingStore& store, const Settings* settings = nullptr);
    ~MeetingSession() override;
    QString start(const QString& id, const QJsonObject& prefs, bool computer, bool captions);
    QString pause(bool finish = false);
    QString mute(bool computer, bool muted);
    QString retry(const QString& id, const QJsonObject& prefs);
    void stopTranscription();
    void devicesChanged();
    void completed() {
        phase_ = "completed";
        emit changed();
    }
    void forget(const QString& id);
    bool recording() const { return bool(input_); }
    bool working() const { return recording() || tx_.active(); }
    QString id() const { return id_; }
    qint64 position() const { return take_.base + flushed_; }
    QJsonObject status() const;
  signals:
    void changed();
    void closed();
    void audioChanged();
    void microphone(QString id);
    void meter(QJsonObject levels);
    void line(QJsonObject caption);
    void preview(QString text);

  private:
    void startComputer();
    void finish(qint64 bytes, QString error);
    void checkpoint(qint64 bytes, bool speech);
    MeetingStore& store_;
    Provider provider_;
    MeetingTranscription tx_;
    MeetingTake take_;
    std::shared_ptr<MeetingMix> mix_;
    std::unique_ptr<ComputerAudio> computer_;
    std::unique_ptr<Capture> input_;
    bool mutedByUser_ = false;
    quint64 generation_ = 0;
    qint64 flushed_ = 0;
    QString id_, mic_, phase_, system_, issue_, systemIssue_;
    QSet<QString> used_;
};
} // namespace kol
