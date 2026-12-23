#include "history.h"
#include "audio/wave.h"
#include "kolboo_store.h"
#include "library_filter.h"
#include "settings.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QSqlError>
#include <array>
#include <QDir>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QSqlRecord>

namespace kol {
namespace {
bool bind(QSqlQuery& query, const QString& sql, const QVariantList& args) {
    if (!query.prepare(sql))
        return false;
    for (const auto& arg : args)
        query.addBindValue(arg);
    return query.exec();
}
QJsonObject unpack(const QSqlQuery& query) {
    QJsonObject row;
    const auto fields = query.record();
    for (int i = 0; i < fields.count(); ++i) {
        const auto key = fields.fieldName(i);
        if (key == "request")
            row[key] = QJsonDocument::fromJson(query.value(i).toByteArray()).object();
        else
            row[key] =
                query.isNull(i) ? QJsonValue(QJsonValue::Null) : QJsonValue::fromVariant(query.value(i));
    }
    return row;
}
QString nonNull(const QString& value) {
    return value.isNull() ? QString("") : value;
}
} // namespace
History::History(QString root) : root_(std::move(root)) {
}
History::~History() {
    if (!db_.isValid())
        return;
    auto connection = db_.connectionName();
    db_.close();
    db_ = QSqlDatabase{};
    QSqlDatabase::removeDatabase(connection);
}
bool History::exec(const QString& sql, const QVariantList& args) {
    QSqlQuery query(db_);
    if (!bind(query, sql, args))
        return false;
    return !sql.startsWith("UPDATE ") || query.numRowsAffected() == 1;
}
bool History::openReadOnly(const QJsonObject& prefs, qint64 now) {
    const auto path = root_ + "/dictations.sqlite3";
    if (db_.isValid() || QFileInfo(path).isSymLink() || !QFileInfo(path).isFile())
        return false;
    db_ = QSqlDatabase::addDatabase("QSQLITE", "kol-" + newId());
    db_.setDatabaseName(path);
    db_.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=1000");
    if (!db_.open() || !exec("PRAGMA trusted_schema=OFF"))
        return false;
    const auto text = prefs["textDays"].toInt(), audio = prefs["audioDays"].toInt();
    if (text <= 0 && audio <= 0)
        return true;
    // Apply the resident's retention rules to every offline read, including
    // search and previews, without changing the database on disk.
    const auto cutoff = [now](int days) { return days > 0 ? now - 86400000LL * days : 0LL; };
    return exec(QStringLiteral(R"(CREATE TEMP VIEW dictations AS
        SELECT id,created,status,provider,model,bytes,error,hasText AS keepText,hasAudio AS keepAudio,
               CASE WHEN hasText THEN request ELSE '{}' END AS request,
               CASE WHEN hasText THEN raw END AS raw,CASE WHEN hasText THEN cleaned END AS cleaned,
               CASE WHEN hasText THEN edited END AS edited
        FROM (SELECT *,keepText AND (status!='completed' OR created>=%1) AS hasText,
                       keepAudio AND (status!='completed' OR created>=%2) AS hasAudio
              FROM main.dictations)
        WHERE status!='completed' OR hasText OR hasAudio)")
                    .arg(cutoff(text))
                    .arg(cutoff(audio)));
}
bool History::open() {
    const auto path = root_ + "/dictations.sqlite3";
    if (db_.isValid() || !privateDirectory(root_) || !privateDirectory(root_ + "/audio") ||
        QFileInfo(path).isSymLink())
        return false;
    db_ = QSqlDatabase::addDatabase("QSQLITE", "kol-" + newId());
    db_.setDatabaseName(path);
    db_.setConnectOptions("QSQLITE_BUSY_TIMEOUT=1500");
    if (!db_.open() || !exec("PRAGMA foreign_keys=ON") || !exec("PRAGMA journal_mode=WAL") ||
        !exec("PRAGMA secure_delete=ON") || !exec("PRAGMA trusted_schema=OFF"))
        return false;
    QSqlQuery version(db_);
    if (!version.exec("PRAGMA user_version") || !version.next() || version.value(0).toInt() > 1)
        return false;
    version.finish();
    return db_.transaction() && exec(R"(CREATE TABLE IF NOT EXISTS dictations(
        id TEXT PRIMARY KEY, created INTEGER NOT NULL, status TEXT NOT NULL,
        request BLOB NOT NULL, provider TEXT NOT NULL, model TEXT NOT NULL,
        keepText INTEGER NOT NULL, keepAudio INTEGER NOT NULL,
        bytes INTEGER NOT NULL DEFAULT 0, raw TEXT, cleaned TEXT, edited TEXT,
        error TEXT NOT NULL DEFAULT ''
    ))") && exec(R"(CREATE TABLE IF NOT EXISTS parts(
        id TEXT NOT NULL REFERENCES dictations(id) ON DELETE CASCADE,
        part INTEGER NOT NULL, text TEXT NOT NULL, PRIMARY KEY(id,part)
    ))") && exec("CREATE INDEX IF NOT EXISTS recent ON dictations(created DESC,id DESC)") &&
           exec("CREATE INDEX IF NOT EXISTS pending_recovery ON dictations(id,status,keepText) "
                "WHERE status NOT IN ('failed','interrupted','completed') OR NOT keepAudio "
                "OR (NOT keepText AND bytes=0)") &&
           exec("CREATE INDEX IF NOT EXISTS text_expiry ON dictations(created) "
                "WHERE status='completed' AND keepText") &&
           exec("CREATE INDEX IF NOT EXISTS audio_expiry ON dictations(created) "
                "WHERE status='completed' AND keepAudio") &&
           exec("CREATE TABLE IF NOT EXISTS microphones(device BLOB PRIMARY KEY, uses INTEGER NOT "
                "NULL)") &&
           exec("CREATE TABLE IF NOT EXISTS kolboo_entries(id TEXT PRIMARY KEY REFERENCES "
                "dictations(id) ON DELETE CASCADE, source TEXT, seconds REAL, mode TEXT)") &&
           exec("CREATE INDEX IF NOT EXISTS kolboo_audio ON kolboo_entries(source)") &&
           exec("CREATE TABLE IF NOT EXISTS kolboo_moves(source TEXT PRIMARY KEY, folder TEXT NOT NULL,"
                "name TEXT NOT NULL, pending INTEGER NOT NULL DEFAULT 1, signature BLOB NOT NULL, size "
                "INTEGER NOT NULL)") &&
           exec("PRAGMA user_version=1") && db_.commit();
}
// Keep counts independent of history retention and avoid storing hardware IDs.
bool History::countMicrophone(const QString& id) {
    return !id.isEmpty() && exec("INSERT INTO microphones(device,uses) VALUES(?,1) "
                                 "ON CONFLICT(device) DO UPDATE SET uses=uses+1",
                                 {QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256)});
}
QJsonArray History::withUsage(QJsonArray devices) const {
    QSqlQuery query(db_);
    for (qsizetype i = 0; i < devices.size(); ++i) {
        auto row = devices.at(i).toObject();
        const auto digest =
            QCryptographicHash::hash(row["id"].toString().toUtf8(), QCryptographicHash::Sha256);
        row["uses"] = bind(query, "SELECT uses FROM microphones WHERE device=?", {digest}) && query.next()
                          ? query.value(0).toLongLong()
                          : 0LL;
        devices[i] = row;
    }
    return devices;
}
QString History::audioPath(const QString& id) const {
    return validId(id) ? root_ + "/audio/" + id + ".wav" : QString();
}
static QByteArray storedRequest(QJsonObject stored) {
    if (!stored["keepText"].toBool()) {
        stored.remove("hint");
        stored.remove("cleanupPrompt");
    }
    return QJsonDocument(stored).toJson(QJsonDocument::Compact);
}
bool History::start(const QString& id, const QJsonObject& snapshot, qint64 timestamp) {
    if (!validId(id))
        return false;
    return exec("INSERT INTO dictations(id,created,status,request,provider,model,keepText,keepAudio) "
                "VALUES(?,?,'capturing',?,?,?,?,?)",
                {id, timestamp, storedRequest(snapshot),
                 snapshot["provider"].toString(), snapshot["model"].toString(),
                 snapshot["keepText"].toBool(), snapshot["keepAudio"].toBool()});
}
bool History::beginTranscription(const QString& id, qint64 bytes, const QJsonObject& snapshot) {
    // Commit the actual route and stage together. Recovery must never resume a
    // file upload using the provider that was selected before the user moved.
    return bytes > 0 && exec("UPDATE dictations SET status='transcribing',bytes=?,request=?,provider=?,model=? "
                             "WHERE id=? AND status='capturing' AND keepText=? AND keepAudio=?",
                             {bytes, storedRequest(snapshot), snapshot["provider"].toString(),
                              snapshot["model"].toString(), id, snapshot["keepText"].toBool(),
                              snapshot["keepAudio"].toBool()});
}
bool History::transition(const QString& id, const QString& status, qint64 bytes, const QString& error) {
    if (!QStringList{"transcribing", "cleaning", "failed", "interrupted"}.contains(status) || bytes < 0)
        return false;
    if (!exec("UPDATE dictations SET status=?,bytes=?,error=? WHERE id=? AND status IN "
              "('capturing','transcribing','cleaning')",
              {status, bytes, nonNull(error), id}))
        return false;
    return (status != "failed" && status != "interrupted") || applyPrivacy(id);
}
bool History::checkpoint(const QString& id, int part, const QString& text) {
    if (part < 0 || text.trimmed().isEmpty())
        return false;
    QSqlQuery query(db_);
    return bind(query, R"(INSERT INTO parts(id,part,text)
        SELECT id,?,? FROM dictations WHERE id=? AND status='transcribing' AND keepText
        AND (SELECT count(*) FROM parts WHERE id=?)=?)",
                {part, text, id, id, part}) &&
           query.numRowsAffected() == 1;
}
QStringList History::parts(const QString& id) const {
    QSqlQuery query(db_);
    QStringList result;
    if (bind(query, "SELECT text FROM parts WHERE id=? ORDER BY part", {id}))
        while (query.next())
            result.append(query.value(0).toString());
    return result;
}
bool History::setRaw(const QString& id, const QString& text) {
    return !text.isEmpty() && exec("UPDATE dictations SET raw=CASE WHEN keepText THEN ? END WHERE id=? "
                                   "AND status='transcribing'",
                                   {text, id});
}
bool History::finish(const QString& id, const QString& cleaned, const QString& error) {
    if (!db_.transaction())
        return false;
    if (!exec(
            R"(UPDATE dictations SET status='completed',error=?,cleaned=CASE WHEN keepText THEN nullif(?,'') END
        WHERE id=? AND status IN ('transcribing','cleaning') AND (raw IS NOT NULL OR NOT keepText))",
            {nonNull(error), cleaned, id}) ||
        !exec("DELETE FROM parts WHERE id=?", {id}) || !db_.commit()) {
        db_.rollback();
        return false;
    }
    return applyPrivacy(id);
}
bool History::edit(const QString& id, const QString& text) {
    if (text.size() > 4 * 1024 * 1024)
        return false;
    return exec("UPDATE dictations SET edited=? WHERE id=? AND keepText AND status='completed'",
                {text, id});
}
bool History::retry(const QString& id, const QJsonObject& request) {
    if (audioBytes(audioPath(id)) <= 0)
        return false;
    return exec("UPDATE dictations SET status='transcribing',error='',request=? WHERE id=? AND status IN "
                "('failed','interrupted') AND keepText AND keepAudio",
                {QJsonDocument(request).toJson(QJsonDocument::Compact), id});
}
bool History::removeAudio(const QString& id) {
    if (!validId(id))
        return false;
    const auto path = audioPath(id);
    return (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink()) || QFile::remove(path);
}
bool History::erase(const QString& id) {
    if (!validId(id))
        return false;
    return exec("UPDATE dictations SET status='deleting' WHERE id=?", {id}) &&
           KolbooStore(*this).forgetLast(id) && removeAudio(id) &&
           exec("DELETE FROM dictations WHERE id=?", {id});
}
bool History::applyPrivacy(const QString& id) {
    QSqlQuery query(db_);
    if (!bind(query, "SELECT keepAudio,keepText,bytes FROM dictations WHERE id=?", {id}) || !query.next())
        return false;
    const bool audio = query.value(0).toBool() && query.value(2).toLongLong() > 0;
    const bool text = query.value(1).toBool();
    query.finish();
    if (!text && !audio)
        return erase(id);
    return audio || (KolbooStore(*this).forgetLast(id) && removeAudio(id));
}
bool History::recover() {
    QSqlQuery query(db_);
    if (!query.exec(
            "SELECT id,status,keepText FROM dictations WHERE status NOT IN "
            "('failed','interrupted','completed') OR NOT keepAudio OR (NOT keepText AND bytes=0)"))
        return false;
    // A crash can leave audio behind after keepAudio was cleared. Check actual
    // files and moved originals once, instead of stat + SQL for every old text.
    QList<QPair<QString, QString>> rows;
    bool scanned = false;
    QSet<QString> audio;
    while (query.next()) {
        const auto id = query.value(0).toString(), status = query.value(1).toString();
        if (query.value(2).toBool() &&
            (status == "completed" || status == "interrupted" || status == "failed")) {
            if (!scanned) {
                const QDir directory(root_ + "/audio");
                if (!directory.isReadable())
                    return false;
                for (const auto& file : directory.entryList(
                         {"*.wav"}, QDir::Files | QDir::System | QDir::Hidden, QDir::NoSort))
                    audio.insert(file.chopped(4));
                QSqlQuery originals(db_);
                if (!originals.exec(
                        "SELECT e.id FROM kolboo_moves m JOIN kolboo_entries e ON e.source=m.source"))
                    return false;
                while (originals.next())
                    audio.insert(originals.value(0).toString());
                scanned = true;
            }
            if (!audio.contains(id))
                continue;
        }
        rows.append({id, status});
    }
    query.finish();
    for (const auto& [id, status] : rows) {
        if (!validId(id))
            return false;
        if (status == "deleting" || status == "importing") {
            if (!erase(id))
                return false;
            continue;
        }
        if (status == "completed" || status == "interrupted" || status == "failed") {
            if (!applyPrivacy(id))
                return false;
            continue;
        }
        const auto path = audioPath(id);
        if (status == "capturing")
            repairWave(path);
        const auto n = audioBytes(path);
        if (!transition(id, "interrupted", qMax<qint64>(0, n),
                        n > 0 ? "Interrupted. Review the audio before retrying. A previous request may "
                                "have been charged."
                              : "Interrupted. No usable audio was found."))
            return false;
    }
    return true;
}
QJsonObject History::stats(qint64 now) const {
    // Return calendar buckets only. The reader's retention view excludes expired text.
    const auto first = QDateTime::fromMSecsSinceEpoch(now).date().addDays(-89);
    struct Day {
        int count = 0;
        qint64 words = 0;
        double seconds = 0;
    };
    std::array<Day, 90> days{};
    QSqlQuery query(db_);
    query.setForwardOnly(true);
    if (!bind(query, R"(SELECT d.created,coalesce(d.edited,d.cleaned,d.raw,''),d.bytes,e.seconds
        FROM dictations d LEFT JOIN kolboo_entries e ON d.id=e.id
        WHERE d.status='completed' AND d.keepText AND d.created BETWEEN ? AND ?)",
              {first.startOfDay().toMSecsSinceEpoch(), now}))
        return {};
    while (query.next()) {
        const auto index = first.daysTo(QDateTime::fromMSecsSinceEpoch(query.value(0).toLongLong()).date());
        if (index < 0 || index >= 90)
            continue;
        auto& day = days[index];
        ++day.count;
        day.words += wordCount(query.value(1).toString());
        const auto bytes = query.value(2).toLongLong();
        day.seconds += bytes > 0 ? double(bytes) / BytesPerSecond : query.value(3).toDouble();
    }
    if (query.lastError().isValid())
        return {};
    QJsonArray series;
    for (int i = 0; i < 90; ++i) {
        const auto& day = days[i];
        series.append(QJsonObject{{"date", first.addDays(i).toString(Qt::ISODate)},
                                  {"count", day.count}, {"words", day.words}, {"seconds", day.seconds}});
    }
    return {{"days", series}};
}

QJsonObject History::usage(int days, qint64 now) const {
    QSqlQuery query(db_);
    const auto cutoff = days > 0 ? now - 86400000LL * days : 0;
    if (!bind(query, R"(SELECT sum(CASE WHEN keepAudio THEN bytes ELSE 0 END),
        sum(status='completed' AND keepAudio AND created<?),
        sum(status='completed' AND keepText AND created<?) FROM dictations)",
              {cutoff, cutoff}) ||
        !query.next())
        return {};
    QJsonObject result{{"bytes", query.value(0).toLongLong()},
                       {"audioDays", query.value(1).toInt()},
                       {"textDays", query.value(2).toInt()}};
    if (days > 0 &&
        bind(query, R"(SELECT count(*) FROM kolboo_moves m WHERE NOT EXISTS(
            SELECT 1 FROM kolboo_entries e JOIN dictations d ON e.id=d.id WHERE e.source=m.source
            AND d.keepAudio AND (d.status!='completed' OR d.created>=?)))",
             {cutoff}) &&
        query.next())
        result["expiringOriginals"] = query.value(0).toInt();
    return result;
}
qint64 History::nextExpiry(const QJsonObject& prefs) const {
    const auto text = prefs["textDays"].toInt(), audio = prefs["audioDays"].toInt();
    if (text <= 0 && audio <= 0)
        return 0;
    QSqlQuery query(db_);
    if (!query.exec("SELECT (SELECT min(created) FROM dictations WHERE status='completed' AND keepText),"
                    "(SELECT min(created) FROM dictations WHERE status='completed' AND keepAudio)") ||
        !query.next())
        return 0;
    qint64 next = 0;
    for (int i = 0; i < 2; ++i) {
        const int days = i == 0 ? text : audio;
        if (days <= 0 || query.isNull(i))
            continue;
        const qint64 expiry = query.value(i).toLongLong() + 86400000LL * days + 1;
        if (!next || expiry < next)
            next = expiry;
    }
    return next;
}
bool History::prune(const QJsonObject& prefs, qint64 now) {
    const auto text = prefs["textDays"].toInt();
    const auto audio = prefs["audioDays"].toInt();
    if (text <= 0 && audio <= 0)
        return true;
    constexpr qint64 day = 86400000;
    const qint64 textBefore = text > 0 ? now - text * day : 0;
    const qint64 audioBefore = audio > 0 ? now - audio * day : 0;
    if (!db_.transaction())
        return false;
    QSqlQuery query(db_);
    // Commit the loss of visibility before unlinking audio. Recovery can finish
    // interrupted deletions using the flags. Keep fsync cost per batch.
    const auto fail = [&] {
        db_.rollback();
        return false;
    };
    if (!bind(query, R"(SELECT id FROM dictations WHERE status='completed' AND keepAudio AND created<?
            UNION SELECT id FROM dictations WHERE status='completed' AND keepText AND created<?
                AND (NOT keepAudio OR bytes=0))",
              {audioBefore, textBefore}))
        return fail();
    QStringList cleanup;
    while (query.next())
        cleanup.append(query.value(0).toString());
    query.finish();
    if ((text > 0 && !bind(query,
                           "UPDATE dictations SET keepText=0,raw=NULL,cleaned=NULL,edited=NULL,"
                           "request='{}' WHERE status='completed' AND keepText AND created<?",
                           {textBefore})) ||
        (audio > 0 &&
         !bind(query,
               "UPDATE dictations SET keepAudio=0 WHERE status='completed' AND keepAudio AND created<?",
               {audioBefore})) ||
        !db_.commit())
        return fail();
    if (cleanup.isEmpty())
        return true;
    if (!db_.transaction())
        return false;
    if (!query.exec("SELECT EXISTS(SELECT 1 FROM kolboo_moves)") || !query.next())
        return fail();
    const auto moved = query.value(0).toBool();
    query.finish();
    KolbooStore store(*this);
    for (const auto& id : cleanup)
        if ((moved && !store.forgetLast(id)) || !removeAudio(id))
            return fail();
    return (query.exec("DELETE FROM dictations WHERE status='completed' AND NOT keepText "
                       "AND (NOT keepAudio OR bytes=0)") &&
            db_.commit()) ||
           fail();
}
QJsonArray History::page(const QString& search, int offset, int limit, const QJsonObject& options) const {
    QSqlQuery query(db_);
    QJsonArray result;
    const auto term = search.left(256).trimmed().normalized(QString::NormalizationForm_C);
    // SQLite lower() only folds ASCII. Stream candidates, stop at a full page
    // and never put the full searchable text into the result packet.
    query.setForwardOnly(true);
    const auto before = options["before"].toObject();
    const auto filters = options["filters"].toObject();
    const bool feed = options["feed"].toBool() || !filters.isEmpty();
    QString columns;
    if (!term.isEmpty())
        columns = QStringLiteral(",coalesce(raw,'')||' '||coalesce(cleaned,'')||' '||"
                                 "coalesce(edited,'')||' '||model||' '||provider AS content");
    if (feed) {
        columns += ",coalesce(edited,cleaned,raw,'') AS transcript,request";
        if (db_.tables().contains("kolboo_entries"))
            columns += ",(SELECT seconds FROM kolboo_entries WHERE id=dictations.id) AS sourceSeconds,"
                       "(SELECT mode FROM kolboo_entries WHERE id=dictations.id) AS importedMode";
    }
    QString where;
    QVariantList args;
    if (!before.isEmpty()) {
        where += " AND (created,id)<(?,?)";
        args << before["started"].toInteger() << before["id"].toString();
    }
    if (filters.contains("from")) {
        where += " AND created>=?";
        args << filters["from"].toInteger();
    }
    if (filters.contains("until")) {
        where += " AND created<?";
        args << filters["until"].toInteger();
    }
    if (!filters["status"].toString().isEmpty()) {
        where += " AND status=?";
        args << filters["status"].toString();
    }
    for (const auto& [name, comparison] :
         std::initializer_list<std::pair<QString, QString>>{{"bytesMin", ">="}, {"bytesMax", "<="}}) {
        if (filters[name].isDouble()) {
            where += " AND bytes" + comparison + "?";
            args << filters[name].toDouble();
        }
    }
    auto metadataFilters = filters;
    const auto hasAudio = metadataFilters.take("hasAudio");
    if (!bind(query,
              R"(SELECT id,created,status,model,provider,bytes,error,keepAudio,keepText,
        substr(coalesce(edited,cleaned,raw,''),1,260) AS preview)" +
                  columns + " FROM dictations WHERE status NOT IN ('deleting','importing')" + where +
                  " ORDER BY created DESC,id DESC",
              args))
        return {};
    while (result.size() < qBound(1, limit, 100) && query.next()) {
        if (!term.isEmpty() && !query.value("content")
                                    .toString()
                                    .normalized(QString::NormalizationForm_C)
                                    .contains(term, Qt::CaseInsensitive))
            continue;
        if (filters.isEmpty() && offset > 0) {
            --offset;
            continue;
        }
        auto row = unpack(query);
        row.remove("content");
        if (feed) {
            row["started"] = row.value("created");
            const auto bytes = row["bytes"].toInteger();
            const auto request = row.take("request").toObject();
            const auto text = row.take("transcript").toString();
            if (row["keepText"].toInt()) {
                row["words"] = wordCount(text);
                row["app"] = request["matchedApp"];
                row["profile"] = request["activeProfile"].toString("global");
            }
            const auto duration = row.take("sourceSeconds").toDouble();
            if (bytes > 0)
                row["seconds"] = double(bytes) / BytesPerSecond;
            else if (duration > 0)
                row["seconds"] = duration;
            row["imported"] = row["importedMode"].isString();
            if (!matchesLibrary(row, metadataFilters))
                continue;
            row["hasAudio"] =
                row["keepAudio"].toInt() && bytes > 0 && audioBytes(audioPath(row["id"].toString())) > 0;
            if (hasAudio.isBool() && row["hasAudio"] != hasAudio)
                continue;
            if (offset > 0) {
                --offset;
                continue;
            }
        }
        result.append(row);
    }
    return result;
}
QJsonObject History::get(const QString& id) const {
    QSqlQuery query(db_);
    if (!validId(id) ||
        !bind(query,
              "SELECT *,coalesce(edited,cleaned,raw,'') AS text FROM dictations WHERE id=? AND status "
              "NOT IN ('deleting','importing')",
              {id}) ||
        !query.next())
        return {};
    auto row = unpack(query);
    row["hasAudio"] = row["keepAudio"].toInt() && audioBytes(audioPath(id)) > 0;
    query.finish();
    if (bind(query,
             "SELECT mode,seconds,EXISTS(SELECT 1 FROM kolboo_moves m WHERE m.source=e.source) "
             "FROM kolboo_entries e WHERE id=?",
             {id}) &&
        query.next()) {
        row["importedMode"] = query.value(0).toString();
        row["importedSeconds"] = query.value(1).toDouble();
        row["moved"] = row["keepAudio"].toInt() && query.value(2).toBool();
    }
    return row;
}
QJsonArray History::lastLevels() const {
    QSqlQuery query(db_);
    if (!query.exec("SELECT id FROM dictations WHERE status='completed' AND keepAudio "
                    "ORDER BY created DESC,id DESC LIMIT 32"))
        return {};
    while (query.next()) {
        const auto id = query.value(0).toString();
        if (!validId(id))
            continue;
        const auto wav = wavePart(audioPath(id), 0, BytesPerSecond * 12);
        if (wav.size() <= WaveHeaderSize)
            continue;
        const auto pcm = QByteArrayView(wav).sliced(WaveHeaderSize);
        const auto peaks = waveform(pcm, qMax(1, int(pcm.size() * 84 / BytesPerSecond)));
        QJsonArray result;
        for (const auto value : peaks)
            result.append(qRound(255 * value));
        return result;
    }
    return {};
}
QString History::lastText() const {
    QSqlQuery query(db_);
    if (!query.exec(R"(SELECT coalesce(edited,cleaned,raw) AS result FROM dictations
        WHERE status='completed' AND keepText AND length(trim(result))>0 ORDER BY created DESC,id DESC LIMIT 1)") ||
        !query.next())
        return {};
    return query.value(0).toString();
}
} // namespace kol
