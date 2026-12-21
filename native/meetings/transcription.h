#pragma once
#include "providers/provider.h"
#include "store.h"
#include <QTimer>
#include <functional>

namespace kol {
class Live;

class MeetingTranscription final : public QObject {
    Q_OBJECT
  public:
    using OpenStream = std::function<void(Live*, const QJsonObject&)>;
    MeetingTranscription(MeetingStore& store, Provider& provider, OpenStream openStream = {});
    ~MeetingTranscription() override;
    void start(const QString& id, const QJsonObject& request, bool recording);
    void cancel();
    void captureEnded();
    bool matches(const QJsonObject& request) const { return request_ == request; }
    void resume() { recording_ = true; }
    void committed();
    void progress(const MeetingTake& take, qint64 bytes, bool speech);
    bool active() const { return active_; }
    bool realtime() const { return realtime_; }
    QString id() const { return id_; }
    QJsonObject status() const;
  signals:
    void changed();
    void line(QJsonObject caption);
    void preview(QString text);

  private:
    void connectLive();
    void closeLive();
    void upload();
    void complete(const Outcome& result);
    void failure(const QString& error, bool reconnect);
    void stop();
    MeetingStore& store_;
    Provider& provider_;
    const OpenStream openStream_;
    Live* live_ = nullptr;
    QTimer retry_;
    MeetingSpan current_;
    QString id_, trouble_;
    quint64 token_ = 0;
    QJsonObject request_;
    int failures_ = 0, pending_ = 0;
    bool active_ = false, recording_ = false, realtime_ = false, streaming_ = false;
};
} // namespace kol
