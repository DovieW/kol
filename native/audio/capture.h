#pragma once
#include "wave.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QThread>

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

class CaptureWorker;
class Capture final : public QObject {
    Q_OBJECT
  public:
    explicit Capture(QObject* parent = nullptr);
    ~Capture() override;
    static QJsonArray devices();
    static QStringList candidates(const QJsonArray& devices, const QJsonObject& prefs);
    void start(quint64 generation, const QJsonObject& preferences, const QString& path,
               QElapsedTimer trigger = {});
    void devicesChanged();
    void stop(quint64 generation, bool allowWarm = false);
    void cool();
  signals:
    void received(quint64 generation, const kol::Levels& levels);
    void finished(quint64 generation, qint64 bytes, const QString& error);
    void warmChanged(bool active);
    void ready(quint64 generation, QString id, QJsonObject timings);
    void opened(quint64 generation, QString id, bool fallback);

  private:
    QThread thread_;
    CaptureWorker* worker_;
};
} // namespace kol
