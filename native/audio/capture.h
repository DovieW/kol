#pragma once
#include "wave.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QThread>
#include <memory>

namespace kol {
// The backend and file are owned by one worker. No PCM queue on the UI thread.
class PreRoll {
  public:
    static constexpr int limit = BytesPerSecond / 2;
    void push(QByteArrayView pcm) {
        if (pcm.size() >= limit)
            pcm = pcm.last(limit);
        if (bytes_.size() + pcm.size() > limit)
            bytes_.remove(0, bytes_.size() + pcm.size() - limit);
        bytes_.append(pcm.data(), pcm.size());
    }
    QByteArrayView bytes() const { return bytes_; }
    void clear() {
        bytes_.fill(0);
        bytes_.clear();
    }

  private:
    QByteArray bytes_;
};

class MeetingMix;
class CaptureWorker;
class Capture final : public QObject {
    Q_OBJECT
  public:
    explicit Capture(QObject* parent = nullptr);
    ~Capture() override;
    static QJsonArray devices();
    static QStringList candidates(const QJsonArray& devices, const QJsonObject& prefs,
                                  QString* automatic = nullptr);
    void start(quint64 generation, const QJsonObject& preferences, const QString& path,
               QElapsedTimer trigger = {}, std::shared_ptr<MeetingMix> mix = {});
    void compareFormats(quint64 generation, const QJsonObject& preferences);
    void devicesChanged();
    enum class AfterStop { Release, StartWarm, ResumeWarm, Discard };
    void commitBuffer(quint64 generation);
    void stop(quint64 generation, AfterStop policy = AfterStop::Release);
    void cool();
    void sessionAway() {
        cool();
        emit suspended();
    }
  signals:
    void suspended();
    void received(quint64 generation, const kol::Levels& levels);
    void finished(quint64 generation, qint64 bytes, const QString& error);
    void meetingProgress(quint64 generation, qint64 flushed, bool speech);
    void checkpoint(quint64 generation, qint64 bytes, bool speech);
    void warmChanged(bool active);
    void ready(quint64 generation, QString id, QJsonObject timings);
    void formatResult(quint64 generation, QJsonObject result);
    void opened(quint64 generation, QString id, bool switchedInput);

  private:
    QThread thread_;
    CaptureWorker* worker_;
};
} // namespace kol
