#pragma once
#include "audio/wave_import.h"
#include "history.h"
#include <QHash>
#include <QSqlQuery>

namespace kol {
// The journal is private to the data directory. Only opaque IDs and counts
// leave the importer, never arbitrary restore targets supplied by a window.
class KolbooStore {
  public:
    explicit KolbooStore(History& history) : history_(history) {}
    struct Seen {
        bool text = false, audio = false;
        QString source;
        bool needsOrigin = false;
    };
    bool load(QHash<QString, Seen>& seen, QSet<QString>& moved) const;
    bool reserve(const QList<QJsonObject>& audio);
    void abandon(const QList<QJsonObject>& audio, const QStringList& written);
    bool commit(const QList<QJsonObject>& rows);
    static bool stageAudio(const QString& input, const WaveSource& format, const QString& dest, bool move,
                           const std::function<bool()>& cancelled);
    bool move(const QList<QJsonObject>& rows, int& moved, const std::function<bool()>& cancelled);
    QJsonObject moved() const;
    QString restore(QJsonObject& report, const std::function<bool()>& cancelled,
                    const std::function<void(int, int, QString)>& progress = {});
    bool forgetLast(const QString& id);
    static QString sourceId(const QString& folder, const QString& name);
    static QByteArray signature(const QString& path, const std::function<bool()>& cancelled);
    static bool validName(const QString& name);
    static bool safeChild(const QFileInfo& dir, const QFileInfo& file);

  private:
    QString archivePath(const QString& source) const;
    bool put(const QJsonObject& row, QSqlQuery& upsert, QSqlQuery& origin);
    History& history_;
};
} // namespace kol
