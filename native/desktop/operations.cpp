#include "control.h"
#include "control_settings.h"
#include <QJsonArray>
#include <QMap>

namespace kol {
namespace {
QStringList split(const QString& spec) {
    return spec.split(' ', Qt::SkipEmptyParts);
}
QMap<QString, Operation> catalog() {
    QMap<QString, Operation> result;
    // This list is also the IPC allowlist. Never turn a caller-supplied string
    // into a privileged window command, including window.attach and init.
    auto add = [&](QString name, QString route, QString fields, QString effects, QString description) {
        result.insert(name, {route, fields, effects, description});
    };
    const QString read = "keys:array profile global:bool";
    const QString edit = "ifRevision profile global:bool";
    add("settings.list", "schema", "", "offline",
        "Discover desktop settings, scope, limits, and defaults.");
    add("settings.get", "preferences", read, "offline",
        "Read effective settings. Use --global for stored values.");
    add("settings.explain", "preferences", read + " app site browserRule:object", "offline",
        "Trace a desktop app and site through profiles, rules and presets.");
    add("settings.patch", "preferences", "patch:object! " + edit, "offline preview stdin",
        "Pass a JSON patch object. Validate by default or use --apply.");
    add("settings.reset", "preferences", "keys:array! ifRevision", "offline preview",
        "Reset specified global values to the factory defaults.");
    add("settings.inherit", "preferences", "keys:array! ifRevision profile", "offline preview",
        "Remove profile overrides without changing global defaults.");
    add("doctor.status", "doctor", "", "offline",
        "Inspect setup, versions, shortcuts and delivery without transcript content.");
    add("providers.id", "local", "base!", "offline", "Derive the stable ID for a compatible endpoint.");
    add("profiles.id", "local", "", "offline", "Generate an ID for a new profile or preset.");
    add("providers.list", "local", "", "offline",
        "Discover speech and cleanup models and managed provider IDs.");
    add("providers.username", "provider.username", "", "content",
        "Resolve the automatic LiteLLM account ID.");
    add("providers.add", "provider.add",
        "name! base! speech! text! source! imageInput:bool speechModels:array textModels:array "
        "litellm:object",
        "write confirm", "Add a compatible provider without a credential.");
    add("providers.test", "provider.test", "provider! model! source!", "upload confirm",
        "Submit the built-in sample. Charges may apply.");
    add("providers.refresh", "catalog.refresh", "", "network write",
        "Refresh the writing model catalog.");
    add("providers.mods", "mods.status", "", "network", "Check Desktop Mods grants.");
    add("auth.status", "auth.status", "provider!", "wallet", "Check whether a credential is available.");
    add("auth.save", "auth.save", "provider! key! endpoint", "stdin wallet write confirm",
        "Read credential from standard input. Replace the existing entry.");
    add("auth.remove", "auth.remove", "provider!", "wallet delete confirm",
        "Remove the stored provider credential.");
    add("organization.connect", "organization.connect", "url!", "network write confirm",
        "Connect an organization using HTTPS.");
    add("organization.defaults", "organization.defaults", "id!", "write confirm",
        "Return to managed model defaults.");
    add("organization.cancelPending", "organization.cancelPending", "", "write",
        "Stop trying a pending enrollment.");
    add("organization.reporting", "local", "", "offline",
        "Inspect enrollment, health and error reporting choices.");
    add("diagnostics.recent", "diagnostics.recent", "", "offline",
        "Read content-free errors with origin versions.");
    add("diagnostics.send", "diagnostics.send", "provider!", "share confirm",
        "Submit recent errors manually, including previously sent events.");
    for (const auto* tab : {"report", "words", "dictations", "speaking", "saved", "latency",
                            "reliability", "models", "tokens", "cost"})
        add("stats." + QString(tab), "history.stats",
            "days:int from to model source:int length:int week:int lookupKolboo:bool wpm:int", "offline",
            "Read local totals, daily series, models, timing and coverage.");
    add("stats.typingSpeed", "stats.typingSpeed", "wpm:int!", "offline write",
        "Set the saved typing speed in words per minute.");
    add("stats.sharing", "stats.sharing", "provider! enabled:bool!", "offline write",
        "Turn work health and aggregate reports on or off. Enabling requires --confirm.");
    add("update.status", "update.status", "", "offline",
        "Inspect build, channel, rollout, hold and restore state.");
    add("update.source", "local", "url reset:bool", "offline write confirm",
        "Windows stable releases only. Set a trusted HTTPS releases URL or --reset to use GitHub.");
    add("update.check", "update.check", "", "write confirm",
        "Queue an update and restart when idle in the tray.");
    add("update.channel", "update.channel", "channel!", "write",
        "Choose stable or preview unless managed.");
    add("update.rollback", "update.rollback", "", "write confirm",
        "Restore the previous verified installation and hold updates.");
    add("update.resume", "update.resume", "", "write", "Resume updates after a rollback.");
    add("devices.list", "devices.list", "", "",
        "List current and offline microphones, their IDs and effective order.");
    add("devices.forget", "microphone.forget", "id!", "delete confirm",
        "Forget the cached name of an offline microphone. Remove its device and microphones settings first.");
    add("devices.benchmark", "test.formats", "startup:bool", "microphone confirm",
        "Compare formats or measure startup. Check recording status for completion.");
    add("devices.stopTest", "test.end", "", "write", "Stop a microphone test.");
    add("shortcuts.status", "shortcuts.status", "", "", "Inspect assignments and conflicts.");
    add("shortcuts.configure", "shortcuts.configure", "", "permission confirm",
        "Open the OS shortcut configuration when available.");
    add("paste.status", "paste.status", "", "", "Check OS input permissions.");
    add("paste.grant", "paste.grant", "", "permission confirm", "Request OS paste permission.");
    add("paste.revoke", "paste.revoke", "", "permission confirm", "Revoke Kol paste access.");
    add("browser.status", "browser.status", "", "", "Check the connected extension version.");
    add("browser.export", "browser.export", "", "write",
        "Save the extension ZIP, register the helper and open Downloads.");
    add("browser.install", "browser.install", "", "write confirm",
        "Register the local helper with Chrome or Chromium.");
    add("browser.addRule", "browser.addRule", "pattern! autoEnter:bool cleanup:bool model provider",
        "write confirm", "Add a browser-stored site rule through the extension.");
    add("overlay.example", "overlay.example", "open:bool! settings:object stage peaks:array", "write",
        "Open or close the floating preview with optional overlay overrides.");
    add("overlay.levels", "overlay.levels", "", "content", "Read the last saved meter envelope.");
    add("queue.status", "status", "", "", "Inspect active and waiting jobs.");
    add("queue.result", "queue.result", "id!", "offline",
        "Read a job's active state or terminal result. After shutdown, saved metadata is available.");
    add("queue.changeSpeech", "queue.changeSpeech", "id! provider! model! mods:bool", "write confirm",
        "Use the current speech selection for a paused job.");
    add("queue.resolve", "queue.resolve", "id! action!", "write confirm",
        "Retry, skip, cancel, copy, omit an image, or use raw text for one ID.");
    add("recording.command", "record", "command! dictationId", "input confirm",
        "Use hold, start, toggle, quick, ruleStop, reverseRule, stop, send, cancel, test, cool, copy-last or "
        "pasteLast.");
    add("recording.enter", "enter", "id!", "input confirm",
        "Toggle the active recording’s Enter decision.");
    add("recording.trace", "trace", "", "", "Inspect the last shortcut, route, paste stage and failure.");
    add("app.open", "show", "page", "write", "Open a desktop page.");
    add("app.quit", "quit", "", "write confirm", "Quit an idle app.");
    add("app.dismiss", "notice.clear", "", "write", "Dismiss the current notice.");
    add("app.onboard", "onboard", "", "write confirm", "Complete setup with the current choices.");
    const QString page = "search offset:int limit:int before:object filters:object order";
    add("library.list", "library", page + " source from to status provider model", "offline",
        "Merge dictations, meetings, files, YouTube and shared items. Request --content for previews.");
    add("library.read", "library", "id! source! field scope offset:int limit:int search",
        "offline content", "Read saved text, search a transcript or select a range.");
    add("library.export", "library", "id! source! field scope offset:int limit:int search output!",
        "offline content write", "Save the selected text to a new local file.");
    add("library.copy", "library", "id! source! field scope offset:int limit:int search",
        "content input confirm", "Copy the selected text to the system clipboard.");
    add("history.info", "local", "id!", "offline",
        "Read retention, status, timing, error and delivery metadata.");
    add("history.usage", "history.usage", "days:int", "offline",
        "Inspect storage use and retention impact.");
    add("history.archive", "history.archive", "id! archived:bool!", "write",
        "Archive a finished dictation or restore it with archived=false.");
    add("history.edit", "history.edit", "id! text!", "write stdin",
        "Save an edit without changing the original.");
    for (const auto* op : {"play", "reveal"})
        add("history." + QString(op), "history." + QString(op), "id!", "write",
            "Open the saved recording or its folder.");
    add("history.delete", "history.delete", "id!", "delete confirm",
        "Delete a saved dictation and its recording.");
    add("history.retryOnce", "history.retryOnce", "id! provider! model!", "upload confirm",
        "Transcribe again with a one-time model.");
    add("history.retranscribe", "history.retranscribe", "id! provider! model!", "upload confirm",
        "Transcribe again with the selected model.");
    add("history.cleanup", "history.cleanup", "id! field! provider! model!", "upload confirm content",
        "Clean the selected raw, cleaned or edited text.");
    add("migration.status", "migration.status", "", "", "Check the running transfer.");
    add("migration.inspect", "import.inspect", "folder", "content",
        "Inspect importable preferences, providers and counts.");
    add("migration.preview", "import.preview", "options:object!", "content",
        "Preview a selected import including provider choices.");
    add("migration.apply", "import.apply", "options:object! token! confirmKeys:bool", "write confirm",
        "Apply a reviewed import. Key transfer also requires confirmKeys.");
    add("migration.restore", "import.restore", "files:int!", "write confirm",
        "Restore moved recordings, keeping both histories.");
    add("migration.cancel", "import.cancel", "", "write", "Request a safe transfer stop.");
    auto meeting = [&](QString verb, QString fields, QString effects, QString summary) {
        add("meeting." + verb, "meeting." + verb, fields, effects, summary);
    };
    meeting("status", "", "", "Check recording, muting and transcription progress.");
    meeting("list", page, "content", "List meetings.");
    meeting("start", "id title device captions:bool computer:bool provider model", "microphone confirm",
            "Start a meeting or resume by ID. Captions may incur charges.");
    meeting("pause", "id!", "write", "Pause recording.");
    meeting("finish", "id!", "write", "Finish the meeting.");
    meeting("stopTranscription", "id!", "write", "Stop transcribing additional audio.");
    meeting("retry", "id! provider model", "upload confirm", "Transcribe missing audio.");
    meeting("mute", "id! computer:bool muted:bool!", "write", "Mute or unmute a selected source.");
    meeting("detail", "id!", "content", "Read meeting metadata and revisions.");
    meeting("lines", "id! before:int after:int", "content", "Read caption lines with timestamps.");
    meeting("text", "id! timestamps:bool", "content", "Read a full transcript.");
    meeting("edit", "id! title! notes! version:int!", "write stdin",
            "Update meeting title and notes against a version.");
    meeting("revise", "id! position:int! prior! text!", "write stdin",
            "Correct one caption against its prior value.");
    meeting("screenshot", "id!", "permission confirm", "Capture a meeting screenshot.");
    meeting("removeImage", "id! key!", "delete confirm", "Remove a saved screenshot.");
    for (const auto* op : {"play", "reveal"})
        meeting(op, "id! part:int key", "write", "Open meeting media or its folder.");
    meeting("delete", "id!", "delete confirm", "Remove a meeting.");
    add("forms.schema", "workbench.forms", "", "", "Discover the file and YouTube preference schema.");
    for (const auto* kind : {"file", "youtube", "terminal"})
        add("forms." + QString(kind), "workbench.forms", "changes:object reset:array", "preview",
            "Inspect, preview, patch or reset this saved form only.");
    auto files = [&](QString verb, QString fields, QString effects, QString summary) {
        add("files." + verb, "workbench." + verb, fields, effects, summary);
    };
    files("list", "search sourceId offset:int", "content", "Inspect sources, queued jobs and runs.");
    files("completed", "", "content", "List completed runs for comparison.");
    files("providers", "", "network", "Check available workbench providers.");
    files("preview", "input!", "network", "Inspect a YouTube link and obtain a playlist token.");
    files("create", "kind! input! name settings:object! start:bool token first:int last:int",
          "write confirm", "Create file or playlist runs. Starting may upload audio.");
    files("detail", "id!", "content", "Inspect run settings, progress, saved text and revision.");
    files("start", "id!", "upload confirm", "Resume a run.");
    files("restart", "id!", "upload confirm", "Restart a run.");
    files("pause", "id!", "write", "Pause a run.");
    files("pauseAll", "", "write", "Pause all runs.");
    files("duplicate", "id! name", "write", "Duplicate a run.");
    files("rename", "id! name!", "write", "Rename an idle run.");
    files("edit", "id! content! revision!", "write stdin", "Edit TXT without replacing provider JSON.");
    files("delete", "id!", "delete confirm", "Remove an idle run and its files.");
    files("export", "id! output! format! replace:bool", "write content confirm",
          "Export TXT or original JSON.");
    files("compare", "left right firstPath secondPath local:bool access effort rewriteModel serviceTier",
          "content upload confirm",
          "Compare two results with a model. Use --local to avoid provider uploads.");
    auto shared = [&](QString verb, QString fields, QString effects, QString summary) {
        add("shared." + verb, "workbench.library", fields, effects, summary);
    };
    shared("list", page, "content", "List shared transcripts by ID and scope.");
    shared("get", "id! scope offset:int", "content",
           "Read a page of a shared transcript with media metadata.");
    shared("create", "id! document:object! audio mime sha", "write stdin",
           "Store a transcript in the shared library.");
    shared("edit", "id! scope revision:int! title! seq:int text", "write stdin",
           "Correct a shared title or part.");
    shared("delete", "id! scope revision:int!", "delete confirm", "Delete a specific revision.");
    shared("export", "id! scope revision:int! output! file replace:bool", "write content confirm",
           "Export the original JSON or one media attachment.");
    return result;
}

} // namespace
const QMap<QString, Operation>& operations() {
    static const auto table = catalog();
    return table;
}
QJsonObject Operation::describe() const {
    QJsonObject parameters;
    for (auto field : split(fields)) {
        const bool required = field.endsWith('!');
        if (required)
            field.chop(1);
        const auto type = field.section(':', 1, 1);
        parameters[field.section(':', 0, 0)] =
            QJsonObject{{"type", type.isEmpty() ? "string" : type}, {"required", required}};
    }
    const auto flags = split(effects);
    return {{"description", summary},
            {"method", route},
            {"parameters", parameters},
            {"effects", QJsonArray::fromStringList(flags)},
            {"requiresDesktop", !flags.contains("offline")},
            {"requiresContent", flags.contains("content")},
            {"requiresApply", flags.contains("write") || flags.contains("delete") ||
                                  flags.contains("permission") || flags.contains("input") ||
                                  flags.contains("microphone") || flags.contains("upload") ||
                                  flags.contains("share")},
            {"requiresConfirmation", flags.contains("confirm")}};
}
QJsonObject controlSchema() {
    QJsonObject actions;
    const auto& table = operations();
    for (auto it = table.begin(); it != table.end(); ++it)
        actions[it.key()] = it->describe();
    return {{"schemaVersion", 1},
            {"operations", actions},
            {"settings", settingsSchema()},
            {"syntax",
             "kol GROUP ACTION [ID] [--field VALUE ...] [--stdin] [--content] [--apply] [--confirm]"},
            {"input", "--stdin reads one JSON object. For settings patch the object is the patch itself. "
                      "Nested fields use JSON."},
            {"statsFilters",
             QJsonObject{{"days", "0 for all time, 30 by default. Dates use local YYYY-MM-DD."},
                         {"source", QJsonArray{"all", "new", "imported"}},
                         {"length", QJsonArray{"all", "under 30s", "30 to 119s", "120s or longer"}},
                         {"week", QJsonArray{"all", "weekdays", "weekends"}}}},
            {"librarySources", QJsonArray{"history", "meeting", "file", "youtube", "shared"}},
            {"libraryFilters", QJsonArray{"sources", "from", "until", "status", "model", "provider",
                                          "app", "profile", "hasAudio", "imported", "secondsMin",
                                          "secondsMax", "wordsMin", "wordsMax", "bytesMin", "bytesMax"}}};
}
QString validateControl(const QString& name, const QJsonObject& options) {
    const auto it = operations().constFind(name);
    if (it == operations().cend())
        return "Unknown operation. See kol schema.";
    const auto info = it->describe();
    const auto params = info["parameters"].toObject();
    const auto args = options["params"].toObject();
    for (auto entry = args.begin(); entry != args.end(); ++entry) {
        if (!params.contains(entry.key()))
            return "Unknown parameter. See kol " + name.section('.', 0, 0) + " " + name.section('.', 1) +
                   " --help.";
        const auto type = params[entry.key()].toObject()["type"].toString();
        const auto& value = entry.value();
        if (!(type == "string"   ? value.isString()
              : type == "int"    ? value.isDouble() && value.toDouble() == double(value.toInteger())
              : type == "bool"   ? value.isBool()
              : type == "array"  ? value.isArray()
              : type == "object" ? value.isObject()
                                 : false))
            return "Invalid " + entry.key() + ". Expected " + type + ".";
    }
    for (auto field = params.begin(); field != params.end(); ++field)
        if (field.value().toObject()["required"].toBool() && !args.contains(field.key()))
            return "Missing " + field.key() + ". See kol schema.";
    if (info["requiresContent"].toBool() && !options["content"].toBool())
        return "This operation accesses private content. Add --content to request it.";
    const bool localDiff = name == "files.compare" && args["local"].toBool();
    if (info["requiresApply"].toBool() && !options["apply"].toBool() && !localDiff)
        return "This operation has side effects. Add --apply to continue.";
    if (options["apply"].toBool() && !info["requiresApply"].toBool() &&
        !info["effects"].toArray().contains("preview"))
        return "This operation does not take --apply.";
    if (((info["requiresConfirmation"].toBool() && !localDiff) ||
         (name == "stats.sharing" && args["enabled"].toBool())) &&
        !options["confirm"].toBool())
        return "Review this operation's effects with --help, then add --confirm.";
    if (options["preview"].toBool() &&
        (options["apply"].toBool() || !info["effects"].toArray().contains("preview")))
        return "Invalid preview request.";
    if (info["effects"].toArray().contains("stdin") && !options["stdin"].toBool())
        return "Use --stdin to provide a JSON object without putting private values on the command line.";
    return {};
}
} // namespace kol
