#include "desktop.h"
#include "ipc/browser.h"
#include "core/import.h"
#include "providers/wallet.h"
#include "providers/mods.h"
#include <QApplication>
#ifdef KOL_KDE_TRAY
#include <KStatusNotifierItem>
#endif
#include <QDesktopServices>
#include <QDateTime>
#include <QClipboard>
#include <utility>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QMetaEnum>
#include <QUrl>
#include <QtConcurrentRun>
#ifdef Q_OS_MACOS
#include <QPermissions>
#endif

namespace kol {
using State = Dictation::State;
using Code = Events::Code;
namespace {
constexpr quint64 lastPaste = ~quint64(0);
QJsonObject checked(const QString& error) {
    return error.isEmpty() ? ok() : problem(error);
}
} // namespace
Desktop::Desktop(const QString& root)
    : settings_(root), history_(root), events_(root), dictation_(history_, provider_), root_(root) {
}
Desktop::~Desktop() {
    quitting_ = true;
    tray_.hide();
    provider_.cancel();
    input_.cancel();
    if (ui_.state() != QProcess::NotRunning) {
        server_.notify("exit");
        if (!ui_.waitForFinished(500)) {
            ui_.terminate();
            ui_.waitForFinished(1000);
        }
    }
    events_.append(Code::Exit);
}
QString Desktop::start(bool trayOnly) {
    if (auto error = settings_.load(); !error.isEmpty())
        return error;
    if (!history_.open() || !history_.recover() ||
        !history_.prune(settings_.values(), QDateTime::currentMSecsSinceEpoch()))
        return "Unable to open the private dictation library. Check permissions, available disk space "
               "and file format.";
    if (!server_.listen(root_))
        return "Unable to start the local session.";
    events_.append(Code::Launch);
    wire();
    setupTray();
    if(extensionMismatch()){
        notice_="Update the Kol extension in Settings → App rules. The last connected version does not match this build.";
        notify(notice_);
    }
    if (settings_.values()["autoCatalog"].toBool())
        refreshCatalog(this, {}, true, [this](QString e) {
            if (e.isEmpty())
                server_.notify("settings", snapshot());
        });
    const auto& prefs = settings_.values();
    overlay_.configure(prefs);
    if (prefs["onboarded"].toBool()) {
        keys_.update(prefs);
        input_.mode(prefs["paste"].toBool() ? prefs["plasmaPaste"].toString() : "standard");
        input_.enable(prefs["paste"].toBool());
    }
    if (!prefs["onboarded"].toBool() && !prefs["sourceChosen"].toBool()) {
        auto *check = new ModsRequest(this);
        check->start({{"op","status"}},[this,check](ModsResult result){
            check->deleteLater();
            if (!result.error.isEmpty() || settings_.values()["sourceChosen"].toBool() ||
                settings_.values()["onboarded"].toBool()) return;
            QJsonObject patch;
            for(QString key:{"openai","groq"}){
                const auto row=result.data["providers"].toObject()[key].toObject();
                if(row["granted"].toBool() && row["configured"].toBool()) patch[key+"Source"]="mods";
            }
            if(!patch.isEmpty() && settings_.update(patch).isEmpty()) server_.notify("settings",snapshot());
        });
    }
    if (!trayOnly || prefs["onboarded"].toBool()) {
        input_.mode(prefs["paste"].toBool() ? prefs["plasmaPaste"].toString() : "standard");
        input_.enable(prefs["paste"].toBool());
        const auto input=input_.status();
        if(input["backend"]=="Wayland" && prefs["paste"].toBool() &&
           !prefs["pasteAsked"].toBool() && !input["pending"].toBool() &&
           !input["ready"].toBool() && settings_.update({{"pasteAsked",true}}).isEmpty())
            input_.grant();
    }
    if (!trayOnly)
        show();
    return {};
}
void Desktop::setupTray() {
    auto icon = appIcon();
    QApplication::setWindowIcon(icon);
    tray_.setIcon(icon);
    tray_.setToolTip("Kol");
    menu_ = std::make_unique<QMenu>();
    menu_->addAction("Show Kol", this, [this] { show(); });
    menu_->addSeparator();
    toggle_ = menu_->addAction("Start dictation", this, [this] { action("toggle"); });
    send_ = menu_->addAction("Stop and send", this, [this] { action("send"); });
    cancel_ = menu_->addAction("Cancel", this, [this] { action("cancel"); });
    menu_->addSeparator();
    menu_->addAction("Copy last text", this, [this] {
        const auto text = history_.lastText();
        if (text.isEmpty()) {
            notify("No saved text yet.");
            return;
        }
        QApplication::clipboard()->setText(text);
    });
    menu_->addAction("Transcribe a file…", this, [this] { show("transcribe"); });
    menu_->addAction("Settings…", this, [this] { show("settings"); });
    menu_->addSeparator();
    menu_->addAction("Quit Kol", this, &Desktop::quit);
#ifdef KOL_KDE_TRAY
    if (QGuiApplication::platformName().startsWith("wayland") &&
        qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':').contains("KDE")) {
        kdeTray_ = std::make_unique<KStatusNotifierItem>();
        kdeTray_->setTitle("Kol");
        kdeTray_->setIconByPixmap(icon);
        kdeTray_->setToolTip(icon, "Kol", {});
        kdeTray_->setStandardActionsEnabled(false);
        kdeTray_->setContextMenu(menu_.release()); // KStatusNotifierItem takes ownership.
        kdeTray_->setIsMenu(false);
        connect(kdeTray_.get(), &KStatusNotifierItem::activateRequested, this,
                [this](bool, const QPoint&) { show({}, kdeTray_->providedToken()); });
        kdeTray_->setStatus(KStatusNotifierItem::Active);
        publish();
        return;
    }
#endif
    tray_.setContextMenu(menu_.get());
    connect(&tray_, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            show();
    });
    connect(&tray_, &QSystemTrayIcon::messageClicked, this, [this] { show(); });
    tray_.show();
    publish();
}
void Desktop::wire() {
    connect(&server_, &Server::request, this, &Desktop::handle);
    connect(&server_, &Server::windowClosed, &workbench_, &Workbench::detach);
    connect(&workbench_, &Workbench::drained, qApp, &QCoreApplication::quit, Qt::QueuedConnection);
    connect(&workbench_, &Workbench::failed, this, &Desktop::notify);
    connect(&workbench_, &Workbench::update, this,
            [this](const QJsonObject& event) { server_.notify("workbench", event); });
    connect(&server_, &Server::windowClosed, this, [this] {
        keys_.setEditing(false);
        if (dictation_.mode() == Dictation::Mode::Test && dictation_.capturing())
            dictation_.stop();
    });
    connect(&ui_, &QProcess::errorOccurred, this, [this](auto error) {
        if (error != QProcess::FailedToStart || quitting_)
            return;
        events_.append(Code::WindowFailed);
        notify("The Kol window is unavailable. Check the installation.");
    });
    connect(&ui_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (quitting_)
            return;
        if (code || status != QProcess::NormalExit) {
            events_.append(Code::WindowFailed);
            notify("The window closed unexpectedly. Dictation is still running.");
        }
    });
    connect(&dictation_, &Dictation::beginCapture, this,
            [this](quint64 token, const QString& device, const QString& path) {
                audio_.start(token, device, path);
                overlay_.state(State::Starting);
                keys_.recording(true);
                publish();
            });
    connect(&dictation_, &Dictation::endCapture, &audio_, &Capture::stop);
    // Simple mode chooses the destination at Stop. Provider and cleanup
    // settings still belong to the recording that started earlier.
    connect(&dictation_, &Dictation::endCapture, this, [this] {
        if (input_.pasteMode != "simple" || dictation_.state() != Dictation::State::Stopping ||
            dictation_.mode() == Dictation::Mode::Test)
            return;
        input_.mark();
        lastApp_ = input_.application();
        if (chromiumApp(lastApp_)) {
            const auto context = siteContext(root_);
            if (context["error"].toBool())
                input_.contextValid = [] { return false; };
            else if (!context["token"].toString().isEmpty())
                input_.contextValid = [this, context] { return siteContext(root_) == context; };
        }
    });
    connect(&audio_, &Capture::received, &dictation_, &Dictation::received);
    connect(&audio_, &Capture::finished, &dictation_, &Dictation::captured);
    connect(&dictation_, &Dictation::preview, &overlay_, &Overlay::preview);
    connect(&provider_, &Provider::preview, this, [this](const QString& text) {
        if (dictation_.state() == State::Cleaning)
            overlay_.preview(text);
    });
    connect(&dictation_, &Dictation::levels, &overlay_, &Overlay::levels);
    connect(&dictation_, &Dictation::levels, this, [this](const Levels& sample) {
        if (!server_.hasWindow())
            return;
        QJsonArray bars;
        for (auto peak : sample.bars)
            bars.append(peak);
        server_.notify("levels", QJsonObject{{"ms", sample.milliseconds()}, {"bars", bars}});
    });
    connect(&dictation_, &Dictation::insert, &input_, &Insertion::paste);
    connect(&dictation_, &Dictation::cancelInsertion, &input_, &Insertion::cancel);
    connect(&input_, &Insertion::finished, this, [this](quint64 tag, const QString& message) {
        if (!message.isEmpty() && input_.pasteMode == "simple") {
            lastPasteFailure_ = input_.status()["lastResult"].toString();
            if (lastPasteFailure_ == "shortcut sent")
                lastPasteFailure_ = "destination changed before Enter";
        }
        if (tag == lastPaste) {
            if (!message.isEmpty())
                notify(message);
        } else
            dictation_.inserted(tag, message);
    });
    connect(&dictation_, &Dictation::changed, this, [this](State state) {
        if (state == State::Starting || state == State::Transcribing || state == State::Copying) {
            if (!notice_.isEmpty()) {
                notice_.clear();
                server_.notify("notice", QString{});
            }
        }
        switch (state) {
        case State::Starting:
            clock_.start();
            events_.append(Code::CaptureStart);
            return;
        case State::Recording:
            events_.append(Code::FirstAudio, clock_.elapsed());
            break;
        case State::Stopping:
            events_.append(Code::Stopped, clock_.elapsed());
            break;
        case State::Transcribing:
            events_.append(Code::Upload);
            break;
        case State::Cleaning:
            events_.append(Code::Cleanup);
            break;
        case State::Inserting:
            events_.append(Code::Inserting);
            break;
        case State::Cancelling:
            events_.append(Code::Cancelled);
            break;
        default:
            break;
        }
        keys_.recording(dictation_.capturing());
        // ended decides whether to dismiss the pill or keep the failure visible.
        if (state != State::Idle)
            overlay_.state(state);
        publish();
    });
    connect(&dictation_, &Dictation::ended, this, [this](const QString& id, const QString& message, bool cancelled) {
        if (!cancelled || !message.isEmpty())
            events_.append(message.isEmpty() ? Code::Completed : Code::Problem);
        history_.prune(settings_.values(), QDateTime::currentMSecsSinceEpoch());
        bool displayed = false;
        if (!cancelled && !message.isEmpty() && !message.startsWith("Microphone test complete.")) {
            const auto row = history_.get(id);
            auto summary = message;
            if (summary.startsWith("Provider rate or quota limit reached")) {
                const auto provider = row["provider"].toString();
                const auto name = provider == "groq" ? "Groq" : provider == "openai" ? "OpenAI" : "Provider";
                summary = QString("%1 rate or quota limit reached").arg(name);
            }
            displayed = overlay_.problem(summary, row.isEmpty() ? QString{} : id, row["hasAudio"].toBool());
        }
        if (!displayed)
            overlay_.state(State::Idle);
        if (displayed) {
            notice_ = message;
            server_.notify("notice", message);
        } else if (!message.isEmpty()) {
            notify(message);
        }
        server_.notify("history");
    });
    connect(&overlay_, &Overlay::review, this, [this](const QString& id) { show("history:" + id); });
    connect(&overlay_, &Overlay::stop, this, [this] { dictation_.stop(); });
    connect(&overlay_, &Overlay::cancel, this, [this] { dictation_.cancel(); });
    connect(&keys_, &Shortcuts::pressed, this, [this](const QString& id) {
        if (const auto error = action(id); !error.isEmpty())
            notify(error);
    });
    connect(&keys_, &Shortcuts::taken, this,
            [this](const QString& id) { server_.notify("shortcuts.taken", shortcutLabel(id)); });
    connect(&keys_, &Shortcuts::released, this, [this](const QString& id) {
        if (id == "hold" && dictation_.mode() == Dictation::Mode::Hold && dictation_.capturing())
            dictation_.stop();
    });
    connect(&keys_, &Shortcuts::interrupted, this, [this] {
        if (dictation_.mode() == Dictation::Mode::Hold && dictation_.capturing())
            dictation_.cancel();
    });
    connect(&keys_, &Shortcuts::changed, this, [this] {
        events_.append(Code::Shortcuts, keys_.status()["assigned"].toObject().size());
        server_.notify("shortcuts", keys_.status());
    });
    connect(&input_, &Insertion::changed, this, [this] { server_.notify("input", input_.status()); });
    auto* devices = new QMediaDevices(this);
    connect(devices, &QMediaDevices::audioInputsChanged, this, [this] {
        if (server_.hasWindow())
            server_.notify("devices", Capture::devices());
    });
}
void Desktop::show(const QString& page, const QString& activation) {
    page_ = page;
    if (server_.hasWindow()) {
        server_.notify("show", page);
        // Plasma grants focus to the tray process, but the window lives in kol-window.
        if (!activation.isEmpty())
            server_.notify("activate", activation);
        return;
    }
    if (ui_.state() != QProcess::NotRunning)
        return;
    stripCredentials(ui_);
    if (!activation.isEmpty()) {
        auto env = ui_.processEnvironment();
        env.insert("XDG_ACTIVATION_TOKEN", activation);
        ui_.setProcessEnvironment(env);
    }
    ui_.setStandardOutputFile(QProcess::nullDevice());
    ui_.setStandardErrorFile(QProcess::nullDevice());
    ui_.start(sibling("kol-window"), QStringList{"--attach"});
    ui_.write(frame({{"socket", socketPath(root_)}, {"ticket", server_.windowTicket()}}));
    ui_.closeWriteChannel();
    events_.append(Code::WindowStarted);
}
void Desktop::quit() {
    if (importing_) {
        notify("Wait for the local import to finish.");
        return;
    }
    if (dictation_.busy()) {
        notify("Stop or cancel the active recording first.");
        return;
    }
    if (server_.hasWindow()) {
        server_.notify("quit");
        return;
    }
    quitting_ = true;
    workbench_.drain();
}
void Desktop::notify(const QString& message) {
    notice_ = message;
    if (server_.hasWindow())
        server_.notify("notice", message);
#ifdef KOL_KDE_TRAY
    else if (kdeTray_)
        kdeTray_->showMessage("Kol", message, "app.kol.dictation");
#endif
    else if (tray_.isVisible())
        tray_.showMessage("Kol", message);
}
void Desktop::publish() {
    const auto recording = dictation_.capturing();
    const auto busy = dictation_.busy() || importing_;
    toggle_->setText(recording ? "Stop dictation" : "Start dictation");
    toggle_->setEnabled(recording || !busy);
    send_->setEnabled(recording && dictation_.mode() == Dictation::Mode::Toggle &&
                      settings_.values()["paste"].toBool());
    cancel_->setEnabled(busy);
    const QString tip = recording ? "Kol · Recording" : busy ? "Kol · Working" : "Kol";
#ifdef KOL_KDE_TRAY
    if (kdeTray_)
        kdeTray_->setToolTipTitle(tip);
    else
#endif
        tray_.setToolTip(tip);
    server_.notify("status", status());
}
QJsonObject Desktop::status() const {
    return {{"state", QMetaEnum::fromType<State>().valueToKey(int(dictation_.state()))},
            {"busy", dictation_.busy() || importing_},
            {"recording", dictation_.capturing()},
            {"test", dictation_.mode() == Dictation::Mode::Test},
            {"lastApp", lastApp_},
            {"pasteMode", settings_.values()["plasmaPaste"]},
            {"pasteStatus", input_.status()},
            {"lastPasteFailure", lastPasteFailure_},
            {"canSend", send_ && send_->isEnabled()},
            {"id", dictation_.id()},
            {"version", KOL_VERSION}};
}
QJsonObject Desktop::snapshot() const {
    return {{"writing", writingModels()},
            {"settings", settings_.values()},
            {"state", status()},
            {"devices", Capture::devices()},
            {"shortcuts", keys_.status()},
            {"input", input_.status()},
            {"models", dictationModels()},
            {"notice", notice_},
            {"page", page_},
            {"platform", QSysInfo::kernelType()}};
}
QString Desktop::action(const QString& command) {
    if (quitting_)
        return "Kol is waiting for active requests before quitting.";
    if (importing_ && command != "open")
        return "Wait for the local import to finish.";
    if (command == "open") {
        show();
        return {};
    }
    if (command == "cancel")
        return dictation_.cancel();
    if (command == "send")
        return dictation_.stop(true);
    if (command == "stop")
        return dictation_.stop();
    if (command == "toggle" && dictation_.capturing()) {
        if (dictation_.mode() == Dictation::Mode::Hold)
            return "Release the held shortcut to stop.";
        return dictation_.stop();
    }
    if (command == "pasteLast") {
        if (dictation_.busy())
            return "Finish the current recording first.";
        const auto text = history_.lastText();
        if (text.isEmpty())
            return "There is no saved text to paste.";
        input_.mark();
        input_.paste(lastPaste, text, false);
        return {};
    }
    if (command != "toggle" && command != "hold" && command != "start" && command != "test")
        return "Unknown recording command.";
    if (command != "test" && !settings_.values()["onboarded"].toBool()) {
        show();
        return "Finish the short setup before dictating.";
    }
#ifdef Q_OS_MACOS
    QMicrophonePermission permission;
    if (qApp->checkPermission(permission) == Qt::PermissionStatus::Undetermined) {
        qApp->requestPermission(permission, this, [this](const QPermission& result) {
            notify(result.status() == Qt::PermissionStatus::Granted
                       ? "Microphone enabled. Start again when ready."
                       : "Allow microphone access in System Settings.");
        });
        return {};
    }
    if (qApp->checkPermission(permission) != Qt::PermissionStatus::Granted)
        return "Allow microphone access in System Settings.";
#endif
    if (dictation_.busy())
        return "Another operation is still in progress.";
    auto prefs = settings_.values();
    if (command == "test")
        return dictation_.start(prefs, Dictation::Mode::Test);
    input_.mark();
    const auto app = input_.application();
    lastApp_ = app;
    bool enter = false;
    const auto rules = prefs["appRules"].toArray();
    prefs["appRules"] = QJsonArray{};
    for (const auto& item : rules) {
        auto rule = item.toObject();
        if (rule.take("app").toString().trimmed().compare(app, Qt::CaseInsensitive) == 0) {
            if (auto error = applyOverride(prefs, enter, rule); !error.isEmpty())
                return error;
            break;
        }
    }
    if (chromiumApp(app)) {
        const auto context = siteContext(root_);
        if (!context["token"].toString().isEmpty() && context["rule"].isObject()) {
            if (auto error = applyOverride(prefs, enter, context["rule"].toObject()); !error.isEmpty())
                return error;
            input_.contextValid = [this, context] { return siteContext(root_) == context; };
        } else {
            enter = false;
            if (context["error"].toBool())
                return "Site rules unavailable. Check the Kol extension.";
        }
    }
    return dictation_.start(prefs, command == "hold" ? Dictation::Mode::Hold : Dictation::Mode::Toggle,
                            enter && input_.pasteMode != "simple" && input_.pasteMode != "copy");
}
QString Desktop::configure(const QJsonObject& patch) {
    // Capture owns the current device. Save a new preference without touching
    // shortcuts, insertion or history while the recording is in progress.
    if (patch.size() == 1 && patch.contains("device"))
        return settings_.update(patch);
    if (dictation_.busy())
        return "Finish the current operation before changing dictation settings.";
    const auto before = settings_.values();
    if (auto error = settings_.update(patch); !error.isEmpty())
        return error;
    const auto& prefs = settings_.values();
    if (before["startAtLogin"] != prefs["startAtLogin"]) {
        if (auto error = loginItem(prefs["startAtLogin"].toBool()); !error.isEmpty()) {
            settings_.update(before);
            return error;
        }
    }
    overlay_.configure(prefs);
    if (prefs["onboarded"].toBool()) {
        keys_.update(prefs);
        input_.mode(prefs["paste"].toBool() ? prefs["plasmaPaste"].toString() : "standard");
        input_.enable(prefs["paste"].toBool());
    }
    if (!history_.prune(prefs, QDateTime::currentMSecsSinceEpoch()))
        return "Settings saved. Some expired items could not be removed.";
    server_.notify("history");
    return {};
}
void Desktop::handle(QLocalSocket* socket, int id, const QString& cmd, const QJsonObject& args,
                     bool window) {
    auto reply = [this, socket = QPointer<QLocalSocket>(socket), id](const QJsonObject& result) {
        server_.reply(socket, id, result);
    };
    if (quitting_) {
        reply(problem("Kol is waiting for active requests before quitting."));
        return;
    }
    const auto key = args["id"].toString();
    if (cmd == "status") {
        reply(ok(status()));
        return;
    }
    if (cmd == "show") {
        show(args["page"].toString());
        reply(ok());
        return;
    }
    if (cmd == "record") {
        const auto error = action(args["command"].toString());
        reply(error.isEmpty() ? ok(status()) : problem(error));
        return;
    }
    if (cmd == "diagnostics") {
        reply(ok(events_.diagnostics()));
        return;
    }
    if (cmd == "history.page") {
        reply(ok(
            history_.page(args["search"].toString(), args["offset"].toInt(), args["limit"].toInt(50))));
        return;
    }
    if (cmd == "history.get") {
        auto row = history_.get(key);
        row.remove("request");
        if (row.isEmpty()) {
            reply(problem("Dictation not found."));
            return;
        }
        if (row["hasAudio"].toBool() && window)
            row["audio"] = QUrl::fromLocalFile(history_.audioPath(key)).toString();
        reply(ok(row));
        return;
    }
    if (importing_ && (cmd.startsWith("history.") || cmd == "settings.save" ||
                       cmd.startsWith("import.") || cmd == "quit")) {
        reply(problem("Wait for the local import to finish."));
        return;
    }
    if (cmd == "history.retryCurrent") {
        const auto prefs = settings_.values();
        if (window && (args["provider"] != prefs["provider"] || args["model"] != prefs["model"])) {
            reply(problem("Dictation settings changed. Check the selected provider and try again."));
            return;
        }
        const auto error = dictation_.retryCurrent(key, prefs);
        reply(error.isEmpty() ? ok(dictation_.id()) : problem(error));
        return;
    }
    if (cmd == "history.retry") {
        reply(checked(dictation_.retry(key)));
        return;
    }
    if (!window) {
        reply(problem("Unknown command."));
        return;
    }
    if (cmd == "import.preview" || cmd == "import.apply") {
        const auto token = args["token"].toString();
        const bool apply = cmd == "import.apply";
        if (dictation_.busy() || (apply && token.isEmpty())) {
            reply(problem("Finish dictation and preview the import first."));
            return;
        }
        importing_ = true;
        publish();
        auto* watcher = new QFutureWatcher<ImportReport>(this);
        connect(watcher, &QFutureWatcher<ImportReport>::finished, this, [this, watcher, reply, apply] {
            watcher->deleteLater();
            importing_ = false;
            publish();
            const auto result = watcher->result();
            if (apply)
                server_.notify("history");
            if (!result.error.isEmpty()) {
                reply(problem(result.error));
                return;
            }
            if (apply && !result.patch.isEmpty()) {
                if (const auto issue = configure(result.patch); !issue.isEmpty()) {
                    reply(problem("History import finished. Settings: " + issue));
                    return;
                }
                server_.notify("settings", snapshot());
            }
            reply(ok(result.summary));
        });
        watcher->setFuture(QtConcurrent::run(
            [root = root_, prefs = settings_.values(), options = args["options"].toObject(), apply,
             token] { return importKolboo(root, prefs, options, apply, token); }));
        return;
    }
    if (cmd == "provider.add") {
        auto rows = settings_.values()["customProviders"].toArray();
        auto item = args;
        item["id"]=customId(item["base"].toString());
        for (int i=0;i<rows.size();++i) {
            if(rows.at(i).toObject()["id"]==item["id"] && rows.at(i).toObject()["source"]=="mods" && item["source"]=="mods"){
                rows.removeAt(i);
                break;
            }
        }
        rows.append(item);
        const auto error=configure({{"customProviders",rows}});
        reply(error.isEmpty()?ok(snapshot()):problem(error));
        return;
    }
    if (cmd == "overlay.levels") {
        reply(ok(history_.lastLevels()));
        return;
    }
    if (cmd == "provider.test") {
        if (testingProvider_) {
            reply(problem("A provider test is already running."));
            return;
        }
        auto job = sampleSubmission(settings_.values(), args["provider"].toString(), args["model"].toString());
        if (job.source() != args["source"].toString()) {
            reply(problem("Provider access changed. Check settings and try again."));
            return;
        }
        testingProvider_ = true;
        auto* test = new Provider(this);
        connect(test, &Provider::completed, this, [this, test, reply](quint64, const Outcome& result) {
            testingProvider_ = false;
            test->deleteLater();
            if (!result.error.isEmpty())
                reply(problem(result.error));
            else if (result.text.trimmed().isEmpty())
                reply(problem("No words were returned for the sample."));
            else
                reply(ok(result.text.simplified().left(100)));
        });
        test->start(1, std::move(job));
        return;
    }
    if (cmd == "mods.status") {
        auto* check = new ModsRequest(this);
        check->start({{"op", "status"}}, [reply, check](ModsResult r) {
            check->deleteLater();
            reply(r.error.isEmpty() ? ok(r.data) : problem(r.error));
        });
        return;
    }
    if (cmd == "workbench.detach") {
        workbench_.detach();
        reply(ok());
        return;
    }
    if (cmd.startsWith("workbench.")) {
        workbench_.request(cmd.mid(10), args, reply);
        return;
    }
    if (cmd == "init") {
        reply(ok(snapshot()));
        page_.clear();
        return;
    }
    if (cmd == "test.end") {
        if (dictation_.mode() == Dictation::Mode::Test && dictation_.capturing())
            dictation_.stop();
        reply(ok());
        return;
    }
    if (cmd == "catalog.refresh") {
        refreshCatalog(this, args["file"].toString(), false,
                       [this, reply](QString e) { reply(e.isEmpty() ? ok(snapshot()) : problem(e)); });
        return;
    }
    if (cmd == "browser.export") {
        const auto folder=exportExtension();
        if(folder.isEmpty()) reply(problem("Cannot save the extension in Downloads."));
        else {
            QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
            reply(ok());
        }
        return;
    }
    if (cmd == "browser.install") {
        reply(checked(installBrowser()));
        return;
    }
    if (cmd == "settings.save") {
        const auto error = configure(args);
        // Native switches and combo boxes update before the write. Restore
        // their bindings from the durable snapshot before displaying a failure.
        if (!error.isEmpty())
            server_.notify("settings", snapshot());
        reply(error.isEmpty() ? ok(snapshot()) : problem(error));
        return;
    }
    if (cmd == "shortcuts.configure") {
        keys_.configure();
        reply(ok());
        return;
    }
    if (cmd == "paste.status") {
        reply(ok(input_.status()));
        return;
    }
    if (cmd == "shortcuts.editing") {
        keys_.setEditing(args["active"].toBool());
        reply(ok());
        return;
    }
    if (cmd == "paste.grant") {
        input_.grant();
        reply(ok());
        return;
    }
    if (cmd == "paste.revoke") {
        input_.revoke();
        reply(ok());
        return;
    }
    if (cmd == "notice.clear") {
        notice_.clear();
        reply(ok());
        return;
    }
    if (cmd == "quit") {
        if (dictation_.busy()) {
            reply(problem("Stop or cancel the recording first."));
            return;
        }
        quitting_ = true;
        if (workbench_.busy())
            notify("Pausing jobs. Kol will quit after active work finishes.");
        reply(ok());
        workbench_.drain();
        return;
    }
    if (cmd == "history.retranscribe") {
        const auto prefs = settings_.values();
        if (args["provider"] != prefs["provider"] || args["model"] != prefs["model"]) {
            reply(problem("Dictation settings changed. Check the selected provider and try again."));
            return;
        }
        const auto error = dictation_.retranscribe(key, prefs);
        reply(error.isEmpty() ? ok(dictation_.id()) : problem(error));
        return;
    }
    if (cmd == "history.delete" || cmd == "history.edit") {
        if (!validId(key) || key == dictation_.id()) {
            reply(problem("Select a finished item."));
            return;
        }
        const bool success = cmd == "history.delete"
                                 ? args["confirmed"].toBool() && history_.erase(key)
                                 : args["text"].isString() && history_.edit(key, args["text"].toString());
        reply(success ? ok() : problem("The history change could not be saved."));
        return;
    }
    if (cmd == "auth.status" || cmd == "auth.save" || cmd == "auth.remove") {
        const auto provider = args["provider"].toString();
        if (environmentKey(provider).isEmpty()) {
            reply(problem("Invalid provider."));
            return;
        }
        if (walletBusy_) {
            reply(problem("The wallet is busy."));
            return;
        }
        walletBusy_ = true;
        auto* watcher = new QFutureWatcher<QJsonObject>(this);
        connect(watcher, &QFutureWatcher<QJsonObject>::finished, this, [this, watcher, reply] {
            walletBusy_ = false;
            reply(watcher->result());
            watcher->deleteLater();
        });
        watcher->setFuture(QtConcurrent::run([provider, cmd, args] {
            QString error;
            if (cmd == "auth.save")
                error = saveCredential(provider, args["key"].toString().trimmed().toUtf8(),
                                       args["endpoint"].toString().trimmed());
            else if (cmd == "auth.remove")
                error = removeCredential(provider);
            if (!error.isEmpty())
                return problem(error);
            return ok(readCredential(provider).status());
        }));
        return;
    }
    reply(problem("Unknown window command."));
}
} // namespace kol
