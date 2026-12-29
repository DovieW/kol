#include "control.h"
#include "control_settings.h"
#include "core/management.h"
#include "desktop.h"
#include <QApplication>
#include <QClipboard>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

namespace kol {
namespace {
// The UI receives complete models. The CLI accepts content only through
// specific operations and never needs a private window snapshot.
QJsonObject jobStatus(const QJsonObject& state) {
    auto data =
        subset(state, {"state", "windowOpen", "meetingRecording", "canStart", "capacity", "busy",
                       "importing", "recording", "warm", "startup", "test", "comparing", "pasteMode",
                       "pasteStatus", "overlayDesktopWarning", "lastPasteFailure", "canSend", "id", "version"});
    QJsonArray jobs;
    for (const auto& entry : state["jobs"].toArray()) {
        auto row = entry.toObject();
        row.remove("detail");
        row.remove("message");
        jobs.append(row);
    }
    data["jobs"] = jobs;
    return data;
}
QJsonObject safeRoute(QJsonObject route, bool content) {
    if (!content)
        route.remove("app");
    return route;
}
} // namespace

void Desktop::control(const QJsonObject& options, const Reply& reply) {
    const auto name = options["name"].toString();
    if (const auto e = validateControl(name, options); !e.isEmpty())
        return reply(problem(e));
    const auto command = operations().value(name).route;
    const bool content = options["content"].toBool();
    auto args = options["params"].toObject();
    if (command == "preferences") {
        if (options["apply"].toBool() && (importing_ || updating_))
            return reply(problem("Finish the transfer or update first."));
        for (const auto* flag : {"content", "apply", "confirm"})
            args[flag] = options[flag];
        auto response = settingsCommand(
            settings_, name.mid(9), args,
            [this](const QJsonObject& patch) {
                const auto error = configure(patch);
                if (server_.hasWindow())
                    server_.notify("settings", snapshot());
                return error;
            },
            true);
        if (name == "settings.explain" && response["ok"].toBool()) {
            auto data = response["data"].toObject();
            auto resolution = data["resolution"].toObject();
            auto prefs = settings_.effective();
            prefs["device"] = resolution["device"];
            prefs["micFallback"] = resolution["micFallback"];
            QString automatic;
            const auto order =
                Capture::candidates(deviceSnapshot()["devices"].toArray(), prefs, &automatic);
            resolution["microphoneOrder"] = QJsonArray::fromStringList(order);
            resolution["automaticMic"] = automatic;
            resolution["firstAvailable"] = order.value(0);
            data["resolution"] = resolution;
            response["data"] = data;
        }
        return reply(response);
    }
    if (name == "queue.result") {
        const auto id = args["id"].toString();
        for (const auto& item : jobStatus(status())["jobs"].toArray()) {
            auto job = item.toObject();
            if (job["id"] == id) {
                job["finished"] = false;
                job["route"] = safeRoute(routes_.value(id), content);
                return reply(ok(job));
            }
        }
        for (const auto& item : std::as_const(recentJobs_)) {
            auto job = item.toObject();
            if (job["id"] == id) {
                for (const auto* key : {"route", "delivery", "lastFailure"})
                    if (job.contains(key))
                        job[key] = safeRoute(job[key].toObject(), content);
                job["outcome"] = history_.outcome(id);
                return reply(ok(job));
            }
        }
    }
    if (command == "library" || name == "history.info" || name == "queue.result") {
        auto* watcher = new QFutureWatcher<QJsonObject>(this);
        connect(watcher, &QFutureWatcher<QJsonObject>::finished, this, [watcher, reply, name] {
            watcher->deleteLater();
            const auto result = watcher->result();
            if (name != "library.copy" || !result["ok"].toBool())
                return reply(result);
            const auto text = result["data"].toObject()["text"].toString();
            auto* clipboard = QApplication::clipboard();
            clipboard->setText(text);
            reply(clipboard->text() == text ? ok() : problem("Couldn't copy the selected text."));
        });
        watcher->setFuture(QtConcurrent::run([root = root_, name, options, prefs = settings_.values()] {
            if (name.startsWith("library."))
                return readLibrary(root, prefs, options);
            Settings settings(root);
            if (const auto error = settings.load(); !error.isEmpty())
                return problem(error);
            return localControl(name, options, root, settings);
        }));
        return;
    }
    const auto trace = [&] {
        return QJsonObject{{"recording", safeRoute(lastRoute_, content)},
                           {"delivery", safeRoute(lastDelivery_, content)},
                           {"lastFailure", safeRoute(lastFailure_, content)},
                           {"paste", input_.status()}};
    };
    if (command == "trace")
        return reply(ok(trace()));
    if (name == "update.source" && (updating_ || !updateAction_.isEmpty()))
        return reply(problem("Wait until the current update has finished."));
    if (command == "local" || command == "doctor" || command == "schema") {
        auto result = localControl(name, options, root_, settings_);
        if (result["ok"].toBool() && (name == "doctor.status" || name == "organization.reporting")) {
            auto data = result["data"].toObject();
            data["running"] = true;
            data["diagnosticsMessage"] = lastReport_;
            data["health"] = healthState_;
            data["credentials"] = credentialHealth_;
            if (name == "doctor.status") {
                data["trace"] = trace();
                data["status"] = jobStatus(status());
                data["shortcuts"] = keys_.status();
                data["build"] = updateStatus();
            }
            result["data"] = data;
        }
        return reply(result);
    }
    if (command == "devices.list") {
        auto data = deviceSnapshot();
        data["active"] = activeMic_;
        data["startup"] = startup_;
        data["testing"] = dictation_.testing();
        data["lastBenchmark"] = lastTest_;
        return reply(ok(data));
    }
    if (command == "shortcuts.status")
        return reply(ok(keys_.status()));
    if (command == "meeting.status" && !settings_.effective()["featureMeetings"].toBool())
        return reply(problem("Meetings are disabled."));
    if (command == "meeting.status")
        return reply(ok(meeting_ ? meeting_->status() : QJsonObject{}));
    if (command == "migration.status")
        return reply(ok(QJsonObject{{"busy", bool(importStop_)}, {"progress", importProgress_}}));
    if (command == "enter") {
        if (!canEnter_ || !dictation_.capturing() || dictation_.id() != args["id"].toString())
            return reply(problem("This recording has no Enter choice. Check queue status."));
        enterClicked_ = true;
        enterRules_.toggle(enterClock_.elapsed());
        applyEnterDecision();
        return reply(ok(safeRoute(lastRoute_, content)));
    }
    if (command == "onboard") {
        if (!idleForProviderChange())
            return reply(problem("Finish active work before completing setup."));
        if (const auto e = configure({{"onboarded", true}}); !e.isEmpty())
            return reply(problem(e));
        server_.notify("settings", snapshot());
        return reply(ok());
    }
    if (command == "quit") {
        if (!idleForProviderChange() || workbench_.busy() || updating_)
            return reply(problem("Finish active work before quitting."));
        reply(ok(QJsonObject{{"requested", true}, {"windowOpen", server_.hasWindow()}}));
        QTimer::singleShot(0, this, &Desktop::quit);
        return;
    }
    if (command == "record") {
        if (args.contains("dictationId") && args["dictationId"] != dictation_.id())
            return reply(problem("The active dictation changed. Check queue status."));
        const auto op = args["command"].toString();
        if (dictation_.capturing() && QStringList{"toggle", "send", "stop", "ruleStop", "reverseRule"}.contains(op))
            stopTriggers_[dictation_.id()] = "cli/" + op;
        const auto error = action(op, Dictation::Mode::Test, "cli");
        return reply(error.isEmpty() ? ok(jobStatus(status())) : problem(error));
    }
    if (command == "status") {
        auto data = jobStatus(status());
        data["canToggleEnter"] = canEnter_ && dictation_.capturing();
        data["activeMic"] = activeMic_;
        QJsonArray recent;
        for (const auto& item : std::as_const(recentJobs_))
            recent.append(subset(item.toObject(), {"id", "endedAt", "status", "finished", "cancelled"}));
        data["recent"] = recent;
        data["route"] = safeRoute(lastRoute_, content);
        return reply(ok(data));
    }
    if (name.startsWith("shared."))
        args["action"] = name.mid(7);
    if (command == "workbench.forms") {
        args["kind"] = name.mid(6);
        args["apply"] = options["apply"];
        args["content"] = content;
    }
    if (name == "files.compare" && args["local"].toBool())
        args["confirmed"] = true;
    if (options["confirm"].toBool() &&
        (command.startsWith("workbench.") || command.startsWith("meeting.") ||
         command == "history.delete" || command == "import.restore"))
        args["confirmed"] = true;

    // Only the registered method can cross into the desktop handler. The
    // CLI supplies data for it, never a second command or a window ticket.
    route(command, args, true, [this, reply, command, content](const QJsonObject& response) {
        if (!response["ok"].toBool())
            return reply(response);
        if (command == "update.status") {
            auto state = response["data"].toObject();
            state["source"] = releaseSource(root_, content);
            return reply(ok(state));
        }
        if (command == "provider.add" || command == "organization.defaults" ||
            command == "catalog.refresh") {
            if (server_.hasWindow())
                server_.notify("settings", snapshot());
            return reply(ok());
        }
        if (command == "history.edit" || command == "history.delete" || command == "history.archive")
            server_.notify("history");
        if (command == "browser.addRule") {
            const auto error = response["data"].toObject()["error"].toString();
            if (!error.isEmpty())
                return reply(problem(error));
        }
        if (!content && (command == "meeting.start" || command == "meeting.finish") &&
            response["data"].isObject())
            return reply(
                ok(subset(response["data"].toObject(), {"id", "status", "version", "bytes", "created"})));
        reply(response);
    });
}
} // namespace kol
