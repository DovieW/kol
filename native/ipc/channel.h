#pragma once
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>

namespace kol {
constexpr qint64 requestLimit = 2 * 1024 * 1024;
constexpr qint64 responseLimit = 16 * 1024 * 1024;
QString socketPath(const QString& root);
QJsonObject ok(QJsonValue data = true);
QJsonObject problem(const QString& error);
QByteArray frame(const QJsonObject& value);
QJsonObject call(const QString& root, const QJsonObject& command, bool& connected, int timeout = 3000);

class Server final : public QObject {
    Q_OBJECT
  public:
    Server();
    bool listen(const QString& root);
    QString windowTicket();
    bool hasWindow() const { return window_; }
    void notify(const QString& event, const QJsonValue& data = {});
    void reply(QPointer<QLocalSocket> socket, int id, const QJsonObject& result);
  signals:
    void request(QLocalSocket* socket, int id, const QString& action, const QJsonObject& params,
                 bool window);
    void windowClosed();

  private:
    void read(QLocalSocket* socket);
    QLocalServer server_;
    QPointer<QLocalSocket> window_;
    QString ticket_;
};
} // namespace kol
