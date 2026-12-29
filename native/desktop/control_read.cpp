#include "control.h"
#include "core/deployment.h"
#include "control_settings.h"
#include "core/history.h"
#include "core/import.h"
#include "core/management.h"
#include "core/profiles.h"
#include "core/settings.h"
#include "ipc/channel.h"
#include "platform/shortcuts.h"
#include "runtime.h"
#include <QDateTime>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>

namespace kol {
namespace {
int typingSpeed(const QString& root) {
    return qBound(1, QSettings(root + "/stats.ini", QSettings::IniFormat).value("wpm", 50).toInt(), 999);
}
QJsonObject reporting(const QString& root, const QJsonObject& prefs) {
    const auto provider = managedProvider(prefs);
    const auto errorID = prefs["diagnosticsProvider"].toString();
    const auto url = managementUrl(provider, "health");
    const auto id = provider["id"].toString();
    return {{"provider", provider["id"]},
            {"domain", QUrl(url).host()},
            {"sharing", sharingStats(root, provider)},
            {"wpm", typingSpeed(root)},
            {"pending", !prefs["pendingEnrollment"].toObject().isEmpty()},
            {"diagnostics", !url.isEmpty() && !errorID.isEmpty() && errorID == provider["id"]},
            {"diagnosticsProvider", errorID},
            {"lastHealth", lastReportResult(root, id, "health")},
            {"lastDiagnostics", lastReportResult(root, id, "diagnostics")}};
}
} // namespace

QJsonObject readStats(const QString& root, const QJsonObject& prefs, const QJsonObject& options) {
    auto filters = options;
    for (auto name : {"from", "to"})
        if (!options[name].toString().isEmpty() &&
            !QDate::fromString(options[name].toString(), Qt::ISODate).isValid())
            return problem("Use real local dates in YYYY-MM-DD format.");
    if (!filters.contains("days"))
        filters["days"] = options.contains("from") || options.contains("to") ? 0 : 30;
    for (auto key : {"source", "length", "week"}) {
        const int n = options[key].toInt(0);
        if (n < 0 || n > (QString(key) == "length" ? 3 : 2))
            return problem("Unknown statistics filter. See kol schema.");
    }
    if (filters["days"].toInteger() > 36600 || filters["days"].toInteger() < -1 ||
        (filters["days"] == -1 && !filters.contains("from")) ||
        (filters.contains("wpm") && (filters["wpm"].toInt() < 1 || filters["wpm"].toInt() > 999)))
        return problem("Choose a valid date range and a typing speed between 1 and 999.");
    const auto now = QDateTime::currentMSecsSinceEpoch();
    // An empty installation has no database yet. Do not initialize the user's
    // library just to answer a read-only statistics query.
    const bool existing = QFileInfo::exists(root + "/dictations.sqlite3");
    std::unique_ptr<QTemporaryDir> empty;
    if (!existing)
        empty = std::make_unique<QTemporaryDir>();
    History reader(existing ? root : empty->path());
    if (existing ? !reader.openReadOnly(prefs, now) : (!empty->isValid() || !reader.open()))
        return problem("Cannot read dictation history.");
    QHash<QString, QString> legacy;
    if (options["lookupKolboo"].toBool())
        legacy = kolbooSpeechModels(kolbooFolder());
    auto data = reader.stats(now, filters, legacy);
    if (data.isEmpty())
        return problem("Cannot read statistics. Check your date range and history.");
    const auto provider = managedProvider(prefs);
    if (const auto url = managementUrl(provider, "health"); !url.isEmpty()) {
        data["provider"] = provider["id"];
        data["domain"] = QUrl(url).host();
        data["sharing"] = sharingStats(root, provider);
    }
    const int wpm = options["wpm"].toInt(typingSpeed(root));
    data["wpm"] = wpm;
    data["filters"] = filters;
    auto series = data["days"].toArray();
    QJsonObject totals;
    for (int i = 0; i < series.size(); ++i) {
        auto row = series[i].toObject();
        row["saved"] = row["timedCount"].toInt()
                           ? row["timedWords"].toDouble() * 60 / wpm - row["seconds"].toDouble()
                           : 0;
        for (auto it = row.begin(); it != row.end(); ++it)
            if (it.value().isDouble())
                totals[it.key()] = totals.value(it.key()).toDouble() + it.value().toDouble();
        series[i] = row;
    }
    // Keep chart values numeric, but make unknown totals explicit for consumers.
    if (!totals["timedCount"].toInt()) {
        totals["saved"] = QJsonValue::Null;
        totals["seconds"] = QJsonValue::Null;
    }
    if (!totals["withCost"].toInt() && !totals["estimated"].toInt())
        totals["cost"] = QJsonValue::Null;
    for (const auto* key : {"tokens", "input", "output"}) {
        const auto counter = "with" + QString(key).left(1).toUpper() + QString(key).mid(1);
        if (!totals[counter].toInt())
            totals[key] = QJsonValue::Null;
    }
    data["days"] = series;
    data["totals"] = totals;
    return ok(data);
}

QJsonObject localControl(const QString& name, const QJsonObject& options, const QString& root,
                         Settings& settings) {
    const auto prefs = settings.values();
    const auto args = options["params"].toObject();
    if (name == "settings.list")
        return ok(settingsSchema());
    if (name == "profiles.id")
        return ok(QJsonObject{{"id", newId()}});
    if (name == "providers.id") {
        const auto id = customId(args["base"].toString());
        return id.isEmpty() ? problem("Use an HTTPS or loopback base URL without a trailing slash.")
                            : ok(QJsonObject{{"id", id}});
    }
    if (name == "providers.list") {
        QJsonArray custom;
        for (const auto& entry : prefs["customProviders"].toArray()) {
            const auto row = entry.toObject();
            auto provider = subset(
                row, {"id", "source", "speech", "text", "speechModels", "textModels", "imageInput"});
            provider["managed"] = row.contains("work");
            if (options["content"].toBool())
                provider = row;
            custom.append(provider);
        }
        return ok(QJsonObject{
            {"custom", custom},
            {"speech", dictationModels()},
            {"cleanup", writingModels()},
            {"active", subset(settings.effective(), {"provider", "model", "cleanupProvider",
                                                     "cleanupModel", "openaiSource", "groqSource"})}});
    }
    if (name == "diagnostics.recent")
        return ok(Events(root).diagnostics(true));
    if (name == "organization.reporting")
        return ok(reporting(root, prefs));
    if (name == "update.source") {
#ifdef Q_OS_WIN
        if (Deployment::current().externalUpdates)
            return problem("Your software manager controls the update source.");
        const auto e = saveReleaseSource(root, args["url"].toString(), args["reset"].toBool());
        return e.isEmpty() ? ok(releaseSource(root, options["content"].toBool())) : problem(e);
#else
        return problem("Only Windows supports custom release sources.");
#endif
    }
    if (name == "update.status") {
        auto state = releaseStatus(root, prefs);
        state["source"] = releaseSource(root, options["content"].toBool());
        return ok(state);
    }
    if (name == "doctor.status") {
        auto info = releaseStatus(root, prefs);
        return ok(QJsonObject{
            {"build", info},
            {"running", false},
            {"onboarded", prefs["onboarded"]},
            {"reporting", reporting(root, prefs)},
            {"shortcuts", shortcutActions(prefs)},
            {"settings", subset(settings.effective(),
                                {"provider", "model", "activeProfile", "delivery", "protectPasteFocus",
                                 "plasmaPaste", "paste", "startAtLogin", "startupMethod", "cleanup",
                                 "cleanupProvider", "cleanupModel"})}});
    }
    if (name == "stats.typingSpeed") {
        const auto wpm = args["wpm"].toInt();
        if (wpm < 1 || wpm > 999)
            return problem("Choose 1 to 999 WPM.");
        QSettings file(root + "/stats.ini", QSettings::IniFormat);
        file.setValue("wpm", wpm);
        file.sync();
        return file.status() == QSettings::NoError ? ok(QJsonObject{{"wpm", wpm}})
                                                   : problem("Cannot save typing speed.");
    }
    if (name == "stats.sharing") {
        const auto row = managedProvider(prefs);
        if (row.isEmpty() || row["id"] != args["provider"])
            return problem("Check the connected work provider.");
        const auto error = setSharing(root, row, args["enabled"].toBool());
        return error.isEmpty() ? ok(reporting(root, prefs)) : problem(error);
    }
    if (name.startsWith("stats."))
        return readStats(root, prefs, args);
    if (name.startsWith("library."))
        return readLibrary(root, prefs, options);
    if (name == "history.info" || name == "history.usage" || name == "queue.result") {
        History history(root);
        const auto now = QDateTime::currentMSecsSinceEpoch();
        if (!history.openReadOnly(prefs, now)) {
            if (name == "history.usage" && !QFileInfo::exists(root + "/dictations.sqlite3"))
                return ok(QJsonObject{{"bytes", 0}, {"audioDays", 0}, {"textDays", 0}});
            return problem("No readable history. The item may have expired.");
        }
        if (name == "history.usage")
            return ok(history.usage(qBound(0, args["days"].toInt(), 36500), now));
        const auto id = args["id"].toString();
        const auto row = history.get(id);
        if (row["archived"].toBool()) return problem("Dictation unavailable.");
        auto outcome = history.outcome(id);
        if (row.isEmpty() && outcome.isEmpty())
            return problem("Dictation unavailable. It may have expired or been deleted.");
        auto info = subset(row, {"id", "created", "status", "bytes", "keepAudio", "keepText", "hasAudio",
                                 "error", "importedMode", "importedSeconds"});
        if (!options["content"].toBool()) {
            info["hasError"] = !info.take("error").toString().isEmpty();
        }
        info["id"] = id;
        info["textAvailable"] = row["text"].isString() && !row["text"].toString().isEmpty();
        info["model"] = subset(row["request"].toObject(),
                               {"model", "provider", "cleanup", "cleanupProvider", "cleanupModel"});
        info["timing"] = history.timing(id);
        info["outcome"] = outcome;
        if (name == "queue.result") {
            info["finished"] = outcome.isEmpty()
                                   ? QJsonValue(row["status"] == "failed" || row["status"] == "completed")
                                   : outcome.value("finished");
            if (!info.contains("status") && outcome["finished"].toBool())
                info["status"] = outcome["completed"].toBool() ? "completed" : "failed";
        }
        if (options["content"].toBool() && row["hasAudio"].toBool())
            info["audio"] = history.audioPath(id);
        return ok(info);
    }
    return problem("This action needs the running desktop.");
}
} // namespace kol
