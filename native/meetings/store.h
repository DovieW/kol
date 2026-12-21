#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>

namespace kol {

// A take is a continuous recording between Start/Resume and Pause/Finish.
// Positions are absolute mono PCM byte offsets, without WAV headers or pauses.
struct MeetingTake {
    QString id;
    int part = 0;
    qint64 base = 0;
    qint64 covered = 0;
    bool captions = false;
};

struct MeetingSpan {
    QString id;
    int part = 0;
    qint64 position = 0;
    qint64 offset = 0;
    qint64 bytes = 0;
    explicit operator bool() const { return bytes > 0; }
};

// Only the resident writes. The WAV also acts as the upload backlog, so
// disconnection and long meetings never require an in-memory audio queue.
class MeetingStore final {
  public:
    explicit MeetingStore(const QString& root);
    ~MeetingStore();
    Q_DISABLE_COPY_MOVE(MeetingStore)
    bool exists() const;
    bool open(bool readOnly = false);
    bool recover();
    QString folder(const QString& id) const;
    QString wave(const QString& id, int part) const;
    QString image(const QString& id, const QString& key) const;
    bool create(const QString& id, const QString& title, qint64 created);
    bool begin(const QString& id, const QJsonObject& options, MeetingTake& take);
    bool checkpoint(MeetingTake& take, qint64 end, bool speech);
    bool close(MeetingTake& take, qint64 bytes, bool finish, const QString& warning = {});
    bool finishDraft(const QString& id);
    bool erase(const QString& id);
    bool edit(const QString& id, const QString& title, const QString& notes, int version);
    bool attach(const QString& id, const QString& key, qint64 position);
    bool removeImage(const QString& id, const QString& key);
    MeetingSpan next(const QString& id) const;
    int pending(const QString& id) const;
    QByteArray read(const MeetingSpan& span) const;
    bool resolve(const MeetingSpan& span, const QString& text, const QJsonObject& request);
    bool revise(const QString& id, qint64 position, const QString& prior, const QString& text);
    QJsonObject summary(const QString& id) const;
    QJsonObject detail(const QString& id) const;
    QJsonObject captions(const QString& id, bool forward, qint64 cursor = -1) const;
    QJsonArray page(const QJsonObject& options) const;
    QString text(const QString& id, bool timestamps, QString& error) const;

  private:
    bool run(const QString& sql, const QVariantList& args = {}, bool single = false) const;
    bool end(bool success);
    bool insert(const MeetingTake& take, qint64 start, qint64 end, bool speech);
    QString root_;
    QSqlDatabase db_;
};

} // namespace kol
