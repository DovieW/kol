#pragma once
#include "wave.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QThread>

namespace kol {
// The backend and file are owned by one worker. No PCM queue on the UI thread.
class CaptureWorker;
class Capture final : public QObject {
    Q_OBJECT
  public:
    explicit Capture(QObject* parent = nullptr);
    ~Capture() override;
    static QJsonArray devices();
    static QStringList candidates(const QJsonArray& devices, const QJsonObject& prefs);
    void start(quint64 generation, const QJsonObject& preferences, const QString& path);
    void devicesChanged();
    void stop(quint64 generation);
  signals:
    void received(quint64 generation, const kol::Levels& levels);
    void finished(quint64 generation, qint64 bytes, const QString& error);
    void opened(quint64 generation, QString id, bool fallback);

  private:
    QThread thread_;
    CaptureWorker* worker_;
};
} // namespace kol
