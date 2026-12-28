#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QString>

namespace kol {
// Only the resident process opens for writing. Audio paths are derived from
// internal IDs, never from request parameters or editable database columns.
class History final {
  public:
    explicit History(QString root);
    ~History();
    Q_DISABLE_COPY_MOVE(History)
    bool open();
    bool openReadOnly(const QJsonObject& preferences = {}, qint64 now = 0);
    bool recover();
    bool countMicrophone(const QString& id);
    QJsonArray withUsage(QJsonArray devices) const;
    QString audioPath(const QString& id) const;
    bool start(const QString& id, const QJsonObject& snapshot, qint64 timestamp);
    bool beginTranscription(const QString& id, qint64 bytes, const QJsonObject& snapshot, bool reroute = false);
    bool transition(const QString& id, const QString& status, qint64 bytes, const QString& error = {});
    bool checkpoint(const QString& id, int part, const QString& text);
    QStringList parts(const QString& id) const;
    bool setRaw(const QString& id, const QString& text);
    bool transcribeAudioOnly(const QString& id, qint64 bytes, const QJsonObject& snapshot);
    bool finishAudioOnly(const QString& id, qint64 bytes);
    bool finish(const QString& id, const QString& cleaned, const QString& error = {});
    bool edit(const QString& id, const QString& text);
    bool retry(const QString& id, const QJsonObject& request);
    bool setArchived(const QString& id, bool archived);
    bool erase(const QString& id);
    // Content-free measurements are independent of history retention.
    QJsonObject outcome(const QString& id) const;
    bool recordOutcome(const QString& id, const QJsonObject& data);
    bool shareOutcome(const QString& id, const QString& installation, const QString& provider);
    QJsonArray pendingUsage(const QString& installation, int limit = 8) const;
    void acknowledgeUsage(const QString& installation, const QJsonArray& groups);
    void recordDeferredRestore(const QString& id, double elapsedMs);
    bool recordLatency(const QString& id, const QJsonObject& trace);
    void recordUsage(const QString& id, bool cleanup, const QString& model, qint64 input, qint64 output,
                     qint64 total, double cost);
    QJsonObject stats(qint64 now, const QJsonObject& options = {},
                      const QHash<QString, QString>& legacy = {}) const;
    QJsonObject usage(int days, qint64 now) const;
    bool prune(const QJsonObject& preferences, qint64 now);
    qint64 nextExpiry(const QJsonObject& preferences) const;
    QJsonArray page(const QString& search = {}, int offset = 0, int limit = 50,
                    const QJsonObject& options = {}) const;
    QJsonObject get(const QString& id) const;
    QJsonObject timing(const QString& id) const;
    QJsonArray lastLevels() const;
    QString lastText() const;

  private:
    friend class KolbooStore;
    bool applyPrivacy(const QString& id);
    bool removeAudio(const QString& id);
    bool exec(const QString& sql, const QVariantList& bindings = {});
    QString root_;
    QSqlDatabase db_;
};
} // namespace kol
