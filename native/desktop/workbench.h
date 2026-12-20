#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <functional>
namespace kol {
class Workbench final : public QObject {
    Q_OBJECT
  public:
    using Reply = std::function<void(const QJsonObject&)>;
    Workbench();
    ~Workbench() override;
    void request(QString action, const QJsonObject& args, Reply reply);
    void detach();
    QJsonArray jobs() const { return jobs_; }
    bool busy() const { return active_ > 0 || !pending_.isEmpty(); }
    void pauseAll();
    void drain();
  signals:
    void drained();
    void update(const QJsonObject& data);
    void failed(const QString& message);

  private:
    void launch();
    void read();
    void failAll();
    void closeIfIdle();
    QProcess process_;
    QJsonArray jobs_;
    QHash<int, Reply> pending_;
    QByteArray queued_, buffer_;
    int sequence_ = 0;
    int active_ = 0;
    bool attached_ = false;
    bool stopping_ = false;
    bool broken_ = false;
    bool draining_ = false;
};
} // namespace kol
