#include "history.h"
#include "audio/compressed.h"
#include "audio/wave.h"
#include "kolboo_store.h"
#include "library_filter.h"
#include "settings.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QTimeZone>
#include <QSqlError>
#include <algorithm>
#include <QMap>
#include <QSet>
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
    // An offline CLI may read an older library before the resident migrates it.
    if (!db_.tables().contains("archived_dictations") &&
        !exec("CREATE TEMP TABLE archived_dictations(id TEXT PRIMARY KEY)"))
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
    ))") && exec(R"(CREATE TABLE IF NOT EXISTS archived_dictations(
        id TEXT PRIMARY KEY REFERENCES dictations(id) ON DELETE CASCADE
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
           exec(R"(CREATE TABLE IF NOT EXISTS model_usage(
               id TEXT NOT NULL REFERENCES dictations(id) ON DELETE CASCADE,
               cleanup INTEGER NOT NULL, model TEXT NOT NULL, input INTEGER, output INTEGER,
               total INTEGER, usd REAL))") &&
           exec("CREATE INDEX IF NOT EXISTS usage_by_dictation ON model_usage(id)") &&
           exec(R"(CREATE TRIGGER IF NOT EXISTS expire_model_usage AFTER UPDATE OF keepText ON dictations
               WHEN NEW.keepText=0 BEGIN DELETE FROM model_usage WHERE id=NEW.id; END)") &&
           exec(R"(CREATE TABLE IF NOT EXISTS dictation_latency(
               id TEXT PRIMARY KEY REFERENCES dictations(id) ON DELETE CASCADE, trace TEXT NOT NULL))") &&
           exec(R"(CREATE TRIGGER IF NOT EXISTS expire_latency AFTER UPDATE OF keepText ON dictations
               WHEN NEW.keepText=0 BEGIN DELETE FROM dictation_latency WHERE id=NEW.id; END)") &&
           exec(R"(CREATE TABLE IF NOT EXISTS outcomes(
               id TEXT PRIMARY KEY, created INTEGER NOT NULL, data TEXT NOT NULL,
               installation TEXT NOT NULL DEFAULT '', dirty INTEGER NOT NULL DEFAULT 0))") &&
           exec("CREATE INDEX IF NOT EXISTS outcome_dates ON outcomes(created)") &&
           exec("CREATE INDEX IF NOT EXISTS outcome_pending ON outcomes(installation,dirty,created)") &&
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
    return validId(id) ? savedAudioPath(root_ + "/audio/" + id + ".wav") : QString();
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
bool History::beginTranscription(const QString& id, qint64 bytes, const QJsonObject& snapshot, bool reroute) {
    // Commit the actual route and stage together. Recovery must never resume a
    // file upload using the provider that was selected before the user moved.
    return bytes > 0 && exec("UPDATE dictations SET status='transcribing',bytes=?,request=?,provider=?,model=? "
                             "WHERE id=? AND status=? AND keepText=? AND keepAudio=?",
                             {bytes, storedRequest(snapshot), snapshot["provider"].toString(),
                              snapshot["model"].toString(), id,
                              reroute ? "transcribing" : "capturing", snapshot["keepText"].toBool(),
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
bool History::transcribeAudioOnly(const QString& id, qint64 bytes, const QJsonObject& snapshot) {
    // Only promote a saved cancellation. Never overwrite an existing or expired transcript.
    return bytes > 0 && snapshot["keepText"].toBool() && snapshot["keepAudio"].toBool() &&
           exec(R"(UPDATE dictations SET status='transcribing',keepText=1,error='',request=?,provider=?,model=?
                   WHERE id=? AND bytes=? AND status='completed' AND keepAudio AND NOT keepText
                   AND provider='' AND model='' AND raw IS NULL AND cleaned IS NULL AND edited IS NULL)",
                {storedRequest(snapshot), snapshot["provider"].toString(), snapshot["model"].toString(),
                 id, bytes});
}
bool History::finishAudioOnly(const QString& id, qint64 bytes) {
    // Use normal completed-audio retention without recording a transcript,
    // provider attribution, or the abandoned request's hints and prompts.
    return bytes > 0 && exec(R"(UPDATE dictations SET status='completed',bytes=?,keepText=0,
        request=CAST('{}' AS BLOB),provider='',model='' WHERE id=? AND status='capturing' AND keepAudio)",
        {bytes, id});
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
    const auto wav = root_ + "/audio/" + id + ".wav";
    bool ok = true;
    for (const auto& path : {wav, opusPath(wav)})
        if ((QFileInfo::exists(path) || QFileInfo(path).isSymLink()) && !QFile::remove(path))
            ok = false;
    return ok;
}
bool History::setArchived(const QString& id, bool archived) {
    if (!validId(id)) return false;
    QSqlQuery query(db_);
    const auto sql = archived
        ? "INSERT OR IGNORE INTO archived_dictations SELECT id FROM dictations WHERE id=? "
          "AND status IN ('completed','failed','interrupted')"
        : "DELETE FROM archived_dictations WHERE id=?";
    return bind(query, sql, {id}) && query.numRowsAffected() == 1;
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
    // Crashes during compression can only leave an unpublished temporary
    // file. The single resident owns this directory during recovery.
    const QDir audioDir(root_ + "/audio");
    for (const auto& temp : audioDir.entryList({"*.wav.packing-??????"}, QDir::Files | QDir::Hidden))
        if (validId(temp.section('.', 0, 0)) && !QFile::remove(audioDir.filePath(temp))) return false;
    // A recording left in progress at shutdown has no verified final outcome.
    QSqlQuery recoverOutcomes(db_);
    if (!recoverOutcomes.exec(R"(UPDATE outcomes SET data=json_set(data,'$.finished',json('true'),'$.interrupted',json('true'))
        WHERE json_extract(data,'$.finished')=0)"))
        return false;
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
                         {"*.wav", "*.opus"}, QDir::Files | QDir::System | QDir::Hidden, QDir::NoSort))
                    audio.insert(QFileInfo(file).completeBaseName());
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
void History::recordUsage(const QString& id, bool cleanup, const QString& model, qint64 input, qint64 output,
                          qint64 total, double cost) {
    // A statistics write must never interrupt transcription or delivery.
    exec(R"(INSERT INTO model_usage(id,cleanup,model,input,output,total,usd)
        SELECT id,?,?,nullif(?,-1),nullif(?,-1),nullif(?,-1),nullif(?,-1)
        FROM dictations WHERE id=? AND keepText)", {cleanup, nonNull(model), input, output, total, cost, id});
}

void History::recordDeferredRestore(const QString& id, double elapsedMs) {
    exec("UPDATE dictation_latency SET trace=json_set(trace,'$.deferredMs',?) WHERE id=?",
         {elapsedMs, id});
}

bool History::recordLatency(const QString& id, const QJsonObject& trace) {
    return exec(R"(INSERT OR IGNORE INTO dictation_latency(id,trace)
        SELECT id,? FROM dictations WHERE id=? AND keepText)",
                {QString::fromUtf8(QJsonDocument(trace).toJson(QJsonDocument::Compact)), id});
}

namespace {
// Retain individual observations until after filtering. Percentiles of daily
// percentiles give quiet days disproportionate weight.
struct Latency {
    QMap<QString, QList<double>> samples;
    QStringList order;
    int count = 0, retries = 0;
    bool racedSpeech = false, racedCleanup = false;
    void add(const QJsonObject& trace) {
        if (trace["version"] != 1)
            return;
        ++count;
        retries += trace.contains("retryStart");
        auto interval = [this](const QString& label, QJsonValue start, QJsonValue end) {
            if (!order.contains(label))
                order.append(label);
            if (start.isDouble() && end.isDouble() && end.toDouble() >= start.toDouble())
                samples[label].append(end.toDouble() - start.toDouble());
        };
        const auto stop = trace["stop"];
        interval("Stop to paste dispatch", stop, trace["dispatch"]);
        interval("Stop to delivery complete", stop, trace["delivered"]);
        interval("Stop to copy", stop, trace["copied"]);
        interval("Stop to text ready", stop, trace["ready"]);
        interval("Stop to transcript", stop, trace["transcript"]);
        interval("Transcription", trace["captured"], trace["transcript"]);
        // Compare the wait for the entire batch including retries and chunking.
        // Streaming starts during capture, so keep it out of this comparison.
        if (!trace.contains("liveStart")) {
            const bool pair = trace["raceSpeech"].toBool();
            racedSpeech |= pair;
            interval(pair ? "Speech · parallel" : "Speech · single", trace["captured"], trace["transcript"]);
        }
        interval("Cleanup and text processing", trace["transcript"], trace["ready"]);
        interval("After paste", trace["dispatch"], trace["delivered"]);
        const auto mic = trace["mic"].toObject();
        interval("Start to first audio", 0, mic["buffer"]);
        interval("Start to paste dispatch", 0, trace["dispatch"]);
        interval("Capture dispatch", 0, mic["dispatch"]);
        interval("Device discovery", mic["dispatch"], mic["discovery"]);
        interval("Open input", mic["discovery"], mic["opened"]);
        interval("Wait for audio", mic["opened"], mic["buffer"]);
        interval("First audio write", mic["buffer"], mic["saved"]);
        interval("Check destination", trace["targetStart"], trace["targetEnd"]);
        interval("Save transcript", trace["transcript"], trace["saved"]);
        interval("Finalize text and history", trace["finalize"], trace["ready"]);
        interval("Finish recording", stop, trace["captured"]);
        interval("Live connection", trace["liveOpen"], trace["liveConnected"]);
        interval("Live commit to acknowledgement", trace["liveCommit"], trace["liveAck"]);
        interval("Live commit to transcript", trace["liveCommit"], trace["transcript"]);
        interval("Automatic retry delay", trace["retry"], trace["retryStart"]);
        interval("Delivery queue", trace["ready"], trace["insert"]);
        interval("Prepare clipboard", trace["insert"], trace["clipboard"]);
        interval("Insertion to dispatch", trace["insert"], trace["dispatch"]);
        interval("Dispatch to target read check", trace["dispatch"], trace["targetRead"]);
        interval("Dispatch to verified text", trace["dispatch"], trace["verified"]);
        interval("Deferred clipboard wait and restore", 0, trace["deferredMs"]);
        interval("Request clipboard restoration", trace["restore"], trace["restoreSent"]);
        interval("Restore clipboard", trace["restore"], trace["restored"]);
        interval("Dispatch to paste callback", trace["dispatch"], trace["settled"]);
        for (const auto& item : trace["calls"].toArray()) {
            const auto call = item.toObject();
            if (call.contains("cancelled"))
                continue;
            if (call["cleanup"].toBool() && call["ok"].toBool()) {
                const bool pair = trace["raceCleanup"].toBool();
                racedCleanup |= pair;
                interval(pair ? "Cleanup · parallel" : "Cleanup · single", call["start"], call["end"]);
            }
            const QString prefix = call["cleanup"].toBool() ? "Cleanup · " : "Speech · ";
            interval(prefix + "request total", call["start"], call["end"]);
            interval(prefix + "prepare audio", call["start"], call["audio"]);
            interval(prefix + "credentials", call["wallet"], call["credential"]);
            interval(prefix + "prepare request", call["credential"], call["post"]);
            interval(prefix + "connection through TLS", call["connect"], call["tls"]);
            interval(prefix + "post to request sent", call["post"], call["sent"]);
            interval(prefix + "post to upload complete", call["post"], call["uploaded"]);
            interval(prefix + "post to response headers", call["post"], call["headers"]);
            interval(prefix + "post to first response", call["post"], call["first"]);
            interval(prefix + "upload complete to response", call["uploaded"], call["first"]);
            interval(prefix + "receive response", call["first"], call["received"]);
            interval(prefix + "parse result", call["received"], call["end"]);
        }
    }
    QJsonObject report() {
        QJsonArray rows, comparison;
        const QStringList modes{"Speech · single", "Speech · parallel", "Cleanup · single", "Cleanup · parallel"};
        for (const auto& label : order) {
            auto& values = samples[label];
            if (values.isEmpty())
                continue;
            std::sort(values.begin(), values.end());
            const auto n = values.size();
            const QJsonObject row{{"label", label}, {"count", n}, {"p50", (values[(n-1)/2]+values[n/2])/2},
                                  {"p95", values[(95*n-1)/100]}};
            if (!modes.contains(label))
                rows.append(row);
            else if (label.startsWith("Speech") ? racedSpeech : racedCleanup)
                comparison.append(row);
        }
        return {{"rows", rows}, {"comparison", comparison}, {"count", count}, {"retries", retries}};
    }
};
} // namespace

namespace {
// Counts represent dictations, never attempts. These are also the only counters
// allowed on the wire. Keep local status, IDs, prompts and errors out of reports.
const QStringList outcomeKeys{
    "completed", "firstTry", "autoRetry", "autoRecovered", "manual", "manualRecovered",
    "historyRecovered", "microphoneFailed", "speechFailed", "cleanupFailed", "pasteFailed",
    "copyFailed", "screenshotFailed", "enterFailed", "transcribed", "dispatched", "verified",
    "copied", "blocked", "unconfirmed", "historyOnly", "interrupted"};
void accumulate(QJsonObject& totals, const QJsonObject& data) {
    totals["count"] = totals.value("count").toInt() + 1;
    for (const auto& key : outcomeKeys)
        totals[key] = totals.value(key).toInt() + int(data[key].toBool());
    for (const auto* key : {"words", "audioMs"})
        totals[key] = totals.value(key).toInteger() + data[key].toInteger();
}
} // namespace

QJsonObject History::outcome(const QString& id) const {
    QSqlQuery q(db_);
    if (!bind(q, "SELECT data FROM outcomes WHERE id=?", {id}) || !q.next())
        return {};
    return QJsonDocument::fromJson(q.value(0).toByteArray()).object();
}
bool History::recordOutcome(const QString& id, const QJsonObject& data) {
    if (data.isEmpty())
        return exec("DELETE FROM outcomes WHERE id=?", {id});
    return exec(R"(INSERT INTO outcomes(id,created,data) VALUES(?,?,?)
        ON CONFLICT(id) DO UPDATE SET data=excluded.data,
        dirty=CASE WHEN installation='' THEN 0 ELSE 1 END)",
        {id, data["created"].toInteger(), QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact))});
}
bool History::shareOutcome(const QString& id, const QString& installation, const QString& provider) {
    const auto data = outcome(id);
    if (installation.isEmpty() || provider.isEmpty() || data["provider"] != provider || !data["finished"].toBool())
        return false;
    return exec("UPDATE outcomes SET installation=?,dirty=1 WHERE id=? AND installation=''", {installation,id});
}

// Send complete, replaceable UTC-day snapshots. A response lost after commit,
// a later recovery and a second dictation while uploading are all safe.
QJsonArray History::pendingUsage(const QString& installation, int limit) const {
    if (installation.isEmpty())
        return {};
    QSqlQuery q(db_);
    if (!bind(q, R"(SELECT created,data,dirty FROM outcomes WHERE installation=? AND
        created/86400000 IN (SELECT DISTINCT created/86400000 FROM outcomes
        WHERE installation=? AND dirty=1 AND created>=? ORDER BY 1 LIMIT ?) ORDER BY created)",
        {installation,installation,QDateTime::currentDateTimeUtc().date().addDays(-365).startOfDay(QTimeZone::UTC).toMSecsSinceEpoch(),limit}))
        return {};
    QMap<QString,QJsonObject> groups;
    QSet<QString> dirty;
    while (q.next()) {
        const auto data = QJsonDocument::fromJson(q.value(1).toByteArray()).object();
        const auto day = QDateTime::fromMSecsSinceEpoch(q.value(0).toLongLong(), QTimeZone::UTC).date().toString(Qt::ISODate);
        const auto key = day + "/" + data["version"].toString() + "/" + data["model"].toString();
        if (q.value(2).toBool())
            dirty.insert(key);
        auto& summary = groups[key];
        if (summary.isEmpty()) {
            QJsonArray bins;
            for (int i=0; i<15; ++i)
                bins.append(0);
            summary = {{"day",day}, {"version",data["version"]}, {"model",data["model"]}, {"latency",bins}};
        }
        summary["sequence"] = summary.value("sequence").toInteger() + data["sequence"].toInteger();
        auto totals = summary.value("totals").toObject();
        accumulate(totals,data);
        summary["totals"] = totals;
        if (data.contains("dispatchMs")) {
            auto bins = summary.value("latency").toArray();
            int n = 0;
            for (int bound : {100,250,500,750,1000,1500,2000,3000,5000,7500,10000,15000,30000,60000})
                n += data["dispatchMs"].toInteger() > bound;
            bins[n] = bins.at(n).toInt() + 1;
            summary["latency"] = bins;
        }
    }
    if (q.lastError().isValid())
        return {};
    QJsonArray result;
    for (auto i=groups.cbegin();i!=groups.cend() && result.size()<limit;++i)
        if (dirty.contains(i.key()))
            result.append(i.value());
    return result;
}
void History::acknowledgeUsage(const QString& installation, const QJsonArray& groups) {
    // Only the resident writes. Recheck the generation to avoid clearing an
    // event received between building the snapshot and getting the response.
    const auto current = pendingUsage(installation);
    for (const auto& group : groups) {
        if (!current.contains(group))
            continue;
        const auto data = group.toObject();
        const auto start = QDate::fromString(data["day"].toString(),Qt::ISODate).startOfDay(QTimeZone::UTC).toMSecsSinceEpoch();
        QSqlQuery ack(db_);
        bind(ack,R"(UPDATE outcomes SET dirty=0 WHERE installation=? AND created>=? AND created<?
            AND json_extract(data,'$.version')=? AND json_extract(data,'$.model')=?)",
            {installation,start,start+86400000LL,data["version"].toString(),data["model"].toString()});
    }
}


QJsonObject History::stats(qint64 now, const QJsonObject& options,
                           const QHash<QString, QString>& legacy) const {
    const auto today = QDateTime::fromMSecsSinceEpoch(now).date();
    const int range = qBound(0, options["days"].toInt(90), 36600);
    auto first = range ? today.addDays(1 - range) : QDate{};
    auto last = today;
    if (!options["from"].toString().isEmpty())
        first = QDate::fromString(options["from"].toString(), Qt::ISODate);
    if (!options["to"].toString().isEmpty())
        last = QDate::fromString(options["to"].toString(), Qt::ISODate);
    if (!last.isValid() || (first.isValid() && first > last))
        return {};
    const auto source = options["source"].toInt();
    const auto length = options["length"].toInt();
    const auto week = options["week"].toInt();
    const auto filter = options["model"].toString();
    const auto matches = [&](const QDate& date, const QString& model, double seconds, bool imported) {
        return !((!filter.isEmpty() && filter != model) || (source == 1 && imported) ||
            (source == 2 && !imported) || (week == 1 && date.dayOfWeek() > 5) ||
            (week == 2 && date.dayOfWeek() <= 5) || (length == 1 && (seconds <= 0 || seconds >= 30)) ||
            (length == 2 && (seconds < 30 || seconds >= 120)) || (length == 3 && seconds < 120));
    };
    struct Usage {
        qint64 input = 0, output = 0, tokens = 0;
        int calls = 0, withInput = 0, withOutput = 0, withTokens = 0, withCost = 0;
        double cost = 0, estimate = 0;
        int estimated = 0;
        void add(const QSqlQuery& q) {
            ++calls;
            if (!q.isNull(3)) { input += q.value(3).toLongLong(); ++withInput; }
            if (!q.isNull(4)) { output += q.value(4).toLongLong(); ++withOutput; }
            if (!q.isNull(5)) { tokens += q.value(5).toLongLong(); ++withTokens; }
            if (!q.isNull(6)) { cost += q.value(6).toDouble(); ++withCost; }
        }
        QJsonObject json() const {
            return {{"calls", calls}, {"input", input}, {"output", output}, {"tokens", tokens},
                    {"cost", cost + estimate}, {"estimate", estimate}, {"estimated", estimated}, {"withInput", withInput}, {"withOutput", withOutput},
                    {"withTokens", withTokens}, {"withCost", withCost}};
        }
    };
    struct Bucket {
        int count = 0;
        qint64 words = 0, timedWords = 0;
        int timedCount = 0;
        double seconds = 0;
        Usage usage;
        QJsonObject json() const {
            auto row = usage.json();
            row["count"] = count;
            row["words"] = words;
            row["timedWords"] = timedWords;
            row["timedCount"] = timedCount;
            row["seconds"] = seconds;
            return row;
        }
    };
    Latency latency;
    QMap<QDate, Bucket> days;
    QMap<QString, Bucket> speech, cleanup;
    QMap<QString, QDate> matched;
    QSet<QString> names;
    QSqlQuery query(db_);
    query.setForwardOnly(true);
    if (!bind(query, R"(SELECT d.created,coalesce(d.edited,d.cleaned,d.raw,''),d.bytes,e.seconds,
        e.id,d.id,d.model,d.provider,l.trace,
        EXISTS(SELECT 1 FROM model_usage u WHERE u.id=d.id AND u.cleanup=0 AND u.usd IS NOT NULL)
        FROM dictations d LEFT JOIN kolboo_entries e ON d.id=e.id
        LEFT JOIN dictation_latency l ON d.id=l.id
        WHERE d.status='completed' AND d.keepText AND d.created>=? AND d.created<?)",
              {first.isValid() ? first.startOfDay().toMSecsSinceEpoch() : 0LL,
               qMin(now + 1, last.addDays(1).startOfDay().toMSecsSinceEpoch())}))
        return {};
    while (query.next()) {
        const auto date = QDateTime::fromMSecsSinceEpoch(query.value(0).toLongLong()).date();
        // Older imports predate the origin table.
        const bool placeholder = query.value(6).toString() == "Imported" && query.value(7).toString() == "Kolboo";
        const bool imported = !query.isNull(4) || placeholder;
        const auto bytes = query.value(2).toLongLong();
        const auto seconds = bytes > 0 ? double(bytes) / BytesPerSecond : query.value(3).toDouble();
        auto model = query.value(6).toString();
        if (placeholder)
            model = legacy.value(query.value(5).toString(), "Unknown model (Kolboo)");
        if (!model.isEmpty())
            names.insert(model);
        if (!matches(date,model,seconds,imported))
            continue;
        if (!query.isNull(8))
            latency.add(QJsonDocument::fromJson(query.value(8).toByteArray()).object());
        matched.insert(query.value(5).toString(), date);
        const auto words = wordCount(query.value(1).toString());
        for (auto* bucket : {&days[date], &speech[model]}) {
            ++bucket->count;
            bucket->words += words;
            if (seconds > 0) {
                ++bucket->timedCount;
                bucket->timedWords += words;
                bucket->seconds += seconds;
                // List rate per audio minute, once per recording even for chunked speech.
                // https://developers.openai.com/api/docs/models/gpt-transcribe
                if (!imported && query.value(7).toString() == "openai" &&
                    model == "gpt-transcribe" && !query.value(9).toBool()) {
                    bucket->usage.estimate += seconds * 0.0045 / 60;
                    ++bucket->usage.estimated;
                }
            }
        }
    }
    if (query.lastError().isValid())
        return {};
    query.finish();
    if (!query.exec("SELECT id,cleanup,model,input,output,total,usd FROM model_usage"))
        return {};
    while (query.next()) {
        const auto date = matched.value(query.value(0).toString());
        if (!date.isValid())
            continue;
        days[date].usage.add(query);
        auto& group = query.value(1).toBool() ? cleanup : speech;
        group[query.value(2).toString()].usage.add(query);
    }
    if (query.lastError().isValid())
        return {};
    query.finish();
    QMap<QDate,QJsonObject> results;
    QJsonObject reliability;
    // Older read-only databases have no measurements. Never infer delivery
    // from a saved transcript, which is written before paste.
    if (source != 2 && db_.tables().contains("outcomes")) {
        if (!bind(query, "SELECT created,data FROM outcomes WHERE created>=? AND created<?",
                  {first.isValid() ? first.startOfDay().toMSecsSinceEpoch() : 0LL,
                   qMin(now + 1, last.addDays(1).startOfDay().toMSecsSinceEpoch())}))
            return {};
        while (query.next()) {
            const auto date = QDateTime::fromMSecsSinceEpoch(query.value(0).toLongLong()).date();
            const auto data = QJsonDocument::fromJson(query.value(1).toByteArray()).object();
            const auto model = data["model"].toString();
            if (!data["finished"].toBool())
                continue;
            if (!model.isEmpty())
                names.insert(model);
            if (!matches(date,model,data["audioMs"].toDouble()/1000,false))
                continue;
            accumulate(results[date],data);
            accumulate(reliability,data);
        }
        if (query.lastError().isValid())
            return {};
    }
    if (!first.isValid()) {
        first = days.isEmpty() ? last : days.firstKey();
        if (!results.isEmpty())
            first = qMin(first,results.firstKey());
    }
    const int span = int(first.daysTo(last)) + 1;
    const int step = (span + 89) / 90;
    QJsonArray series, models;
    int run = 0, longest = 0;
    QDate previous;
    for (auto it = days.cbegin(); it != days.cend(); ++it) {
        run = previous.addDays(1) == it.key() ? run + 1 : 1;
        previous = it.key();
        longest = qMax(longest, run);
    }
    auto it = days.cbegin();
    auto result = results.cbegin();
    for (int i = 0; i < span; i += step) {
        const auto start = first.addDays(i);
        const auto end = qMin(start.addDays(step - 1), last);
        QJsonObject row;
        while (it != days.cend() && it.key() <= end) {
            const auto data = it.value().json();
            for (auto field = data.begin(); field != data.end(); ++field)
                row[field.key()] = row.value(field.key()).toDouble() + field.value().toDouble();
            ++it;
        }
        if (row.isEmpty())
            row = Bucket{}.json();
        QJsonObject counts;
        while (result != results.cend() && result.key() <= end) {
            for (auto field = result.value().begin(); field != result.value().end(); ++field)
                counts[field.key()] = counts.value(field.key()).toInteger() + field.value().toInteger();
            ++result;
        }
        row["reliability"] = counts;
        row["date"] = start.toString(Qt::ISODate);
        row["end"] = end.toString(Qt::ISODate);
        series.append(row);
    }
    for (const auto* group : {&speech, &cleanup}) {
        for (auto model = group->cbegin(); model != group->cend(); ++model) {
            auto row = model.value().json();
            row["model"] = model.key();
            row["cleanup"] = group == &cleanup;
            models.append(row);
        }
    }
    auto choices = names.values();
    std::sort(choices.begin(), choices.end());
    return {{"reliability",reliability}, {"latency", latency.report()}, {"days", series}, {"models", models}, {"choices", QJsonArray::fromStringList(choices)},
            {"active", int(days.size())}, {"streak", longest}, {"span", span}, {"step", step},
            {"today", today.toString(Qt::ISODate)}};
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
    if (filters["showArchived"].toBool())
        columns += ",id IN (SELECT id FROM archived_dictations) AS archived";
    else
        where = " AND id NOT IN (SELECT id FROM archived_dictations)";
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
QJsonObject History::timing(const QString& id) const {
    QSqlQuery query(db_);
    if (!validId(id) || !bind(query, "SELECT trace FROM dictation_latency WHERE id=?", {id}) || !query.next())
        return {};
    return QJsonDocument::fromJson(query.value(0).toByteArray()).object();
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
    if (bind(query, "SELECT 1 FROM archived_dictations WHERE id=?", {id}) && query.next())
        row["archived"] = true;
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
                    "AND id NOT IN (SELECT id FROM archived_dictations) ORDER BY created DESC,id DESC LIMIT 32"))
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
        WHERE status='completed' AND keepText AND id NOT IN (SELECT id FROM archived_dictations)
        AND length(trim(result))>0 ORDER BY created DESC,id DESC LIMIT 1)") ||
        !query.next())
        return {};
    return query.value(0).toString();
}
} // namespace kol
