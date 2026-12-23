#pragma once
#include <QFileSystemWatcher>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>
#include <functional>
namespace kol {
// Owned by the library window. Observe external writers without keeping a
// terminal process or SQLite connection open in the tray.
class LibraryMonitor final : public QObject {
    Q_OBJECT
  public:
    LibraryMonitor();
    static bool hasSharedTranscripts();
    void observe(bool files, bool shared);
  signals:
    void changed(bool filesChanged);

  private:
    void scan(bool notify);
    bool files_ = false, shared_ = false;
    QFileSystemWatcher watcher_;
    QTimer pending_;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QTimer openJournal_;
#endif
    QList<qint64> stamp_;
};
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
