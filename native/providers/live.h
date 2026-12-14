#pragma once
#include <QWebSocket>
#include <QJsonObject>
#include <QFile>
#include <QTimer>
class ProviderTest;
namespace kol {
class Live final : public QObject {
    Q_OBJECT
    friend class ::ProviderTest;

  public:
    explicit Live(QObject* parent = nullptr);
    void start(QJsonObject request, QString file);
    void pump(qint64 finalSize = -1);
    void cancel();
    static QByteArray pcm24(QByteArrayView pcm);
  signals:
    void preview(QString text);
    void finished(QString text, QString error);

  private:
    void open(QByteArray key);
    void eventData(const QString& message);
    void send(QJsonObject event);
    void finish(QString text = {},
                QString error = "Live transcription interrupted. Check the connection and model access.");
    QWebSocket socket_;
    QTimer timer_;
    QFile audio_;
    QJsonObject request_;
    QString partial_, item_, final_, commit_;
    bool ready_ = false, closed_ = false, sent_ = false, completed_ = false;
    qint64 total_ = -1;
};
} // namespace kol
