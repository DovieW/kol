#include "store.h"
#include "audio/compressed.h"
#include "audio/wave.h"
#include "core/library_filter.h"
#include "core/settings.h"
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QUrl>
#include <limits>

namespace kol {
namespace {
constexpr auto headers = R"(SELECT id,title,created AS started,status,provider,model,profile,
 computer,captions,bytes,words,revision,warning,
 (SELECT count(*) FROM spans WHERE meeting=meetings.id AND text IS NULL) AS pending
 FROM meetings WHERE status!='deleting')";
constexpr auto selectTake = "SELECT meeting,part,base,bytes,captions FROM takes WHERE closed=0";
constexpr int lineLimit = 80;

bool query(QSqlQuery& q, const QString& statement, const QVariantList& params) {
    if (!q.prepare(statement))
        return false;
    for (const auto& arg : params)
        q.addBindValue(arg);
    return q.exec();
}

QString present(const QString& text) {
    return text.isNull() ? QString("") : text;
}
QJsonObject row(const QSqlQuery& q) {
    QJsonObject result;
    const auto fields = q.record();
    for (int i = 0; i < fields.count(); ++i)
        result[fields.fieldName(i)] = QJsonValue::fromVariant(q.value(i));
    return result;
}
QJsonObject info(const QSqlQuery& q) {
    auto result = row(q);
    const auto bytes = result["bytes"].toInteger();
    result["seconds"] = double(bytes) / BytesPerSecond;
    result["hasAudio"] = bytes > 0;
    for (const auto* key : {"captions", "computer"})
        result[key] = result[key].toInt() != 0;
    return result;
}
QString stamp(qint64 seconds) {
    return QString("%1:%2:%3")
        .arg(seconds / 3600)
        .arg(seconds / 60 % 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0'));
}
} // namespace

MeetingStore::MeetingStore(const QString& root) : root_(root + "/meetings") {
}
MeetingStore::~MeetingStore() {
    if (!db_.isValid())
        return;
    const auto name = db_.connectionName();
    db_.close();
    db_ = {};
    QSqlDatabase::removeDatabase(name);
}
bool MeetingStore::exists() const {
    return QFileInfo(root_ + "/meetings.sqlite3").exists();
}
bool MeetingStore::run(const QString& sql, const QVariantList& args, bool single) const {
    QSqlQuery q(db_);
    return query(q, sql, args) && (!single || q.numRowsAffected() == 1);
}
bool MeetingStore::end(bool success) {
    if (success && db_.commit())
        return true;
    db_.rollback();
    return false;
}
bool MeetingStore::open(bool readOnly) {
    const auto path = root_ + "/meetings.sqlite3";
    if (db_.isValid() || QFileInfo(root_).isSymLink() || QFileInfo(path).isSymLink() ||
        (readOnly ? !QFileInfo(path).isFile() : !privateDirectory(root_)))
        return false;
    db_ = QSqlDatabase::addDatabase("QSQLITE", "kol-meeting-" + newId());
    db_.setDatabaseName(path);
    db_.setConnectOptions(readOnly ? "QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=1200"
                                   : "QSQLITE_BUSY_TIMEOUT=1500");
    if (!db_.open() || !run("PRAGMA trusted_schema=OFF"))
        return false;
    QSqlQuery version(db_);
    if (!version.exec("PRAGMA user_version") || !version.next() || version.value(0).toInt() > 1)
        return false;
    version.finish();
    if (readOnly)
        return true;
    if (!run("PRAGMA foreign_keys=ON") || !run("PRAGMA journal_mode=WAL") ||
        !run("PRAGMA secure_delete=ON") || !db_.transaction())
        return false;
    return end(run(R"(CREATE TABLE IF NOT EXISTS meetings(
        id TEXT PRIMARY KEY, title TEXT NOT NULL, created INTEGER NOT NULL,
        status TEXT NOT NULL DEFAULT 'draft', provider TEXT NOT NULL DEFAULT '', model TEXT NOT NULL DEFAULT '',
        profile TEXT NOT NULL DEFAULT 'global', computer INTEGER NOT NULL DEFAULT 0,
        captions INTEGER NOT NULL DEFAULT 0, bytes INTEGER NOT NULL DEFAULT 0,
        words INTEGER NOT NULL DEFAULT 0, revision INTEGER NOT NULL DEFAULT 1,
        notes TEXT NOT NULL DEFAULT '', version INTEGER NOT NULL DEFAULT 0,
        warning TEXT NOT NULL DEFAULT ''
    ))") && run("CREATE INDEX IF NOT EXISTS recent ON meetings(created DESC,id DESC)") &&
               run(R"(CREATE TABLE IF NOT EXISTS takes(
        meeting TEXT NOT NULL REFERENCES meetings(id) ON DELETE CASCADE, part INTEGER NOT NULL,
        base INTEGER NOT NULL, bytes INTEGER NOT NULL DEFAULT 0, captions INTEGER NOT NULL,
        closed INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(meeting,part)
    ))") && run("CREATE UNIQUE INDEX IF NOT EXISTS active ON takes(meeting) WHERE closed=0") &&
               run(R"(CREATE TABLE IF NOT EXISTS spans(
        meeting TEXT NOT NULL, position INTEGER NOT NULL, part INTEGER NOT NULL, bytes INTEGER NOT NULL,
        text TEXT, provider TEXT, model TEXT,
        PRIMARY KEY(meeting,position),
        FOREIGN KEY(meeting,part) REFERENCES takes(meeting,part) ON DELETE CASCADE
    ))") && run("CREATE INDEX IF NOT EXISTS missing ON spans(meeting,position) WHERE text IS NULL") &&
               run(R"(CREATE TABLE IF NOT EXISTS pictures(
        meeting TEXT NOT NULL REFERENCES meetings(id) ON DELETE CASCADE, id TEXT NOT NULL,
        position INTEGER NOT NULL, PRIMARY KEY(meeting,id)
    ))") && run("PRAGMA user_version=1"));
}

QString MeetingStore::folder(const QString& id) const {
    const auto path = root_ + "/" + id;
    return validId(id) && !QFileInfo(path).isSymLink() ? path : QString{};
}
QString MeetingStore::wave(const QString& id, int part) const {
    const auto dir = folder(id);
    if (dir.isEmpty() || part < 1)
        return {};
    const auto path = savedAudioPath(dir + QString("/audio-%1.wav").arg(part, 3, 10, QChar('0')));
    return QFileInfo(path).isSymLink() ? QString{} : path;
}
QString MeetingStore::image(const QString& id, const QString& key) const {
    const auto dir = folder(id);
    if (dir.isEmpty() || !validId(key))
        return {};
    const auto path = dir + "/" + key + ".jpg";
    return QFileInfo(path).isSymLink() ? QString{} : path;
}
bool MeetingStore::create(const QString& id, const QString& title, qint64 created) {
    const auto path = folder(id);
    if (path.isEmpty() || QFileInfo::exists(path) || title.trimmed().isEmpty() || title.size() > 160 ||
        !privateDirectory(path))
        return false;
    if (run("INSERT INTO meetings(id,title,created) VALUES(?,?,?)", {id, title.trimmed(), created}))
        return true;
    QDir().rmdir(path);
    return false;
}
bool MeetingStore::begin(const QString& id, const QJsonObject& options, MeetingTake& take) {
    if (!privateDirectory(folder(id)) || !db_.transaction())
        return false;
    const bool captions = options["captions"].toBool();
    if (!run(R"(UPDATE meetings SET status='recording',computer=?,captions=?,warning='',
            provider=CASE WHEN ? THEN ? ELSE provider END,model=CASE WHEN ? THEN ? ELSE model END,
            profile=?,revision=revision+1 WHERE id=? AND status='draft')",
             {options["computer"].toBool(), captions, captions, present(options["provider"].toString()),
              captions, present(options["model"].toString()), options["profile"].toString("global"), id},
             true))
        return end(false);
    QSqlQuery q(db_);
    if (!query(q,
               "SELECT bytes,(SELECT coalesce(max(part),0)+1 FROM takes WHERE meeting=?) FROM meetings "
               "WHERE id=?",
               {id, id}) ||
        !q.next())
        return end(false);
    MeetingTake next{id, q.value(1).toInt(), q.value(0).toLongLong(), 0, captions};
    q.finish();
    const auto path = wave(id, next.part);
    if (!end(!path.isEmpty() && !QFileInfo::exists(path) &&
             run("INSERT INTO takes(meeting,part,base,captions) VALUES(?,?,?,?)",
                 {id, next.part, next.base, captions})))
        return false;
    take = next;
    return true;
}

bool MeetingStore::insert(const MeetingTake& take, qint64 start, qint64 end, bool speech) {
    if (!take.captions || !speech)
        return true;
    while (start < end) {
        const auto n = qMin<qint64>(12 * BytesPerSecond, end - start);
        if (!run("INSERT INTO spans(meeting,part,position,bytes) VALUES(?,?,?,?)",
                 {take.id, take.part, take.base + start, n}))
            return false;
        start += n;
    }
    return true;
}
bool MeetingStore::checkpoint(MeetingTake& take, qint64 bytes, bool speech) {
    if (bytes <= take.covered || bytes % 2 || !db_.transaction())
        return false;
    if (!end(run("UPDATE takes SET bytes=? WHERE meeting=? AND part=? AND bytes=? AND closed=0",
                 {bytes, take.id, take.part, take.covered}, true) &&
             insert(take, take.covered, bytes, speech) &&
             run("UPDATE meetings SET bytes=?,revision=revision+1 WHERE id=? AND status='recording'",
                 {take.base + bytes, take.id}, true)))
        return false;
    take.covered = bytes;
    return true;
}
bool MeetingStore::close(MeetingTake& take, qint64 bytes, bool finish, const QString& warning) {
    if (bytes < 0 || bytes % 2 || !db_.transaction())
        return false;
    if (!end(run("UPDATE takes SET closed=1,bytes=? WHERE meeting=? AND part=? AND closed=0",
                 {bytes, take.id, take.part}, true) &&
             insert(take, take.covered, bytes, true) &&
             run("UPDATE meetings SET bytes=?,status=?,warning=?,revision=revision+1 WHERE id=? AND "
                 "status='recording'",
                 {take.base + bytes, finish ? "completed" : "draft", present(warning), take.id}, true)))
        return false;
    take.covered = bytes;
    return true;
}
bool MeetingStore::finishDraft(const QString& id) {
    return run("UPDATE meetings SET status='completed',revision=revision+1 WHERE id=? AND status='draft' "
               "AND bytes>0",
               {id}, true);
}
bool MeetingStore::erase(const QString& id) {
    const auto path = folder(id);
    if (path.isEmpty() ||
        !run("UPDATE meetings SET status='deleting' WHERE id=? AND status!='recording'", {id}, true))
        return false;
    // The tombstone is committed first so a failed or interrupted unlink
    // can be resumed without presenting a partially deleted draft.
    return QDir(path).removeRecursively() && run("DELETE FROM meetings WHERE id=?", {id}, true);
}

bool MeetingStore::recover() {
    // Only the resident runs recovery, before any new encoders are active.
    // A crash can leave an unpublished take alongside its original WAV.
    static const QRegularExpression staging(R"(\Aaudio-[0-9]{3,10}\.wav\.packing-[A-Za-z0-9]{6}\z)");
    const auto folders = QDir(root_).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto& id : folders) {
        const auto path = folder(id);
        if (path.isEmpty()) continue;
        const QDir dir(path);
        for (const auto& file : dir.entryList({"audio-*.wav.packing-??????"}, QDir::Files | QDir::NoSymLinks))
            if (staging.match(file).hasMatch() && !QFile::remove(dir.filePath(file))) return false;
    }
    QSqlQuery q(db_);
    if (!q.exec("SELECT id FROM meetings WHERE status='deleting'"))
        return false;
    QStringList deleted;
    while (q.next())
        deleted.append(q.value(0).toString());
    q.finish();
    for (const auto& id : deleted)
        if (!erase(id))
            return false;
    if (!q.exec(selectTake))
        return false;
    QList<MeetingTake> open;
    while (q.next())
        open.append({q.value(0).toString(), q.value(1).toInt(), q.value(2).toLongLong(),
                     q.value(3).toLongLong(), q.value(4).toBool()});
    q.finish();
    for (auto& take : open) {
        const auto path = wave(take.id, take.part);
        const auto recovered = !path.isEmpty() && repairWave(path) ? audioBytes(path) : 0;
        // Preserve already transcribed positions even if media was removed externally.
        const auto end = qMax(recovered, take.covered);
        if (!close(take, end, false,
                   recovered >= take.covered && recovered > 0
                       ? "Recording interrupted. Review the recovered draft before resuming."
                       : "Recording interrupted. Some audio may be missing. Review the draft."))
            return false;
    }
    return true;
}
bool MeetingStore::edit(const QString& id, const QString& title, const QString& notes, int version) {
    if (title.trimmed().isEmpty() || title.size() > 160 || notes.size() > 100000)
        return false;
    return run("UPDATE meetings SET title=?,notes=?,version=version+1,revision=revision+1 "
               "WHERE id=? AND version=? AND status!='deleting'",
               {title.trimmed(), present(notes), id, version}, true);
}
bool MeetingStore::attach(const QString& id, const QString& key, qint64 position) {
    const auto path = image(id, key);
    if (position < 0 || path.isEmpty() || !QFileInfo(path).isFile() || !db_.transaction())
        return false;
    return end(
        run("INSERT INTO pictures(meeting,id,position) VALUES(?,?,?)", {id, key, position}) &&
        run("UPDATE meetings SET revision=revision+1 WHERE id=? AND status!='deleting'", {id}, true));
}
bool MeetingStore::removeImage(const QString& id, const QString& key) {
    QSqlQuery q(db_);
    const auto path = image(id, key);
    if (path.isEmpty() || !query(q, "SELECT 1 FROM pictures WHERE meeting=? AND id=?", {id, key}) ||
        !q.next())
        return false;
    q.finish();
    if (QFileInfo::exists(path) && !QFile::remove(path))
        return false;
    return run("DELETE FROM pictures WHERE meeting=? AND id=?", {id, key}, true);
}

MeetingSpan MeetingStore::next(const QString& id) const {
    QSqlQuery q(db_);
    if (!query(q, R"(SELECT s.part,s.position,s.position-t.base,s.bytes FROM spans s JOIN takes t
                ON t.meeting=s.meeting AND t.part=s.part
                WHERE s.meeting=? AND s.text IS NULL ORDER BY s.position LIMIT 1)",
               {id}) ||
        !q.next())
        return {};
    return {id, q.value(0).toInt(), q.value(1).toLongLong(), q.value(2).toLongLong(),
            q.value(3).toLongLong()};
}
int MeetingStore::pending(const QString& id) const {
    QSqlQuery q(db_);
    return query(q, "SELECT count(*) FROM spans WHERE meeting=? AND text IS NULL", {id}) && q.next()
               ? q.value(0).toInt()
               : -1;
}

QByteArray MeetingStore::read(const MeetingSpan& span) const {
    // An active WAV still carries a provisional header. Read exactly the
    // checkpointed range, including when another writer is appending to it.
    const auto path = wave(span.id, span.part);
    if (path.isEmpty() || span.offset < 0 || span.offset % 2 || span.bytes <= 0 || span.bytes % 2 ||
        span.bytes > 12 * BytesPerSecond)
        return {};
    if (path.endsWith(".opus")) return opusPcm(path, span.offset, span.bytes);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() - WaveHeaderSize - span.bytes < span.offset ||
        file.read(WaveHeaderSize).mid(8, 32) != waveHeader(0).mid(8, 32) ||
        !file.seek(WaveHeaderSize + span.offset))
        return {};
    const auto pcm = file.read(span.bytes);
    return pcm.size() == span.bytes ? pcm : QByteArray{};
}

bool MeetingStore::resolve(const MeetingSpan& span, const QString& text, const QJsonObject& request) {
    const auto value = present(text.trimmed());
    if (value.size() > 12000 || !db_.transaction())
        return false;
    return end(
        run("UPDATE spans SET text=?,provider=?,model=? WHERE meeting=? AND part=? AND position=? AND "
            "bytes=? AND text IS NULL",
            {value, present(request["provider"].toString()), present(request["model"].toString()),
             span.id, span.part, span.position, span.bytes},
            true) &&
        run("UPDATE meetings SET words=words+?,revision=revision+1 WHERE id=? AND status!='deleting'",
            {wordCount(value), span.id}, true));
}

bool MeetingStore::revise(const QString& id, qint64 position, const QString& prior, const QString& text) {
    const auto value = text.trimmed();
    if (value.isEmpty() || value.size() > 12000 || !db_.transaction())
        return false;
    return end(
        run("UPDATE spans SET text=? WHERE meeting=? AND position=? AND text=?",
            {value, id, position, prior}, true) &&
        run("UPDATE meetings SET words=words+?,revision=revision+1 WHERE id=? AND status!='deleting'",
            {wordCount(value) - wordCount(prior), id}, true));
}

QJsonObject MeetingStore::summary(const QString& id) const {
    QSqlQuery q(db_);
    if (!validId(id))
        return {};
    return query(q, QString::fromLatin1(headers) + " AND id=?", {id}) && q.next() ? info(q)
                                                                                  : QJsonObject{};
}

QJsonObject MeetingStore::captions(const QString& id, bool forward, qint64 cursor) const {
    QSqlQuery q(db_);
    // Seek by the same absolute PCM offset in both directions, including across takes.
    // Read one extra caption so an exact multiple of 80 never offers an empty page.
    const auto sql = forward ? "SELECT position,part,text FROM spans WHERE meeting=? AND text!='' AND "
                               "position>? ORDER BY position LIMIT ?"
                             : "SELECT position,part,text FROM spans WHERE meeting=? AND text!='' AND "
                               "position<? ORDER BY position DESC LIMIT ?";
    const auto bound = !forward && cursor < 0 ? std::numeric_limits<qint64>::max() : cursor;
    if (!query(q, sql, {id, bound, lineLimit + 1}))
        return {};
    QJsonArray lines;
    while (lines.size() < lineLimit && q.next()) {
        if (forward)
            lines.append(row(q));
        else
            lines.prepend(row(q));
    }
    const bool more = lines.size() == lineLimit && q.next();
    return {{"lines", lines},
            {"hasEarlier", forward ? cursor >= 0 : more},
            {"hasLater", forward ? more : cursor >= 0}};
}

QJsonObject MeetingStore::detail(const QString& id) const {
    auto result = summary(id);
    QSqlQuery q(db_);
    if (result.isEmpty() || !query(q, "SELECT notes,version FROM meetings WHERE id=?", {id}) || !q.next())
        return {};
    result["notes"] = q.value(0).toString();
    result["version"] = q.value(1).toInt();
    q.finish();
    QJsonArray files, images;
    if (!query(q,
               "SELECT part,base,bytes FROM takes WHERE meeting=? AND closed AND bytes>0 ORDER BY part",
               {id}))
        return {};
    while (q.next()) {
        auto file = row(q);
        const auto path = wave(id, file["part"].toInt());
        if (!path.isEmpty() && QFileInfo(path).isFile())
            file["url"] = QUrl::fromLocalFile(path).toString();
        files.append(file);
    }
    if (!query(q, "SELECT id,position FROM pictures WHERE meeting=? ORDER BY position,id", {id}))
        return {};
    while (q.next()) {
        auto shot = row(q);
        const auto path = image(id, shot["id"].toString());
        if (!path.isEmpty() && QFileInfo(path).isFile())
            shot["url"] = QUrl::fromLocalFile(path).toString();
        images.append(shot);
    }
    result["files"] = files;
    result["images"] = images;
    const auto page = captions(id, result["status"] != "recording");
    for (auto it = page.begin(); it != page.end(); ++it)
        result.insert(it.key(), it.value());
    return result;
}

QJsonArray MeetingStore::page(const QJsonObject& options) const {
    const auto filters = options["filters"].toObject(), before = options["before"].toObject();
    const auto term =
        options["search"].toString().left(256).trimmed().normalized(QString::NormalizationForm_C);
    QString sql = QString::fromLatin1(headers);
    QVariantList args;
    if (!before.isEmpty()) {
        sql += " AND (created,id)<(?,?)";
        args << before["started"].toInteger() << before["id"].toString();
    }
    if (filters.contains("from")) {
        sql += " AND created>=?";
        args << filters["from"].toInteger();
    }
    if (filters.contains("until")) {
        sql += " AND created<?";
        args << filters["until"].toInteger();
    }
    sql += " ORDER BY created DESC,id DESC";
    auto found = [&](const QString& value) {
        return value.normalized(QString::NormalizationForm_C).contains(term, Qt::CaseInsensitive);
    };
    QSqlQuery q(db_);
    q.setForwardOnly(true);
    if (!query(q, sql, args))
        return {};
    QJsonArray result;
    while (result.size() < 50 && q.next()) {
        auto item = info(q);
        if (!matchesLibrary(item, filters))
            continue;
        if (!term.isEmpty() && !found(item["title"].toString()) && !found(item["provider"].toString()) &&
            !found(item["model"].toString())) {
            QSqlQuery search(db_);
            search.setForwardOnly(true);
            if (!query(search,
                       "SELECT notes FROM meetings WHERE id=? UNION ALL SELECT text FROM spans WHERE "
                       "meeting=?",
                       {item["id"].toString(), item["id"].toString()}))
                continue;
            bool match = false;
            while (search.next())
                if (found(search.value(0).toString())) {
                    match = true;
                    break;
                }
            if (!match)
                continue;
        }
        result.append(item);
    }
    return result;
}

QString MeetingStore::text(const QString& id, bool timestamps, QString& error) const {
    QSqlQuery q(db_);
    q.setForwardOnly(true);
    if (!query(
            q,
            R"(SELECT position,text FROM spans WHERE meeting=? AND (text IS NULL OR text!='') ORDER BY position)",
            {id})) {
        error = "Cannot read this meeting.";
        return {};
    }
    QString result;
    while (q.next()) {
        if (!result.isEmpty())
            result += '\n';
        if (timestamps)
            result += stamp(q.value(0).toLongLong() / BytesPerSecond) + "  ";
        result += q.isNull(1) ? "[Pending transcription]" : q.value(1).toString();
        if (result.size() > 2 * 1024 * 1024) {
            error = "This transcript is too large to copy at once.";
            return {};
        }
    }
    if (result.isEmpty())
        error = "No meeting transcript yet.";
    return result;
}
} // namespace kol
