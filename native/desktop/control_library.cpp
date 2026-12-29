#include "control.h"
#include "core/history.h"
#include "core/profiles.h"
#include "ipc/channel.h"
#include "meetings/store.h"
#include "workbench.h"
#include "runtime.h"
#include <QDateTime>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <deque>

namespace kol {
namespace {
// Match the desktop merge order for equal timestamps, and preserve each
// store's own secondary ordering. IDs can repeat across collections.
const QStringList sources{"shared", "meeting", "history", "file", "youtube"};
bool enabled(const QString& source, const QJsonObject& prefs) {
    if (source == "history")
        return true;
    if (source != "meeting" && workbenchPath().isEmpty()) return false;
    return prefs[source == "shared"    ? "featureShared"
                 : source == "meeting" ? "featureMeetings"
                 : source == "file"    ? "featureFiles"
                                       : "featureYouTube"]
        .toBool();
}

// Called in an isolated worker or the standalone CLI, never on the tray
// thread. The same workbench adapter owns the file and shared schemas.
QJsonObject fetch(Workbench& engine, const QString& action, const QJsonObject& params) {
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    auto result = std::make_shared<QJsonObject>();
    engine.request(action, params,
                   [result, wait = QPointer<QEventLoop>(&loop)](const QJsonObject& value) {
                       *result = value;
                       if (wait)
                           wait->quit();
                   });
    if (result->isEmpty()) {
        timer.start(60000);
        loop.exec();
    }
    return result->isEmpty() ? problem("File library didn't respond. Check the local workbench.")
                             : *result;
}

QJsonObject cursor(const QJsonObject& row) {
    return subset(row, {"id", "started", "scope"});
}

QJsonObject list(const QString& root, const QJsonObject& prefs, const QJsonObject& args, bool content) {
    const auto selected = args["source"].toString();
    const auto order = args["order"].toString("newest");
    const auto offset = args.value("offset").toInteger(0);
    const auto limit = args.value("limit").toInteger(50);
    const bool reverse = order == "oldest";
    auto before = args["before"].toObject();
    if (offset < 0 || offset > 10000 || limit < 1 || limit > 100)
        return problem(
            "Choose offset 0 to 10000 and limit 1 to 100. Use the next cursor for deeper pages.");
    if (order != "newest" && !reverse)
        return problem("Use newest or oldest order.");
    if (!before.isEmpty() && (reverse || offset))
        return problem("Use --before with newest order and no offset.");
    if (!selected.isEmpty() && !sources.contains(selected))
        return problem("Choose history, meeting, file, youtube or shared.");
    auto filters = args["filters"].toObject();
    for (const auto* key : {"status", "model", "provider"})
        if (args.contains(key))
            filters[key] = args[key];
    if (args["search"].toString().size() > 256)
        return problem("Search for at most 256 characters.");
    for (const auto* key : {"from", "to"}) {
        if (!args.contains(key))
            continue;
        auto date = QDate::fromString(args[key].toString(), Qt::ISODate);
        if (!date.isValid())
            return problem("Use a local YYYY-MM-DD date.");
        const bool end = QString(key) == "to";
        filters[end ? "until" : "from"] = date.addDays(end ? 1 : 0).startOfDay().toMSecsSinceEpoch();
    }
    if (filters.contains("from") && filters.contains("until") &&
        filters["from"].toInteger() >= filters["until"].toInteger())
        return problem("The end date must be on or after the start date.");
    const auto include = filters.take("sources").toArray();
    for (const auto& value : include)
        if (!sources.contains(value.toString()))
            return problem("Invalid library source.");
    QList<QJsonObject> all;
    QJsonArray skipped;
    History history(root);
    MeetingStore meetings(root);
    Workbench workbench;
    for (const auto& source : sources) {
        if ((!selected.isEmpty() && selected != source) ||
            (!include.isEmpty() && !include.contains(source)))
            continue;
        if (!enabled(source, prefs)) {
            if (!selected.isEmpty() || !include.isEmpty())
                return problem("Enable this library in Settings → Features first.");
            skipped.append(source);
            continue;
        }
        if (source == "history") {
            if (!QFileInfo::exists(root + "/dictations.sqlite3"))
                continue;
            if (!history.openReadOnly(prefs, QDateTime::currentMSecsSinceEpoch()))
                return problem("Cannot read the dictation library.");
        }
        if (source == "meeting") {
            if (!meetings.exists())
                continue;
            if (!meetings.open(true))
                return problem("Cannot read the meeting library.");
        }
        std::deque<QJsonObject> rows;
        auto after = before[source].toObject();
        for (;;) {
            QJsonObject request{
                {"feed", true}, {"search", args["search"]}, {"filters", filters}, {"before", after}};
            QJsonArray batch;
            if (source == "history")
                batch = history.page(args["search"].toString(), 0, 50, request);
            else if (source == "meeting")
                batch = meetings.page(request);
            else {
                const bool shared = source == "shared";
                if (shared)
                    request["action"] = "list";
                else
                    request["kind"] = source;
                const auto response = fetch(workbench, shared ? "library" : "libraryFiles", request);
                if (!response["ok"].toBool())
                    return response;
                batch = response["data"].toArray();
            }
            for (const auto& entry : batch) {
                auto row = entry.toObject();
                if (!row.contains("started"))
                    row["started"] = row["created"];
                if (!content)
                    row = subset(row, {"id", "scope", "started", "created", "revision", "status",
                                       "provider", "model", "seconds", "bytes", "words", "hasAudio",
                                       "keepText", "archived", "imported", "importedMode", "version"});
                row["source"] = source;
                rows.push_back(row);
                if (reverse && qsizetype(rows.size()) > offset + limit + 1)
                    rows.pop_front();
            }
            if (batch.size() < 50 || (!reverse && qsizetype(rows.size()) > offset + limit))
                break;
            const auto next = cursor(rows.back());
            if (next == after || !next.contains("id"))
                return problem("Library cursor did not advance. Refresh and retry.");
            after = next;
        }
        for (const auto& row : rows)
            all.append(row);
    }
    std::stable_sort(all.begin(), all.end(), [](const QJsonObject& a, const QJsonObject& b) {
        return a["started"].toInteger() > b["started"].toInteger();
    });
    if (reverse)
        std::reverse(all.begin(), all.end());
    QJsonArray items;
    for (qsizetype i = 0; i < all.size() && i < offset + limit; ++i) {
        const auto& row = all.at(i);
        if (i >= offset)
            items.append(row);
        before[row["source"].toString()] = cursor(row);
    }
    QJsonObject page{
        {"items", items}, {"order", order}, {"disabled", skipped}, {"more", all.size() > offset + limit}};
    if (all.size() > offset + limit) {
        if (reverse)
            page["nextOffset"] = offset + limit;
        else
            page["next"] = before;
    }
    return ok(page);
}

QJsonObject readText(const QString& root, const QJsonObject& prefs, const QJsonObject& args) {
    const auto id = args["id"].toString(), source = args["source"].toString(),
               field = args["field"].toString("text");
    if (!sources.contains(source))
        return problem("Choose history, meeting, file, youtube or shared.");
    if (!enabled(source, prefs))
        return problem("Enable this library in Settings → Features first.");
    QString text;
    if (source == "history") {
        if (!QStringList{"raw", "edited", "cleaned", "text"}.contains(field))
            return problem("Choose text, raw, edited or cleaned.");
        History history(root);
        if (!history.openReadOnly(prefs, QDateTime::currentMSecsSinceEpoch()))
            return problem("No readable dictation history.");
        const auto row = history.get(id);
        if (row["archived"].toBool()) return problem("Dictation unavailable.");
        if (row.isEmpty())
            return problem("Dictation unavailable. It may have expired or been deleted.");
        if (!row["keepText"].toInt())
            return problem("Text was not retained or has expired. Check history info for audio.");
        text = row[field].toString();
    } else if (source == "meeting") {
        if (field != "text" && field != "timestamps" && field != "notes")
            return problem("Choose text, timestamps or notes.");
        MeetingStore meetings(root);
        if (!meetings.exists() || !meetings.open(true))
            return problem("No readable meeting library.");
        if (field == "notes")
            text = meetings.detail(id)["notes"].toString();
        else {
            QString error;
            text = meetings.text(id, field == "timestamps", error);
            if (!error.isEmpty())
                return problem(error);
        }
    } else {
        if (field != "text")
            return problem("Choose text. Use files export or shared export for original JSON.");
        Workbench engine;
        auto request = subset(args, {"id", "scope", "source"});
        // Retrieve the original in bounded chunks. Window previews elide long text.
        for (;;) {
            request["offset"] = text.size();
            const auto response = fetch(engine, "selection", request);
            if (!response["ok"].toBool())
                return response;
            const auto page = response["data"].toObject();
            const auto chunk = page["text"].toString();
            text += chunk;
            if (!page["more"].toBool())
                break;
            if (chunk.isEmpty() || text.size() > 64 * 1024 * 1024)
                return problem("Use the source's export command for very large results.");
            request["revision"] = page["revision"];
        }
    }
    if (text.isEmpty())
        return problem("No saved text for this selection. Check the source, status and requested field.");
    return ok(text);
}
} // namespace

QJsonObject readLibrary(const QString& root, const QJsonObject& prefs, const QJsonObject& options) {
    const auto name = options["name"].toString();
    const auto args = options["params"].toObject();
    if (name == "library.list")
        return list(root, prefs, args, options["content"].toBool());
    const auto result = readText(root, prefs, args);
    if (!result["ok"].toBool())
        return result;
    const auto text = result["data"].toString(), search = args["search"].toString();
    auto start = args["offset"].toInteger(0);
    auto length = args["limit"].toInteger(text.size());
    if (start < 0 || start > text.size() || length < 1)
        return problem("Choose a valid text offset and positive length.");
    if (!search.isEmpty()) {
        start = text.indexOf(search, start, Qt::CaseInsensitive);
        if (start < 0)
            return problem("No matching text at or after this offset.");
    }
    length = qMin<qint64>(length, text.size() - start);
    if (start && start < text.size() && text.at(start).isLowSurrogate())
        --start;
    if (length && text.at(start + length - 1).isHighSurrogate())
        ++length;
    const auto excerpt = text.mid(start, length);
    QJsonObject output{{"id", args["id"]},     {"source", args["source"]},
                       {"offset", start},      {"length", excerpt.size()},
                       {"total", text.size()}, {"more", start + excerpt.size() < text.size()}};
    if (name == "library.export") {
        QFile file(args["output"].toString());
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly,
                       QFileDevice::ReadOwner | QFileDevice::WriteOwner))
            return problem("Choose a new local file in a writable directory.");
        const auto bytes = excerpt.toUtf8();
        if (file.write(bytes) != bytes.size() || !file.flush()) {
            file.remove();
            return problem("The export could not be saved.");
        }
        output["bytes"] = bytes.size();
        output["output"] = file.fileName();
    } else {
        output["text"] = excerpt;
        if (name == "library.read" && frame(output).size() > responseLimit - 1024)
            return problem(
                "Use --offset and --limit for a smaller selection or library export for the full text.");
    }
    return ok(output);
}
} // namespace kol
