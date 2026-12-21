#include "kolboo_store.h"
#include "audio/wave.h"
#include "settings.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSqlQuery>
#include <QTemporaryFile>
#include <filesystem>
#ifdef Q_OS_WIN
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace kol {
namespace {
bool interrupted(const std::function<bool()>& cancelled) {
    return cancelled && cancelled();
}
// A same-volume move can keep the original bytes in place. First create the
// second name, then commit the directory before dropping the first name.
bool syncFolder(const QString& path) {
#ifdef Q_OS_WIN
    Q_UNUSED(path)
    // Windows has no user-mode fsync for directories. The hard link is created
    // on the same volume. New cross-volume data is flushed before renaming it.
    return true;
#else
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return false;
    const bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
#endif
}
bool syncContents(QFile& file) {
    if (!file.flush())
        return false;
#ifdef Q_OS_WIN
    return ::_commit(file.handle()) == 0;
#else
    return ::fsync(file.handle()) == 0;
#endif
}
bool linkCopy(const QString& from, const QString& to) {
    std::error_code error;
    std::filesystem::create_hard_link(QFileInfo(from).filesystemFilePath(),
                                      QFileInfo(to).filesystemFilePath(), error);
    return !error;
}
bool unshared(const QString& path) {
#ifdef Q_OS_WIN
    // Some Windows C++ runtimes report a single link for shared files. Use
    // the file handle's link count, copying whenever it cannot be confirmed.
    const auto native = QDir::toNativeSeparators(path);
    HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    BY_HANDLE_FILE_INFORMATION info{};
    const bool single = GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1 &&
                        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    CloseHandle(file);
    return single;
#else
    std::error_code error;
    return std::filesystem::hard_link_count(QFileInfo(path).filesystemFilePath(), error) == 1 && !error;
#endif
}
bool copyVerified(const QString& from, const QString& to, const QByteArray& expected,
                  const std::function<bool()>& cancelled, bool allowLink = true) {
    if (expected.size() != 32 || QFileInfo(from).isSymLink() || QFileInfo(to).isSymLink())
        return false;
    if (QFileInfo::exists(to))
        return KolbooStore::signature(to, cancelled) == expected;
    if (!QFileInfo(from).isFile())
        return false;
    if (allowLink && linkCopy(from, to)) {
        if (KolbooStore::signature(to, cancelled) == expected)
            return true;
        QFile::remove(to);
        return false;
    }
    QFile src(from);
    QTemporaryFile dest(to + ".kol-XXXXXX");
    if (!src.open(QIODevice::ReadOnly) || !dest.open())
        return false;
    bool ok = true;
    while (!src.atEnd()) {
        const auto block = src.read(1024 * 1024);
        if (block.isEmpty() || interrupted(cancelled) || dest.write(block) != block.size()) {
            ok = false;
            break;
        }
    }
    ok = ok && syncContents(dest) && src.error() == QFile::NoError;
    dest.close();
    if (!ok || KolbooStore::signature(dest.fileName(), cancelled) != expected || !dest.rename(to))
        return false;
    dest.setAutoRemove(false);
    return true;
}
} // namespace

bool KolbooStore::validName(const QString& name) {
    static const QRegularExpression valid(R"(\A[A-Za-z0-9_-]{1,160}\z)");
    return valid.match(name).hasMatch();
}
bool KolbooStore::safeChild(const QFileInfo& dir, const QFileInfo& file) {
    return dir.isDir() && !dir.isSymLink() && file.isFile() && !file.isSymLink() &&
           !dir.canonicalFilePath().isEmpty() && file.canonicalPath() == dir.canonicalFilePath();
}
QString KolbooStore::sourceId(const QString& folder, const QString& name) {
    return QString::fromLatin1(
        QCryptographicHash::hash(folder.toUtf8() + '\0' + name.toUtf8(), QCryptographicHash::Sha256)
            .toHex()
            .left(32));
}
QString KolbooStore::archivePath(const QString& source) const {
    const auto dir = history_.root_ + "/kolboo-originals";
    return validId(source) && !QFileInfo(dir).isSymLink() ? dir + "/" + source + ".wav" : QString{};
}
QByteArray KolbooStore::signature(const QString& path, const std::function<bool()>& cancelled) {
    const QFileInfo info(path);
    QFile file(path);
    if (path.isEmpty() || !info.isFile() || info.isSymLink() || !file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const auto block = file.read(1024 * 1024);
        if (block.isEmpty() || interrupted(cancelled))
            return {};
        hash.addData(block);
    }
    return file.error() == QFile::NoError ? hash.result() : QByteArray{};
}
bool KolbooStore::load(QHash<QString, Seen>& seen, QSet<QString>& moved) const {
    QSqlQuery q(history_.db_);
    q.setForwardOnly(true);
    const bool hasIndex = history_.db_.tables().contains("kolboo_entries");
    const QString sql =
        hasIndex ? "SELECT d.id,d.keepText,d.keepAudio,e.source,e.id IS NULL AND d.status='completed' "
                   "FROM dictations d LEFT JOIN kolboo_entries e ON e.id=d.id"
                 : "SELECT id,keepText,keepAudio,NULL,status='completed' FROM dictations";
    if (!q.exec(sql))
        return false;
    while (q.next())
        seen.insert(q.value(0).toString(), Seen{q.value(1).toBool(), q.value(2).toBool(),
                                                q.value(3).toString(), q.value(4).toBool()});
    if (!hasIndex)
        return true;
    if (!q.exec("SELECT source FROM kolboo_moves WHERE pending"))
        return false;
    while (q.next())
        moved.insert(q.value(0).toString());
    return true;
}
bool KolbooStore::put(const QJsonObject& row, QSqlQuery& upsert, QSqlQuery& origin) {
    const auto id = row["id"].toString();
    const auto bytes = row["bytes"].toInteger();
    const bool originOnly = !row.contains("raw") && bytes <= 0;
    if (!validId(id) || (originOnly && !row["existing"].toBool()))
        return false;
    // Fill only a missing side. A later import must never overwrite an edit in Kol.
    if (upsert.lastQuery().isEmpty() &&
        !upsert.prepare(
            R"(INSERT INTO dictations(id,created,status,request,provider,model,keepText,keepAudio,bytes,raw,cleaned,edited)
        VALUES(?,?,'completed','{}',?,?,?,?,?,?,?,?)
        ON CONFLICT(id) DO UPDATE SET
          status='completed',
          raw=CASE WHEN keepText THEN raw ELSE excluded.raw END,
          cleaned=CASE WHEN keepText THEN cleaned ELSE excluded.cleaned END,
          edited=CASE WHEN keepText THEN edited ELSE excluded.edited END,
          keepText=max(keepText,excluded.keepText),
          bytes=CASE WHEN excluded.keepAudio THEN excluded.bytes ELSE bytes END,
          keepAudio=max(keepAudio,excluded.keepAudio)
        WHERE status IN ('completed','importing'))"))
        return false;
    if (origin.lastQuery().isEmpty() &&
        !origin.prepare(R"(INSERT INTO kolboo_entries(id,source,seconds,mode) VALUES(?,?,?,?)
           ON CONFLICT(id) DO UPDATE SET
              source=CASE WHEN ? THEN excluded.source ELSE source END,
              seconds=coalesce(excluded.seconds,seconds))"))
        return false;
    if (!originOnly) {
        const QVariantList fields{id,
                                  row["created"].toInteger(),
                                  row["provider"].toString(),
                                  row["model"].toString(),
                                  row["raw"].isString(),
                                  bytes > 0,
                                  bytes,
                                  row["raw"].toVariant(),
                                  row["cleaned"].toVariant(),
                                  row["edited"].toVariant()};
        for (const auto& value : fields)
            upsert.addBindValue(value);
        if (!upsert.exec() || upsert.numRowsAffected() != 1)
            return false;
    }
    origin.addBindValue(id);
    origin.addBindValue(row["source"].toVariant());
    origin.addBindValue(row["seconds"].toVariant());
    origin.addBindValue(row["mode"].toString());
    // Keep the existing association when adding just the transcript, but clear
    // a previous Move association when adding an independent playback copy.
    origin.addBindValue(bytes > 0);
    return origin.exec();
}
bool KolbooStore::reserve(const QList<QJsonObject>& audio) {
    if (audio.isEmpty())
        return true;
    if (!history_.db_.transaction())
        return false;
    QSqlQuery insert(history_.db_);
    bool ok = insert.prepare(
        R"(INSERT INTO dictations(id,created,status,request,provider,model,keepText,keepAudio)
                        VALUES(?,?,'importing','{}',?,?,0,0))");
    for (const auto& row : audio) {
        const auto id = row["id"].toString(), dest = history_.audioPath(id);
        if (dest.isEmpty() || QFileInfo::exists(dest) || QFileInfo(dest).isSymLink()) {
            ok = false;
            break;
        }
        if (row["existing"].toBool())
            continue;
        insert.addBindValue(id);
        insert.addBindValue(row["created"].toInteger());
        insert.addBindValue(row["provider"].toString());
        insert.addBindValue(row["model"].toString());
        if (!insert.exec()) {
            ok = false;
            break;
        }
    }
    if (ok && history_.db_.commit())
        return true;
    history_.db_.rollback();
    return false;
}
void KolbooStore::abandon(const QList<QJsonObject>& audio, const QStringList& written) {
    if (audio.isEmpty() || !history_.db_.transaction())
        return;
    for (const auto& id : written)
        history_.removeAudio(id);
    for (const auto& row : audio) {
        const auto id = row["id"].toString();
        if (!row["existing"].toBool())
            history_.exec("DELETE FROM dictations WHERE id=? AND status='importing'", {id});
    }
    if (!history_.db_.commit())
        history_.db_.rollback();
}
bool KolbooStore::commit(const QList<QJsonObject>& rows) {
    if (rows.isEmpty())
        return true;
    if (!history_.db_.transaction())
        return false;
    QSqlQuery upsert(history_.db_), origin(history_.db_);
    for (const auto& row : rows) {
        if (!put(row, upsert, origin)) {
            history_.db_.rollback();
            return false;
        }
        if (row.contains("signature") &&
            !history_.exec(
                "INSERT OR IGNORE INTO kolboo_moves(source,folder,name,signature,size) VALUES(?,?,?,?,?)",
                {row["source"].toString(), row["folder"].toString(), row["recording"].toString(),
                 QByteArray::fromHex(row["signature"].toString().toLatin1()),
                 row["fileSize"].toInteger()})) {
            history_.db_.rollback();
            return false;
        }
    }
    if (history_.db_.commit())
        return true;
    history_.db_.rollback();
    return false;
}
bool KolbooStore::stageAudio(const QString& input, const WaveSource& format, const QString& dest,
                             bool move, const std::function<bool()>& cancelled) {
    if (!move || !format.canonical)
        return convertWave(input, format, dest, cancelled);
    if (QFileInfo(input).isSymLink())
        return false;
    // Link only transferred files with no other owners in the source library.
    if (unshared(input) && linkCopy(input, dest))
        return true;
    // Across volumes the byte-identical playback copy becomes the original
    // too. Flush the data before the journal can allow removal of the source.
    if (!convertWave(input, format, dest, cancelled))
        return false;
    QFile staged(dest);
    if (staged.open(QIODevice::ReadWrite | QIODevice::ExistingOnly) && syncContents(staged))
        return true;
    staged.close();
    QFile::remove(dest);
    return false;
}

bool KolbooStore::move(const QList<QJsonObject>& rows, int& moved,
                       const std::function<bool()>& cancelled) {
    const auto folder = history_.root_ + "/kolboo-originals";
    QList<QJsonObject> files;
    QSqlQuery journal(history_.db_);
    if (!journal.prepare("SELECT signature FROM kolboo_moves WHERE source=? AND pending"))
        return false;
    for (const auto& row : rows) {
        if (!row.contains("signature"))
            continue;
        const auto base = row["folder"].toString(), name = row["recording"].toString();
        const auto dir = base + "/recordings", input = dir + "/" + name + ".wav";
        const auto key = sourceId(base, name), archive = archivePath(key);
        const auto expected = QByteArray::fromHex(row["signature"].toString().toLatin1());
        if (archive.isEmpty() || !validName(name) || row["source"] != key ||
            !safeChild(QFileInfo(dir), QFileInfo(input)) ||
            (files.isEmpty() && !privateDirectory(folder)))
            return false;
        journal.bindValue(0, key);
        if (!journal.exec() || !journal.next() || journal.value(0).toByteArray() != expected)
            return false;
        journal.finish();
        // Reuse an exact recording in Kol, even if its source volume did
        // not support hard links. Keep nonstandard originals byte-for-byte.
        const bool exact = row["canonical"].toBool();
        const auto from = exact ? history_.audioPath(row["id"].toString()) : input;
        if (!copyVerified(from, archive, expected, cancelled, exact || unshared(input)))
            return false;
        files.append(row);
    }
    if (files.isEmpty())
        return true;
    if (!syncFolder(folder))
        return false;
    // On interruption either (or both) paths are valid. The committed journal
    // allows a retry without importing another copy of the transcript.
    for (const auto& row : files) {
        const auto dir = row["folder"].toString() + "/recordings";
        const auto input = dir + "/" + row["recording"].toString() + ".wav";
        const auto expected = QByteArray::fromHex(row["signature"].toString().toLatin1());
        if (!safeChild(QFileInfo(dir), QFileInfo(input)) || signature(input, cancelled) != expected ||
            interrupted(cancelled) || !QFile::remove(input))
            return false;
        ++moved;
    }
    if (!history_.db_.transaction())
        return false;
    auto rollback = qScopeGuard([&] { history_.db_.rollback(); });
    for (const auto& row : files)
        if (!history_.exec("UPDATE kolboo_moves SET pending=0 WHERE source=?",
                           {row["source"].toString()}))
            return false;
    if (!history_.db_.commit())
        return false;
    rollback.dismiss();
    return true;
}
QJsonObject KolbooStore::moved() const {
    QSqlQuery q(history_.db_);
    if (!q.exec("SELECT count(*),coalesce(sum(size),0) FROM kolboo_moves") || !q.next())
        return {};
    return {{"files", q.value(0).toInt()}, {"bytes", q.value(1).toLongLong()}};
}
bool KolbooStore::forgetLast(const QString& id) {
    QSqlQuery q(history_.db_);
    q.prepare(
        R"(SELECT e.source FROM kolboo_entries e JOIN kolboo_moves m ON m.source=e.source WHERE e.id=?
        AND NOT EXISTS(SELECT 1 FROM kolboo_entries b JOIN dictations d ON b.id=d.id
            WHERE b.source=e.source AND b.id<>e.id AND d.keepAudio))");
    q.addBindValue(id);
    if (!q.exec())
        return false;
    if (!q.next())
        return true;
    const auto key = q.value(0).toString(), archive = archivePath(key);
    q.finish();
    if (archive.isEmpty() || (QFileInfo::exists(archive) && !QFile::remove(archive)))
        return false;
    return history_.exec("DELETE FROM kolboo_moves WHERE source=?", {key});
}

QString KolbooStore::restore(QJsonObject& report, const std::function<bool()>& cancelled,
                             const std::function<void(int, int, QString)>& progress) {
    QSqlQuery q(history_.db_);
    if (!q.exec("SELECT source,folder,name,signature FROM kolboo_moves"))
        return "Cannot read the list of moves.";
    struct Target {
        QString key, folder, name;
        QByteArray signature;
    };
    QList<Target> targets;
    while (q.next())
        targets.push_back({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
                           q.value(3).toByteArray()});
    q.finish();
    int returned = 0, skipped = 0;
    // Copy and verify outside the write transaction. Commit one directory
    // barrier and one SQLite transaction per bounded batch.
    for (int start = 0; start < targets.size() && !interrupted(cancelled); start += 128) {
        QList<Target> ready;
        QSet<QString> folders;
        const int end = std::min<int>(start + 128, targets.size());
        for (int i = start; i < end; ++i) {
            if (interrupted(cancelled))
                break;
            if (progress && i % 16 == 0)
                progress(i, targets.size(), "Returning recordings");
            const auto& row = targets.at(i);
            const auto archive = archivePath(row.key);
            const auto dir = row.folder + "/recordings";
            const auto target = dir + "/" + row.name + ".wav";
            if (archive.isEmpty() || !validName(row.name) || sourceId(row.folder, row.name) != row.key ||
                QFileInfo(row.folder).canonicalFilePath() != row.folder || QFileInfo(dir).isSymLink() ||
                !QFileInfo(dir).isDir() || !copyVerified(archive, target, row.signature, cancelled)) {
                ++skipped;
                continue;
            }
            ready.append(row);
            folders.insert(dir);
        }
        if (ready.isEmpty())
            continue;
        for (const auto& dir : folders)
            if (!syncFolder(dir))
                return "Cannot confirm the originals are saved. Try again.";
        QList<Target> verified;
        for (const auto& row : ready) {
            if (interrupted(cancelled))
                break;
            const auto dir = row.folder + "/recordings";
            const auto target = dir + "/" + row.name + ".wav";
            if (!safeChild(QFileInfo(dir), QFileInfo(target)) ||
                signature(target, cancelled) != row.signature) {
                ++skipped;
                continue;
            }
            verified.append(row);
        }
        if (!history_.db_.transaction())
            return "The library is busy. Try again.";
        auto rollback = qScopeGuard([&] { history_.db_.rollback(); });
        for (const auto& row : verified) {
            const auto archive = archivePath(row.key);
            // Keep the imported words. Remove local playback copies only after the
            // exact source bytes are back. Never replace a newer Kolboo recording.
            q.prepare("SELECT id FROM kolboo_entries WHERE source=?");
            q.addBindValue(row.key);
            if (!q.exec())
                return "Could not find imported recordings.";
            QStringList ids;
            while (q.next())
                ids << q.value(0).toString();
            q.finish();
            for (const auto& id : ids) {
                if (!history_.exec("UPDATE dictations SET keepAudio=0 WHERE id=?", {id}) ||
                    !history_.applyPrivacy(id))
                    return "Could not finish returning audio. Retry when files are closed.";
            }
            if ((QFileInfo::exists(archive) && !QFile::remove(archive)) ||
                !history_.exec("DELETE FROM kolboo_moves WHERE source=?", {row.key}))
                return "Could not finish the move. Retry when files are closed.";
            ++returned;
        }
        if (!history_.db_.commit())
            return "Cannot save the list of returned recordings. Try again.";
        rollback.dismiss();
    }
    report = {{"restored", returned}, {"blocked", skipped}, {"cancelled", interrupted(cancelled)}};
    return {};
}
} // namespace kol
