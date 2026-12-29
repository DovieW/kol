#include "desktop.h"
#include "core/profiles.h"
#include "platform/files.h"
#include "platform/screen_grab.h"
#include <QDateTime>
#include <QDesktopServices>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSaveFile>
#include <QUrl>
#include <QtConcurrentRun>
#ifdef Q_OS_MACOS
#include <QApplication>
#include <QPermissions>
#endif

namespace kol {
bool Desktop::ensureMeetings() {
    if (meetings_)
        return true;
    auto store = std::make_unique<MeetingStore>(root_);
    if (!store->open() || !store->recover())
        return false;
    meetings_ = std::move(store);
    meeting_ = std::make_unique<MeetingSession>(*meetings_, &settings_);
    connect(meeting_.get(), &MeetingSession::changed, this, [this] {
        const auto state = meeting_->status();
        const bool active = state["transcription"].toObject()["active"].toBool();
        server_.notify("meeting.status", state);
        // A caption or mute update doesn't require rebuilding the main tray or library.
        if (capturingMeeting_ != recordingMeeting()) {
            capturingMeeting_ = recordingMeeting();
            page_ = capturingMeeting_ ? "meeting:" + meeting_->id() : QString{};
            publish();
        }
        if (transcribingMeeting_ && !active && !recordingMeeting())
            server_.notify("history");
        transcribingMeeting_ = active;
    });
    connect(meeting_.get(), &MeetingSession::audioChanged, this, [this] { server_.notify("history"); });
    connect(meeting_.get(), &MeetingSession::closed, this, [this] {
        server_.notify("history");
        const auto warning = meeting_->status()["issue"].toString();
        if (!warning.isEmpty())
            notify(warning);
    });
    connect(meeting_.get(), &MeetingSession::microphone, this, &Desktop::noteMicrophoneUse);
    connect(meeting_.get(), &MeetingSession::meter, this,
            [this](const QJsonObject& levels) { server_.notify("meeting.levels", levels); });
    connect(meeting_.get(), &MeetingSession::line, this,
            [this](const QJsonObject& line) { server_.notify("meeting.line", line); });
    connect(meeting_.get(), &MeetingSession::preview, this, [this](const QString& text) {
        server_.notify("meeting.preview", QJsonObject{{"id", meeting_->id()}, {"text", text}});
    });
    return true;
}

void Desktop::meetingPicture(const QString& id, const Reply& reply) {
    if (takingPicture_ || !recordingMeeting() || id != meeting_->id())
        return reply(problem("Wait for the previous screenshot or resume recording first."));
    if (!requestScreenAccess())
        return reply(problem("Allow screen recording for Kol before taking a screenshot."));
    takingPicture_ = true;
    const auto position = meeting_->position();
    const auto key = newId();
    const auto path = meetings_->image(id, key);
    activeDisplay(this, [this, id, position, key, path, reply](QScreen* display) {
        if (!recordingMeeting() || meeting_->id() != id || path.isEmpty()) {
            takingPicture_ = false;
            return reply(problem("The meeting stopped before capture."));
        }
        grabScreen(
            this, display, {}, [this, id, position, key, path, reply](QImage image, QString error) {
                if (image.isNull() || !error.isEmpty()) {
                    takingPicture_ = false;
                    return reply(problem(error.isEmpty() ? "Couldn’t capture this screen." : error));
                }
                auto* worker = new QFutureWatcher<bool>(this);
                connect(worker, &QFutureWatcher<bool>::finished, this,
                        [this, worker, id, position, key, path, reply] {
                            worker->deleteLater();
                            takingPicture_ = false;
                            if (!worker->result())
                                return reply(
                                    problem("Couldn’t save the screenshot. Check free disk space."));
                            if (!meetings_->attach(id, key, position)) {
                                QFile::remove(path);
                                return reply(problem("Couldn’t attach the screenshot to this meeting."));
                            }
                            const QJsonObject photo{{"id", key},
                                                    {"position", position},
                                                    {"url", QUrl::fromLocalFile(path).toString()}};
                            server_.notify("meeting.picture", QJsonObject{{"id", id}, {"photo", photo}});
                            reply(ok(photo));
                        });
                worker->setFuture(QtConcurrent::run([image = std::move(image), path] {
                    QSaveFile file(path);
                    return file.open(QIODevice::WriteOnly) &&
                           file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
                           image.save(&file, "JPEG", 90) && file.commit();
                }));
            });
    });
}

void Desktop::meetingCommand(const QString& cmd, const QJsonObject& args, const Reply& reply) {
    const auto& prefs = settings_.effective();
    if (!prefs["featureMeetings"].toBool())
        return reply(problem("Enable Meetings in Settings → Features first."));
    if (cmd == "list" && !meetings_ && !MeetingStore(root_).exists())
        return reply(ok(QJsonArray{}));
    if (!ensureMeetings())
        return reply(problem("Couldn’t open the meeting library. Check permissions and free space."));
    auto id = args["id"].toString();
    const bool create = id.isEmpty() && cmd == "start";
    if (!create && cmd != "list" && !validId(id))
        return reply(problem("Select a meeting first."));
    if (cmd == "list" || cmd == "text") {
        auto* worker = new QFutureWatcher<QJsonObject>(this);
        connect(worker, &QFutureWatcher<QJsonObject>::finished, this, [worker, reply] {
            worker->deleteLater();
            reply(worker->result());
        });
        worker->setFuture(QtConcurrent::run([root = root_, cmd, args, id] {
            MeetingStore reader(root);
            if (!reader.open(true))
                return problem("Couldn’t read the meeting library.");
            if (cmd == "list")
                return ok(reader.page(args));
            QString error;
            const auto text = reader.text(id, args["timestamps"].toBool(), error);
            return error.isEmpty() ? ok(text) : problem(error);
        }));
        return;
    }
    if (cmd == "detail") {
        const auto detail = meetings_->detail(id);
        return reply(detail.isEmpty() ? problem("Meeting unavailable.") : ok(detail));
    }
    if (cmd == "lines") {
        const bool forward = args.contains("after");
        return reply(
            ok(meetings_->captions(id, forward, args[forward ? "after" : "before"].toInteger(-1))));
    }
    if (cmd == "start" || cmd == "retry") {
        if (importing_ || dictation_.busy() || !prefs["onboarded"].toBool())
            return reply(problem("Finish setup, import or active dictation first."));
        if (!args["confirmed"].toBool())
            return reply(problem("Confirm the meeting and transcription options first."));
        auto selected = prefs;
        if (cmd == "start" && args.contains("device"))
            selected["device"] = args["device"].toString();
        if (cmd == "retry" || args["captions"].toBool()) {
            for (auto key : {"provider", "model"})
                if (args.contains(key))
                    selected[key] = args[key];
            if (auto error = validateValues(selected); !error.isEmpty())
                return reply(problem(error));
        }
        if (cmd == "retry") {
            const auto error = meeting_->retry(id, selected);
            return reply(error.isEmpty() ? ok(meeting_->status()) : problem(error));
        }
        if (recordingMeeting() || (create && meeting_->working()))
            return reply(problem("Finish the active meeting or stop its transcription first."));
#ifdef Q_OS_MACOS
        QMicrophonePermission permission;
        if (qApp->checkPermission(permission) == Qt::PermissionStatus::Undetermined) {
            qApp->requestPermission(permission, this, [reply](const QPermission& result) {
                reply(problem(result.status() == Qt::PermissionStatus::Granted
                                  ? "Microphone enabled. Start the meeting when ready."
                                  : "Allow microphone access in System Settings."));
            });
            return;
        }
        if (qApp->checkPermission(permission) != Qt::PermissionStatus::Granted)
            return reply(problem("Allow microphone access in System Settings."));
#endif
        // Check again after permission and before opening a draft or a provider
        // connection. A mic can disappear while the setup page is open.
        const auto device = selected["device"].toString();
        const auto inputs = Capture::candidates(Capture::devices(), selected);
        if (!device.isEmpty() && !inputs.contains(device))
            return reply(problem("The selected microphone is unavailable. Choose another input."));
        if (inputs.isEmpty())
            return reply(problem("Connect a microphone or enable one in Settings → Dictation."));
        if (create) {
            id = newId();
            if (!meetings_->create(id, args["title"].toString(), QDateTime::currentMSecsSinceEpoch()))
                return reply(problem("Couldn’t create a draft. Check the title and disk space."));
        }
        audio_.cool();
        example_.closeExample();
        const auto error =
            meeting_->start(id, selected, args["computer"].toBool(), args["captions"].toBool());
        if (!error.isEmpty()) {
            if (create)
                meetings_->erase(id);
            return reply(problem(error));
        }
        return reply(ok(meetings_->detail(id)));
    }
    const bool current = id == meeting_->id();
    if (cmd == "pause" || cmd == "finish" || cmd == "mute" || cmd == "stopTranscription") {
        if (cmd == "finish" && (!current || !recordingMeeting())) {
            if (!meetings_->finishDraft(id))
                return reply(problem("Record some audio before finishing this draft."));
            if (current)
                meeting_->completed();
            server_.notify("history");
            return reply(ok(meetings_->detail(id)));
        }
        if (!current)
            return reply(problem("The active meeting changed."));
        if (cmd == "stopTranscription") {
            meeting_->stopTranscription();
            return reply(ok());
        }
        const auto error = cmd == "mute"
                               ? meeting_->mute(args["computer"].toBool(), args["muted"].toBool())
                               : meeting_->pause(cmd == "finish");
        return reply(error.isEmpty() ? ok() : problem(error));
    }
    if (cmd == "edit") {
        const auto version = args["version"].toInt(-1);
        if (!meetings_->edit(id, args["title"].toString(), args["notes"].toString(), version))
            return reply(problem(
                "Couldn’t save notes. Check the title, note length and whether the draft changed."));
        return reply(ok(version + 1));
    }
    if (cmd == "revise")
        return reply(meetings_->revise(id, args["position"].toInteger(-1), args["prior"].toString(),
                                       args["text"].toString())
                         ? ok()
                         : problem("Couldn’t save this caption. Reopen the meeting and try again."));
    if (cmd == "screenshot" && !prefs["featureScreenshots"].toBool())
        return reply(problem("Screenshots are disabled."));
    if (cmd == "screenshot")
        return meetingPicture(id, reply);
    if (cmd == "removeImage" && args["confirmed"].toBool())
        return reply(meetings_->removeImage(id, args["key"].toString())
                         ? ok()
                         : problem("Couldn’t remove this screenshot."));
    if (cmd == "play" || cmd == "reveal") {
        const auto path = args.contains("key") ? meetings_->image(id, args["key"].toString())
                                               : meetings_->wave(id, args["part"].toInt());
        if (!QFileInfo(path).isFile())
            return reply(problem("This meeting file is unavailable."));
        const bool opened =
            cmd == "reveal" ? revealFile(path) : QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        return reply(opened ? ok() : problem("Check the default application for this file."));
    }
    if (cmd == "delete" && args["confirmed"].toBool()) {
        if ((current && meeting_->working()) || takingPicture_)
            return reply(problem("Pause recording and stop transcription before discarding a meeting."));
        if (!meetings_->erase(id))
            return reply(problem("Couldn’t remove all meeting files. Close any players and try again."));
        meeting_->forget(id);
        server_.notify("history");
        return reply(ok());
    }
    reply(problem("Unknown meeting action or missing confirmation."));
}
} // namespace kol
