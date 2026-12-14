#pragma once
#include "wave.h"
#include <QJsonArray>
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
    void start(quint64 generation, const QString& device, const QString& path);
    void stop(quint64 generation);
  signals:
    void received(quint64 generation, const kol::Levels& levels);
    void finished(quint64 generation, qint64 bytes, const QString& error);

  private:
    QThread thread_;
    CaptureWorker* worker_;
};
} // namespace kol
