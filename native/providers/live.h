#pragma once
#include <QFile>
#include <QJsonObject>
#include <QTimer>
#include <QWebSocket>
class ProviderTest;
namespace kol {
class Live final : public QObject {
    Q_OBJECT
    friend class ::ProviderTest;

  public:
    explicit Live(QObject* parent = nullptr);
    void start(QJsonObject request, QString file);
    void pump(qint64 finalSize = -1);
    // A meeting reuses one connection, explicitly committing disjoint
    // ranges of a growing WAV. At most one turn awaits acknowledgement.
    void startStream(QJsonObject request);
    void range(const QString& path, qint64 start, qint64 end, bool commit);
    void cancel();
    QJsonObject usage() const { return usage_; }
    static QByteArray pcm24(QByteArrayView pcm);
  signals:
    void milestone(const QString& name);
    void preview(QString text);
    void chunkReady(QString text);
    void finished(QString text, QString error, bool retryable);

  private:
    void open(QByteArray key);
    void eventData(const QString& message);
    void send(QJsonObject event);
    void finish(QString text = {},
                QString error = "Live transcription interrupted. Check the connection and model access.",
                bool retryable = true);
    QWebSocket socket_;
    QTimer timer_;
    QFile audio_;
    QJsonObject request_, usage_;
    QString partial_, item_, final_, commit_;
    bool ready_ = false, closed_ = false, sent_ = false, completed_ = false;
    bool stream_ = false, accessDenied_ = false;
    qint64 total_ = -1, offset_ = 0, available_ = 0;
};
} // namespace kol
