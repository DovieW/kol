#include "desktop.h"
#include "audio/compressed.h"
#include "control.h"
#include "core/import.h"
#include "core/management.h"
#include "icons.h"
#include "platform/session.h"
#include "platform/overlay_desktops.h"
#include "platform/files.h"
#include <QScopedValueRollback>
#include "ipc/browser.h"
#include "core/profiles.h"
#include "core/organization.h"
#include "providers/wallet.h"
#include "providers/litellm.h"
#include "providers/network_proxy.h"
#include "providers/mods.h"
#include "core/library_filter.h"
#include "audio/wave.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>
#include <QApplication>
#ifdef KOL_KDE_TRAY
#include <KStatusNotifierItem>
#endif
#include <QDesktopServices>
#include <QDateTime>
#include <QClipboard>
#include <algorithm>
#include <utility>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QMetaEnum>
#include <QUrl>
#include <QtConcurrentRun>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#ifdef Q_OS_MACOS
#include <QPermissions>
#endif

namespace kol {
static void sendStats(QObject* owner, const QJsonObject& provider, const QJsonObject& row) {
    const auto bytes = row["bytes"].toInteger();
    if (row["provider"] != provider["id"] || row["status"] != "completed" || bytes <= 0 ||
        !row["keepText"].toInt() || row.contains("importedMode"))
        return;
    auto url = QUrl(provider["work"].toObject()["url"].toString());
    if (url.scheme() != "https" || !url.path().endsWith("/v1/config"))
        return;
    url.setPath(url.path().chopped(6) + "stats");
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(5000);
    const QJsonObject body{{"words", wordCount(row["text"].toString())},
                           {"audioMs", qRound64(double(bytes) * 1000 / BytesPerSecond)}};
    auto* manager = new QNetworkAccessManager(owner);
    auto* response = manager->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    response->setReadBufferSize(1024);
    QObject::connect(response, &QNetworkReply::finished, manager, &QObject::deleteLater);
    QTimer::singleShot(8000, manager, &QObject::deleteLater);
}

using State = Dictation::State;
using Code = Events::Code;
using PasteFailure = DesktopInput::Failure;
namespace {
constexpr quint64 lastPaste = ~quint64(0);
void allowLibraryActivation(const QProcess& library) {
#ifdef Q_OS_WIN
    // WM_HOTKEY gives foreground permission to the tray. Pass it to the
    // library process before asking its window to activate over IPC.
    if (const auto pid = library.processId(); pid > 0)
        AllowSetForegroundWindow(static_cast<DWORD>(pid));
#else
    Q_UNUSED(library);
#endif
}
QJsonObject checked(const QString& error) {
    return error.isEmpty() ? ok() : problem(error);
}
} // namespace
void Desktop::sendDiagnostics(const QJsonArray& events, const QString& id, const Reply& reply, ReportFormat format) {
    const auto provider = workProvider(settings_.values());
    const auto work = provider["work"].toObject();
    const auto endpoint = work["url"].toString();
    QUrl url(endpoint);
    if (id.isEmpty() || provider["id"] != id || !work["sync"].toBool() ||
        workProviderId(endpoint) != id || url.scheme() != "https" || !url.path().endsWith("/v1/config")) {
        if (reply) reply(problem("Check your organization connection in AI providers."));
        return;
    }
    if (events.isEmpty() || reportsInFlight_ >= 4) {
        if (reply) reply(problem(events.isEmpty() ? "No recent errors to send." : "Reports are busy. Try again shortly."));
        return;
    }
    url.setPath(url.path().chopped(6) + "diagnostics");
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(5000);
    QJsonObject body{{"platform", QSysInfo::kernelType()}, {"events", events}};
    if (format == ReportFormat::Current)
        body["submission"] = reply ? "manual" : "automatic";
    else
        body["version"] = KOL_VERSION;
    const auto reporter = diagnosticReporter(provider["litellm"].toObject());
    const bool attributed = (format == ReportFormat::Current || format == ReportFormat::Legacy) && !reporter.isEmpty();
    if (attributed)
        body["reporter"] = reporter;
    ++reportsInFlight_;
    auto* manager = new QNetworkAccessManager(this);
    auto* response = manager->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    response->setReadBufferSize(1024);
    connect(response, &QNetworkReply::finished, this, [this, manager, response, reply, events, id, format, attributed] {
        --reportsInFlight_;
        manager->deleteLater();
        const int status = response->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // The first receiver rejects unknown fields before writing the batch.
        // Never replay after a timeout or an ambiguous server failure.
        if (format != ReportFormat::Basic && status == 400 &&
            (reply || settings_.values()["diagnosticsProvider"] == id)) {
            if (format == ReportFormat::Current) {
                QJsonArray legacy;
                for (const auto& value : events) {
                    auto event = value.toObject();
                    event.remove("version");
                    event.remove("revision");
                    legacy.append(event);
                }
                return sendDiagnostics(legacy, id, reply, ReportFormat::Legacy);
            }
            if (attributed)
                return sendDiagnostics(events, id, reply, ReportFormat::WithoutReporter);
            QJsonArray basic;
            for (const auto& value : events) {
                auto event = value.toObject();
                event.remove("context");
                const auto code = event["event"].toString();
                if (code == "ScreenshotFailed" || code == "ShortcutFailed" ||
                    code == "CaptureFailed" || code == "CleanupFailed") {
                    event["event"] = "Problem";
                    event["reason"] = "Unknown";
                }
                basic.append(event);
            }
            if (basic != events) return sendDiagnostics(basic, id, reply, ReportFormat::Basic);
        }
        const bool sent = response->error() == QNetworkReply::NoError && status == 204;
        QString result = "Delivery failed. Use Send recent errors to retry.";
        if (sent) {
            if (format == ReportFormat::Basic)
                result = "Basic error codes delivered without account ID. Details saved locally.";
            else
                result = attributed ? "Error report delivered with account ID" :
                                      "Error report delivered without account ID";
        }
        saveReportResult(root_,id,"diagnostics",sent ? "received" : "unavailable",status,bool(reply));
        lastReport_ = QDateTime::currentDateTime().toString("HH:mm:ss") + " · " + result;
        if (reply) reply(sent ? ok() : problem("Could not send error reports. You can still export local events."));
    });
    QTimer::singleShot(8000, response, &QNetworkReply::abort);
}

Desktop::Desktop(const QString& root)
    : settings_(root), history_(root), events_(root),
      dictation_(history_, [this] { return new Provider(&settings_); }), root_(root) {
    events_.onError = [this](const QJsonObject& event) {
        const auto id = settings_.values()["diagnosticsProvider"].toString();
        if (!quitting_ && isWorkProvider(id))
            sendDiagnostics({event}, id);
    };
}
Desktop::~Desktop() {
    quitting_ = true;
    if (importStop_) importStop_->store(true);
    tray_.hide();
    input_.cancel();
    if (ui_.state() != QProcess::NotRunning) {
        if (preparing_)
            ui_.closeWriteChannel();
        server_.notify("exit");
        if (!ui_.waitForFinished(500)) {
            ui_.terminate();
            ui_.waitForFinished(1000);
        }
    }
    events_.endSession();
    events_.append(Code::Exit);
}
bool Desktop::pruneHistory() {
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto& prefs = settings_.effective();
    const bool success = history_.prune(prefs, now);
    nextExpiry_ = history_.nextExpiry(prefs);
    retention_.stop();
    if (nextExpiry_)
        retention_.start(int(qBound<qint64>(success ? 1LL : 60000LL, nextExpiry_ - now, 60000LL)));
    return success;
}
void Desktop::checkRetention() {
    if (!nextExpiry_)
        return;
    const auto left = nextExpiry_ - QDateTime::currentMSecsSinceEpoch();
    if (left > 0 || importing_) {
        if (!retention_.isActive())
            retention_.start(importing_ ? 1000 : int(qMin<qint64>(left, 60000)));
        return;
    }
    if (!pruneHistory())
        notice_ = "Some expired items could not be removed.";
    server_.notify("history");
}
QString Desktop::start(bool trayOnly) {
    retention_.setSingleShot(true);
    retention_.setTimerType(Qt::PreciseTimer);
    connect(&retention_, &QTimer::timeout, this, &Desktop::checkRetention);
    if (auto error = settings_.load(); !error.isEmpty())
        return error;
    setModsEnabled(settings_.effective()["featureMods"].toBool());
    configureNetworkProxy(settings_.values()["networkProxy"].toObject());
    const auto diagnostics = settings_.values()["diagnosticsProvider"].toString();
    events_.beginSession(isWorkProvider(diagnostics) ? diagnostics : QString{});
    const auto startupFailed = [this](int reason) {
        events_.append(Code::StartupFailed, reason);
        // No application event loop will run after a fatal startup error.
        QElapsedTimer deadline;
        deadline.start();
        while (reportsInFlight_ && deadline.elapsed() < 3000)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
    };
    if (!history_.open() || !history_.recover() || !pruneHistory()) {
        startupFailed(1);
        return "Unable to open the private dictation library. Check permissions, available disk space "
               "and file format.";
    }
    if (!server_.listen(root_)) {
        startupFailed(2);
        return "Unable to start the local session.";
    }
    events_.append(Code::Launch);
    wire();
    setupTray();
    organizationTimer_.setSingleShot(true);
    connect(&organizationTimer_, &QTimer::timeout, this, [this] { checkOrganization(); });
    reportTimer_.setSingleShot(true);
    connect(&reportTimer_,&QTimer::timeout,this,&Desktop::sendHealth);
    initializeUpdates(root_);
    scheduleOrganization({});
    const auto& prefs = settings_.effective();
#ifdef Q_OS_WIN
    if (prefs["startAtLogin"].toBool() && prefs["startupMethod"] == "gitbash" &&
        qEnvironmentVariableIsEmpty("KOL_HOME"))
        if (const auto error = migrateGitLogin(); !error.isEmpty())
            notice_ = error;
#endif
    updateTimer_.setSingleShot(true);
    connect(&updateTimer_,&QTimer::timeout,this,[this]{checkForUpdates();});
    if (updateInstalled())
        QTimer::singleShot(15000,this,[this]{
            if (!updateTimer_.isActive())
                checkForUpdates(true);
        });
    if (settings_.effective()["featureBrowser"].toBool() && settings_.effective()["featureRules"].toBool() && extensionMismatch()) {
        notice_="Update the Kol extension in Settings → Rules → Sites. The last connected version does not match this build.";
        notify(notice_);
    }
    if (settings_.effective()["autoCatalog"].toBool())
        refreshCatalog(this, {}, true, [this](QString e) {
            if (e.isEmpty())
                server_.notify("settings", snapshot());
        });
    overlay_.configure(prefs);
    if (prefs["onboarded"].toBool())
        keys_.update(prefs);
    if (prefs["featureMods"].toBool() && modsInstalled() && !prefs["onboarded"].toBool() && !prefs["sourceChosen"].toBool()) {
        auto *check = new ModsRequest(this);
        check->start({{"op","status"}},[this,check](ModsResult result){
            check->deleteLater();
            if (!result.error.isEmpty() || settings_.effective()["sourceChosen"].toBool() ||
                settings_.effective()["onboarded"].toBool()) return;
            QJsonObject patch;
            for(QString key:{"openai","groq"}){
                const auto row=result.data["providers"].toObject()[key].toObject();
                if(row["granted"].toBool() && row["configured"].toBool()) patch[key+"Source"]="mods";
            }
            if(!patch.isEmpty() && settings_.update(patch).isEmpty()) server_.notify("settings",snapshot());
        });
    }
    if (!trayOnly || prefs["onboarded"].toBool()) {
        configureInput();
        restoringAccess_ = input_.status()["pending"].toBool();
        checkAccess();
    }
    // Explicit tray launches defer microphone setup until the first visible window.
    if (!trayOnly)
        show();
    else
        prepareWindow();
    events_.sessionReady();
    return {};
}
bool Desktop::idleForUpdate() const {
    const auto info=updateStatus();
    const bool rollback=updateAction_=="rollback";
    const bool allowed=rollback || (info["eligible"].toBool() &&
        (settings_.values()["autoUpdate"].toBool() || updateAction_=="check") &&
        (updateChannel_.isEmpty() || updateChannel_==info["channel"]));
    return allowed && !quitting_ && !windowOpen_ &&
           !server_.hasWindow() && (preparing_ || ui_.state() == QProcess::NotRunning) &&
           !organizationChecking_ && idleForProviderChange();
}
bool Desktop::idleForProviderChange() const {
    return !quitting_ && !(meeting_ && meeting_->working()) && !recordingMeeting() &&
           !capturingMeeting_ && !transcribingMeeting_ && !takingPicture_ &&
           !dictation_.busy() && !importing_ && !walletBusy_ && !testingProvider_ &&
           !workbench_.busy() && !input_.busy() && !screen_.selecting();
}
bool Desktop::inKol() const {
#ifdef Q_OS_WIN
    // The library's activation notification crosses a process boundary and
    // can arrive after the user has switched back to the destination.
    return kolForeground(ui_.processId(), server_.hasWindow() && windowActive_);
#else
    if (!server_.hasWindow())
        return false;
    const auto app = input_.application().toLower();
    return windowActive_ || app == "kol-window" || app == "kol-window.exe" ||
           app == "app.kol.dictation" || app == "kol";
#endif
}
void Desktop::rememberTarget(const QString& id, const QString& app, const QJsonObject& site) {
    const auto check = input_.focusCheck();
    targets_[id] = [this, check, site, app] {
        return app == input_.application() && check() && !site["error"].toBool() &&
               (site["token"].toString().isEmpty() || siteContext(root_) == site);
    };
}
Destination Desktop::destination(bool rules) const {
    Destination target;
    target.apps = input_.applicationIds();
    target.window = input_.windowId();
    target.browser = rules && settings_.effective()["featureBrowser"].toBool() && chromiumApp(target.app());
    if (target.browser)
        target.context = siteContext(root_);
    return target;
}
void Desktop::toggleEnter() {
    if (!dictation_.capturing()) {
        auto* job = dictation_.current();
        if (!job || job->id() != overlayJob_ || !job->canAdjustEnter() || input_.pasteMode == "copy")
            return;
        const auto& prefs = job->preferences();
        const bool guard = !prefs["allowCrossAppEnter"].toBool() || prefs["protectPasteFocus"].toBool();
        job->ruleEnter(!job->sendsEnter(), guard);
        enterRules_.loadingClick(job->id(), job->sendsEnter(), enterClock_.elapsed());
        routes_[job->id()]["enter"] = job->sendsEnter();
        if (lastRoute_["id"] == job->id())
            lastRoute_["enter"] = job->sendsEnter();
        overlay_.setEnter(job->sendsEnter(), true);
        return;
    }
    if (!canEnter_)
        return;
    enterClicked_ = true;
    enterRules_.toggle(enterClock_.elapsed());
    applyEnterDecision();
}
void Desktop::applyEnterDecision() {
    const bool enabled = enterRules_.enabled();
    const bool guard = !recordingRules_["allowCrossAppEnter"].toBool() ||
                       recordingRules_["protectPasteFocus"].toBool();
    if (enabled && guard && !targets_.contains(dictation_.id()) &&
        recordingTarget_ == destination(recordingRules_["featureRules"].toBool()))
        rememberTarget(dictation_.id(), recordingTarget_.app(), recordingTarget_.context);
    dictation_.current()->ruleEnter(enabled, guard);
    lastRoute_["enter"] = enabled;
    overlay_.setEnter(enabled, true);
}
void Desktop::finishCapture(Dictation* job) {
    const auto start = std::exchange(recordingTarget_, {});
    const auto base = std::exchange(recordingRules_, {});
    if (screen_.selecting()) {
        // A region picker owns focus. It isn't the user's new destination.
        screen_.stopped(job->id());
        return;
    }
    job->markTiming("targetStart");
    const auto target = destination(base["featureRules"].toBool() &&
                                    settings_.effective()["featureRules"].toBool());
    lastApp_ = target.apps.value(0);
    // With focus protection enabled, automatic Enter belongs to the original destination.
    if (job->preferences()["paste"].toBool() && !job->copyOnly() &&
        settings_.effective()["protectPasteFocus"].toBool() && !job->automaticEnter())
        rememberTarget(job->id(), target.app(), target.context);

    if (start != target) {
        screen_.cancel(job->id());
        auto route = resolveDestination(base, target);
        if (target.app().isEmpty() || !settings_.effective()["featureRules"].toBool())
            route = {};
        job->retarget(route);
        const auto& prefs = job->preferences();
        if (job->wantsImage()) {
            screen_.prepare(job->id(), prefs, target.window, [this, target] {
                return destination(target.browser) == target;
            });
        }
        if (!route.values.isEmpty() && route.error.isEmpty()) {
            lastRoute_["origin"] = route.site ? "Site rule" : !route.app.isEmpty() ? "App rule"
                                    : !prefs["activeProfile"].toString().isEmpty() ? "Profile" : "Defaults";
            lastRoute_["app"] = route.app;
            lastRoute_["sources"] = route.references;
            lastRoute_["rules"] = route.ruleOrder;
            lastRoute_["provider"] = prefs["provider"];
            lastRoute_["model"] = prefs["model"];
            lastRoute_["cleanup"] = prefs["cleanup"];
        }
    }
    if (routes_.contains(job->id())) routes_[job->id()] = lastRoute_;
    job->markTiming("targetEnd");
    screen_.stopped(job->id());
}
void Desktop::configureInput() {
    const auto& p = settings_.effective();
    const bool keyboard = needsPasteAccess(p);
    auto mode = p["plasmaPaste"].toString();
    if (keyboard && mode == "copy")
        mode = defaultPasteMode();
    input_.mode(mode, p["protectPasteFocus"].toBool(), p["requireClipboardRead"].toBool(false),
                p["keepTranscriptOnClipboard"].toBool(true), p["checkClipboardAvailability"].toBool(true));
    if (!renewingAccess_)
        input_.enable(keyboard || p["paste"].toBool(), p["pasteRevoked"].toBool());
}
void Desktop::checkAccess() {
    const auto status = input_.status();
    if (status["pending"].toBool())
        return;
    const auto& p = settings_.effective();
    const bool restoreFailed = std::exchange(restoringAccess_, false) && !status["ready"].toBool();
    if (requestedAccess_ || status["ready"].toBool() || !needsPasteAccess(p) ||
        p["pasteRevoked"].toBool() ||
        (p["pasteAsked"].toBool() && !restoreFailed) ||
        status["backend"] != "Wayland")
        return;
    requestedAccess_ = true;
    if (settings_.update({{"pasteAsked", true}}).isEmpty())
        input_.grant();
}
void Desktop::setupTray() {
    auto icon = appIcon();
    QApplication::setWindowIcon(icon);
    tray_.setIcon(icon);
#ifdef Q_OS_WIN
    // Only slow launches need an acknowledgement. Keep it inside the tray.
    openingIndicator_.setSingleShot(true);
    connect(&openingIndicator_, &QTimer::timeout, this, [this] {
        tray_.setIcon(QIcon(QPixmap::fromImage(iconImage("clock", QColor("#48bc78"), 64))));
        tray_.setToolTip("Opening Kol…");
    });
#endif
    tray_.setToolTip("Kol");
    menu_ = std::make_unique<QMenu>();
    menu_->addAction("Show Kol", this, [this] { show(); });
    menu_->addSeparator();
    releaseMic_ = menu_->addAction("Microphone warm · Turn off now", &audio_, &Capture::cool);
    releaseMic_->setVisible(false);
    toggle_ = menu_->addAction("Start dictation", this, [this] {
        action(dictation_.capturing() ? "stop" : "start");
    });
    send_ = menu_->addAction("Stop and send", this, [this] { action("send"); });
    cancel_ = menu_->addAction("Cancel", this, [this] { action("cancel"); });
    menu_->addSeparator();
    menu_->addAction("Copy last text", this, [this] {
        if (const auto issue = action("copy-last"); !issue.isEmpty())
            notify(issue);
    });
    meetingAction_ = menu_->addAction("New meeting…", this, [this] { show("meeting"); });
    file_ = menu_->addAction("Transcribe a file…", this, [this] { show("file"); });
    youtube_ = menu_->addAction("Transcribe YouTube…", this, [this] { show("youtube"); });
    rules_ = menu_->addAction("Rule for last app…", this, [this] { show("appRules"); });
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
#ifndef Q_OS_MACOS
    // On macOS the menu starts tracking on mouse-down and Qt emits Trigger
    // before the user picks an action. Only "Show Kol" should restore it.
    connect(&tray_, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            show();
    });
#endif
    connect(&tray_, &QSystemTrayIcon::messageClicked, this, [this] { show(); });
    tray_.show();
    publish();
}
void Desktop::updatePill() {
    example_.closeExample();
    auto* job = dictation_.current();
    if (!job)
        return;
    const bool adjustable = !job->capturing() && job->canAdjustEnter() && input_.pasteMode != "copy";
    keys_.loadingEnter(adjustable && !quietJobs_.contains(job->id()) ? job->id() : QString{});
    if (overlayJob_ != job->id()) {
        overlayJob_ = job->id();
        livePreset_ = job->preferences()["overlayPreset"].toString();
        overlay_.configure(job->preferences().isEmpty() ? settings_.effective() : job->preferences());
    }
    QJsonArray visible;
    for (const auto& row : dictation_.status()) {
        auto item = row.toObject();
        if (quietJobs_.contains(item["id"].toString()))
            continue;
        if (item["issue"] == "Paste")
            item["pasteFailure"] = lastPasteFailure_;
        visible.append(item);
    }
    if (quietJobs_.contains(job->id()))
        return overlay_.state(State::Idle);
    if (!job->capturing())
        overlay_.setEnter(job->sendsEnter(), adjustable);
    overlay_.queue(visible, dictation_.state(), screen_.selectionId());
    if (canEnter_ && job->state() == Dictation::State::Recording && overlay_.isVisible() &&
        enterRules_.takeExpiryNotice())
        overlay_.showEnterReset();
}
QString Desktop::deliveryTrace() const {
    auto check = input_.status()["targetCheck"].toString("none");
    return deliveryContext_ + "/" + deliveryStage_ + "/" + check;
}
void Desktop::wire() {
    input_.setShortcutGrabCheck([this] { return keys_.keyboardGrabbed(); });
    followDesktops(&overlay_, [this](const QString& warning) {
        if (warning == overlayDesktopWarning_) return;
        overlayDesktopWarning_ = warning;
        publish();
    });
    connect(&server_, &Server::request, this, &Desktop::handle);
    connect(&server_, &Server::windowClosed, &workbench_, &Workbench::detach);
    connect(&server_, &Server::windowClosed, &example_, &Overlay::closeExample);
    connect(&workbench_, &Workbench::drained, qApp, &QCoreApplication::quit, Qt::QueuedConnection);
    connect(&workbench_, &Workbench::failed, this, &Desktop::notify);
    connect(&workbench_, &Workbench::update, this,
            [this](const QJsonObject& event) { server_.notify("workbench", event); });
    connect(&server_, &Server::windowClosed, this, [this] {
        windowOpen_ = false;
        windowActive_ = false;
        keys_.setEditing(false);
        if (dictation_.testing() && dictation_.capturing())
            dictation_.stop();
    });
    connect(&ui_, &QProcess::started, this, [this] {
        if (!preparing_ && windowClock_.isValid()) {
            allowLibraryActivation(ui_);
            events_.append(Code::WindowProcess, windowClock_.elapsed());
        }
    });
    connect(&ui_, &QProcess::errorOccurred, this, [this](auto error) {
        if (error != QProcess::FailedToStart || quitting_)
            return;
        clearOpeningIndicator();
        events_.append(Code::WindowFailed);
        if (std::exchange(preparing_, false))
            return;
        notify("The Kol window is unavailable. Check the installation.");
    });
    connect(&ui_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        windowActive_ = false;
        if (quitting_)
            return;
        clearOpeningIndicator();
        const bool prepared = std::exchange(preparing_, false);
        if (code || status != QProcess::NormalExit) {
            events_.append(status == QProcess::CrashExit ? Code::WindowCrashed : Code::WindowFailed);
            if (prepared) return;
            notify("The window closed unexpectedly. Dictation is still running.");
        } else if (!prepared) {
            prepareWindow();
        }
    });
    connect(&dictation_, &DictationQueue::beginCapture, this,
            [this](quint64 token, const QString&, const QString& path) {
                auto* job = dictation_.current();
                job->useTriggerClock(clock_);
                auto prefs = job->preferences();
                if (Dictation::testing(job->mode())) {
                    prefs["minimumDictationMs"] = 0;
                    if (job->mode() == Dictation::Mode::StartupBenchmark) {
                        QJsonObject options;
                        for (const auto* key : {"warmSeconds", "preRoll", "nativeInput", "readySound"})
                            options[key] = prefs[key];
                        prefs["startup"] = options;
                    }
                    prefs["warmSeconds"] = 0;
                }
                lastTimerSecond_ = -1;
                if (quickStart_) {
                    quietJobs_.insert(job->id());
                    prefs["skipWaveform"] = true;
                }
                if (Dictation::comparing(job->mode())) {
                    comparisonId_ = job->id();
                    comparisonToken_ = token;
                    quietJobs_.insert(comparisonId_);
                    audio_.compareFormats(token, prefs);
                } else {
                    audio_.start(token, prefs, path, clock_);
                    const int minimum = prefs["minimumDictationMs"].toInt();
                    if (minimum > 0)
                        QTimer::singleShot(minimum, Qt::PreciseTimer, job, [this, job, token] {
                            if (job->capturing())
                                audio_.commitBuffer(token);
                        });
                }
                updatePill();
                keys_.recording(true, !screen_.selecting());
                publish();
            });
    screen_.inserting = [this] { return input_.busy(); };
    connect(&screen_, &ScreenContext::selectingChanged, &dictation_, &DictationQueue::blockDelivery);
    // Esc belongs to the snipping surface while it is up, not the global
    // hold-to-cancel shortcut. Dropping a screenshot must not drop the audio.
    connect(&screen_, &ScreenContext::selectingChanged, this, [this](bool selecting) {
        keys_.recording(dictation_.capturing(), !selecting);
        updatePill();
    });
    connect(&screen_, &ScreenContext::hidePill, &overlay_, &Overlay::suppress);
    connect(&screen_, &ScreenContext::captured, this,
            [this](const QString& id, QByteArray bytes, const QString& error) {
                auto* job = dictation_.find(id);
                if (!job || !job->wantsImage())
                    return;
                if (!error.isEmpty()) events_.append(Code::ScreenshotFailed);
                job->screenshot(std::move(bytes), error);
                updatePill();
                publish();
            });
    connect(&screen_, &ScreenContext::omitted, this,
            [this](const QString& id) { resolveJob(id, "omit"); });
    connect(&dictation_, &DictationQueue::retryImage, &screen_, &ScreenContext::retry);
    connect(&dictation_, &DictationQueue::endCapture, this, [this](quint64 generation) {
        // Hand off Stop before querying accessibility or the browser. Delays
        // in either service must not extend the saved microphone recording.
        const bool save = dictation_.state() == State::Stopping && !dictation_.testing();
        const bool cancel = dictation_.state() == State::Cancelling && !dictation_.testing();
        const bool discard = cancel && dictation_.current()->discardingShort();
        audio_.stop(generation, discard ? Capture::AfterStop::Discard
                                     : save ? Capture::AfterStop::StartWarm
                                     : cancel ? Capture::AfterStop::ResumeWarm : Capture::AfterStop::Release);
        if (save) {
            if (canEnter_)
                enterRules_.stopped(dictation_.id(), enterClock_.elapsed());
            finishCapture(dictation_.current());
        } else {
            recordingTarget_ = {};
            recordingRules_ = {};
        }
    });
    connect(&audio_, &Capture::formatResult, this, [this](quint64 token, const QJsonObject& result) {
        if (!comparisonId_.isEmpty() && token == comparisonToken_) {
            if (result["cue"].toBool())
                QApplication::beep();
            lastTest_ = result;
            server_.notify("test.formats", result);
        }
    });
    connect(&audio_, &Capture::suspended, this, [this] {
        // cool() was queued before suspended. Cancellation cannot resume a
        // warm interval, and only the active capture is affected.
        server_.notify("session.away", {});
        if (dictation_.capturing())
            dictation_.cancel();
        if (recordingMeeting()) {
            meeting_->pause();
            notify("Meeting paused. Resume the draft when you return.");
        }
    });
    watchSession(&audio_);
    connect(&audio_, &Capture::warmChanged, this, [this](bool active) {
        warm_ = active;
        releaseMic_->setVisible(active);
        publish();
    });
    connect(&audio_, &Capture::ready, this, [this](quint64 generation, const QString& id,
                                                  const QJsonObject& timing) {
        if (!dictation_.ownsCapture(generation))
            return;
        // A fallback device also emits ready. Count its use, but preserve the
        // original time to first audio and sound the optional cue only once.
        const auto* job = dictation_.current();
        const bool test = Dictation::testing(job->mode());
        if (!test)
            noteMicrophoneUse(id);
        if (job->state() != State::Starting)
            return;
        dictation_.current()->captureTiming(timing);
        startup_ = timing;
        events_.append({{Code::CaptureDispatched, timing["dispatch"].toInteger()},
                        {Code::DevicesReady, timing["discovery"].toInteger()},
                        {Code::InputOpened, timing["opened"].toInteger()},
                        {Code::FirstBuffer, timing["buffer"].toInteger()},
                        {Code::FirstWrite, timing["saved"].toInteger()},
                        {Code::InputRate, timing["rate"].toInteger()},
                        {Code::InputReused, timing["reused"].toBool()}});
        if (!test && job->preferences()["readySound"].toBool())
            QApplication::beep();
    });
    connect(&audio_, &Capture::received, &dictation_, &DictationQueue::received);
    connect(&audio_, &Capture::finished, this, [this](quint64 generation, qint64, const QString& error) {
        if (!error.isEmpty() && dictation_.ownsCapture(generation)) events_.append(Code::CaptureFailed);
    });
    connect(&audio_, &Capture::finished, &dictation_, &DictationQueue::captured);
    connect(&dictation_, &DictationQueue::preview, &overlay_, &Overlay::preview);
    connect(&dictation_, &DictationQueue::levels, &overlay_, &Overlay::levels);
    connect(&dictation_, &DictationQueue::levels, this, [this](const Levels& sample) {
        if (!server_.hasWindow())
            return;
        // Only the mic test has a meter in the library window. The live pill
        // uses the original in-process signal, regardless of window activity.
        const auto ms = sample.milliseconds();
        const auto testing = dictation_.testing();
        if (!testing && ms / 1000 == lastTimerSecond_)
            return;
        lastTimerSecond_ = ms / 1000;
        QJsonObject data{{"ms", ms}};
        if (testing && !sample.bars.isEmpty())
            data["peak"] = *std::max_element(sample.bars.cbegin(), sample.bars.cend());
        server_.notify("levels", data);
    });
    connect(&dictation_, &DictationQueue::insert, this,
            [this](quint64 tag, const QString& text, bool send) {
                const auto* job = dictation_.front();
                const QString mode = job->copyOnly() || input_.pasteMode == "copy" ? "copy" :
                                     job->automaticEnter() ? "ruleSend" : send ? "send" : "paste";
                deliveryContext_ = stopTriggers_.value(job->id(), "app/other") + "/" + mode +
                    (settings_.effective()["protectPasteFocus"].toBool() ? "/focusOn" : "/focusOff") +
                    (retried_.contains(job->id()) ? "/retry" : "/first");
                deliveryStage_ = "prepare";
                lastDelivery_ = routes_.value(job->id());
                lastDelivery_["id"] = job->id();
                lastDelivery_["stop"] = stopTriggers_.value(job->id(), "app/other");
                lastDelivery_["action"] = mode;
                lastDelivery_["protectPasteFocus"] = settings_.effective()["protectPasteFocus"];
                if (job->copyOnly() && inKol()) {
                    if (settings_.effective()["pauseOnKolFocus"].toBool())
                        dictation_.inserted(tag, "Kol has focus. Copy paused.");
                    else
                        dictation_.skipDelivery(tag);
                    return;
                }
                if (job->copyOnly() && input_.pasteMode != "copy") {
                    auto* clipboard = QApplication::clipboard();
                    clipboard->setText(text);
                    const bool copied = clipboard->text() == text;
                    if (copied)
                        events_.append(Code::Copied);
                    else {
                        events_.append({{Code::CopyFailed, int(PasteFailure::ClipboardWrite)}}, deliveryContext_ + "/prepare/none");
                        lastFailure_ = lastDelivery_;
                        lastFailure_["stage"] = deliveryStage_;
                        lastFailure_["reason"] = "ClipboardWrite";
                    }
                    dictation_.inserted(tag, copied ? QString{} : "Unable to copy the dictation.");
                    return;
                }
                input_.deliver(tag, text, send, job->automaticEnter(),
                               [this] { return inKol(); },
                               targets_.value(job->id()), job->preferences()["autoSpace"].toBool(true)
                                   ? job->preferences()["autoSpaceSeconds"].toInt(60) : 0, job->id());
            });
    connect(&input_, &Insertion::deferredRestored, this, [this](const QString& id, double ms) {
        history_.recordDeferredRestore(id, ms);
        server_.notify("history");
    });
    connect(&input_, &Insertion::milestone, &dictation_, &DictationQueue::insertionTiming);
    connect(&input_, &Insertion::milestone, this, [this](quint64, const QString& name) {
        if (name == "clipboard" || name == "dispatch" || name == "enter" || name == "entered")
            deliveryStage_ = name;
        if (name == "dispatch") {
            const auto retries = input_.status()["clipboardBusyRetries"].toInt();
            if (retries > 0)
                events_.append(Code::ClipboardBusyRetries, retries);
        }
        if ((name == "clipboardKept" || name == "clipboardReplaced") &&
            !settings_.effective()["showClipboardWarnings"].toBool(true))
            return;
        if (name == "clipboardKept")
            notify("Paste unconfirmed. Text left on clipboard.");
        if (name == "clipboardReplaced")
            notify("Kol replaced an unsupported clipboard item with your transcript.");
    });
    connect(&input_, &Insertion::automaticEnterSkipped, this,
            [this] {
                events_.append({{Code::EnterUnconfirmed, int(PasteFailure::DestinationChanged)}}, deliveryTrace());
                notify("Enter skipped. Kol could not confirm the destination.");
            });
    connect(&dictation_, &DictationQueue::retryEnter, this, [this](const QString& id) {
        if (auto* job = dictation_.find(id)) {
            const bool focused = inKol();
            if (focused && !settings_.effective()["pauseOnKolFocus"].toBool()) {
                dictation_.resolve(id, "skip");
                return;
            }
            const bool sent = !focused && input_.retryEnter();
            const auto reason = focused ? PasteFailure::KolFocused : input_.failure();
            job->enterResult(sent);
            if (!sent) {
                auto detail = deliveryContext_.section('/', 0, 3) + "/retry/enter/" +
                    (focused ? QStringLiteral("none") : input_.status()["targetCheck"].toString("none"));
                events_.append({{Code::EnterUnconfirmed, int(reason)}}, detail);
                overlay_.enterRetryHint(reason == PasteFailure::ModifiersHeld ? "Release modifiers" :
                                        reason == PasteFailure::InputBlocked ? "Input blocked" :
                                        reason == PasteFailure::AccessRevoked ? "Check access" :
                                        "Refocus input");
            }
        }
    });
    connect(&dictation_, &DictationQueue::cancelInsertion, &input_, &Insertion::cancel);
    connect(&input_, &Insertion::finished, this,
            [this](quint64 tag, const QString& message, bool enterOnly) {
                const auto reason = input_.failure();
                if (reason == PasteFailure::KolFocused &&
                    !settings_.effective()["pauseOnKolFocus"].toBool()) {
                    if (tag != lastPaste)
                        dictation_.skipDelivery(tag);
                    return;
                }
                const bool copy = input_.pasteMode == "copy";
                if (!message.isEmpty()) {
                    if (reason == PasteFailure::ClipboardChanged)
                        events_.append(Code::ClipboardReplaced, input_.status()["clipboardWaitMs"].toInteger());
                    events_.append({{enterOnly ? Code::EnterUnconfirmed :
                                   reason == PasteFailure::InputBlocked ? Code::PasteBlocked :
                                   copy ? Code::CopyFailed : Code::PasteRefused, int(reason)}}, deliveryTrace());
                    lastPasteFailure_ = QString::fromLatin1(QMetaEnum::fromType<PasteFailure>().valueToKey(int(reason)));
                    if (input_.pasteMode == "simple" && reason == PasteFailure::Unknown)
                        lastPasteFailure_ = input_.status()["lastResult"].toString(lastPasteFailure_);
                    lastFailure_ = lastDelivery_;
                    lastFailure_["stage"] = deliveryStage_;
                    lastFailure_["reason"] = lastPasteFailure_;
                    lastFailure_["trace"] = deliveryTrace();
                } else {
                    if (reason == PasteFailure::ClipboardRestore)
                        events_.append({{Code::ClipboardRestoreFailed, -1}}, deliveryTrace());
#ifdef Q_OS_WIN
                    const auto delivery = input_.status();
                    const auto read = delivery["clipboardRead"].toString();
                    if (!copy && !read.isEmpty())
                        events_.append(read == "target" ? Code::ClipboardRequested : Code::ClipboardReaderUnknown,
                                       delivery["clipboardWaitMs"].toInteger());
#endif
                    events_.append({{copy ? Code::Copied : Code::PasteSent, -1}}, deliveryTrace());
                }
                if (tag == lastPaste) {
                    if (!message.isEmpty())
                        notify(message);
                } else {
                    if (reason == PasteFailure::InputBlocked)
                        dictation_.insertionTiming(tag,"blocked");
                    if (enterOnly && reason == PasteFailure::ClipboardUnread) {
                        dictation_.inserted(tag, {}, true);
                        notify(message);
                    } else {
                        dictation_.inserted(tag, message, enterOnly);
                    }
                }
            });
    connect(&dictation_, &DictationQueue::cleanupFailed, this,
            [this](ProviderFailure reason) { events_.append(Code::CleanupFailed, int(reason)); });
    connect(&dictation_, &DictationQueue::transcriptionFailed, this,
            [this](ProviderFailure reason) { events_.append(Code::TranscriptionFailed, int(reason)); });
    connect(&dictation_, &DictationQueue::transcriptionRetried, this, [this](bool automatic) {
        events_.append(automatic ? Code::TranscriptionAutoRetry : Code::TranscriptionManualRetry);
    });
    connect(&dictation_, &DictationQueue::stage, this, [this](State state) {
        if (state == State::Starting || state == State::Transcribing || state == State::Copying) {
            if (!notice_.isEmpty()) {
                notice_.clear();
                server_.notify("notice", QString{});
            }
        }
        switch (state) {
        case State::Starting:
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
    });
    connect(&dictation_, &DictationQueue::changed, this, [this](State state) {
        if (state == State::Starting)
            return; // beginCapture presents the first frame.
        if (!dictation_.capturing())
            activeMic_.clear();
        keys_.recording(dictation_.capturing(), !screen_.selecting());
        auto* head = dictation_.front();
        if (!head || head->state() != State::NeedsAttention)
            alertedId_.clear();
        else if (head->id() != alertedId_ && (quietJobs_.contains(head->id()) || loadingValues(head->preferences())["overlay"] == "off") &&
                 !server_.hasWindow()) {
            alertedId_ = head->id();
            notify("Dictation paused. Open Kol to retry or skip.");
        }
        // ended decides whether to dismiss the pill or keep the failure visible.
        if (state != State::Idle)
            updatePill();
        else
            keys_.loadingEnter({});
        if (state == State::NeedsAttention)
            server_.notify("history");
        publish();
    });
    connect(&dictation_, &DictationQueue::ended, this,
            [this](const QString& id, const QString& message, bool cancelled) {
                if (!id.isEmpty() && comparisonId_ != id) {
                    QJsonObject result{{"id", id}, {"finished", true}, {"cancelled", cancelled},
                                       {"endedAt", QDateTime::currentMSecsSinceEpoch()},
                                       {"status", cancelled ? "cancelled" : message.isEmpty() ? "completed" : "failed"}};
                    if (routes_.contains(id))
                        result["route"] = routes_.value(id);
                    if (lastDelivery_.value("id") == id)
                        result["delivery"] = lastDelivery_;
                    if (lastFailure_.value("id") == id)
                        result["lastFailure"] = lastFailure_;
                    recentJobs_.prepend(result);
                    while (recentJobs_.size() > 24)
                        recentJobs_.removeLast();
                }
                enterRules_.ended(id);
                targets_.remove(id);
                stopTriggers_.remove(id);
                routes_.remove(id);
                retried_.remove(id);
                const bool quiet = quietJobs_.remove(id);
                if (!comparisonId_.isEmpty() && id == comparisonId_) {
                    comparisonId_.clear();
                    if (!message.isEmpty() && !message.startsWith("Microphone test complete."))
                        notify(message);
                    return;
                }
                screen_.cancel(id);
                const auto provider = managedProvider(settings_.values());
                if (sharingStats(root_,provider)) {
                    if (legacyStats_ && !quiet && !cancelled)
                        sendStats(this,provider,history_.get(id));
                    else if (!legacyStats_ && history_.shareOutcome(id,reportingID(root_,provider),provider["id"].toString()))
                        reportTimer_.start(5000);
                }
                if (!cancelled || !message.isEmpty())
                    events_.append(message.isEmpty() ? Code::Completed : Code::Problem);
                pruneHistory();
                if (!id.isEmpty() && history_.get(id)["hasAudio"].toBool())
                    compressRecording(this, history_.audioPath(id), [this] { server_.notify("history"); });
                if (dictation_.busy()) {
                    if (!message.isEmpty())
                        notify(message);
                    server_.notify("history");
                    return;
                }
                bool displayed = false;
                if (!quiet && !cancelled && !message.isEmpty() &&
                    !message.startsWith("Microphone test complete.")) {
                    const auto row = history_.get(id);
                    auto summary = message;
                    if (summary.startsWith("Provider rate or quota limit reached")) {
                        const auto provider = row["provider"].toString();
                        const auto name = provider == "groq"     ? "Groq"
                                          : provider == "openai" ? "OpenAI"
                                                                 : "Provider";
                        summary = QString("%1 rate or quota limit reached").arg(name);
                    }
                    if (summary.startsWith("Enter was not sent"))
                        summary = "Enter not sent";
                    displayed = overlay_.problem(summary, row.isEmpty() ? QString{} : id);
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
    connect(&overlay_, &Overlay::resolve, this, [this](const QString& id, const QString& action) {
        if (action == "providers")
            return show("providers");
        if (const auto e = resolveJob(id, action); !e.isEmpty())
            notify(e);
    });
    enterClock_.start();
    connect(&overlay_, &Overlay::toggleEnter, this, &Desktop::toggleEnter);
    connect(&overlay_, &Overlay::stop, this, [this] {
        if (dictation_.capturing()) stopTriggers_[dictation_.id()] = "overlay/stop";
        dictation_.stop();
    });
    connect(&overlay_, &Overlay::cancel, this, [this] { dictation_.cancel(); });
    connect(&keys_, &Shortcuts::pressed, this, [this](const QString& id, const QString& binding) {
        if (id == "toggleEnter")
            return toggleEnter();
        if (dictation_.capturing() && (id == "send" || id == "ruleStop" || id == "reverseRule" || id == "stop" || id == "toggle"))
            stopTriggers_[dictation_.id()] = binding + "/" + id;
        const auto error = action(id, Dictation::Mode::Test, binding);
        if (error == "Five dictations pending" && overlay_.showCapacity())
            return;
        if (!error.isEmpty())
            notify(error);
    });
    connect(&keys_, &Shortcuts::pasteTimedOut, this,
            [this] { notify("Paste cancelled. Release the modifier keys and try the shortcut again."); });
    connect(&keys_, &Shortcuts::taken, this,
            [this](const QString& id) { server_.notify("shortcuts.taken", keys_.status()["requested"].toObject()[id]); });
    connect(&keys_, &Shortcuts::released, this, [this](const QString& id, const QString& binding) {
        if (id == "hold" && dictation_.mode() == Dictation::Mode::Hold && dictation_.capturing()) {
            stopTriggers_[dictation_.id()] = binding + "/hold";
            dictation_.stop();
        }
    });
    connect(&keys_, &Shortcuts::interrupted, this, [this] {
        if (dictation_.mode() == Dictation::Mode::Hold && dictation_.capturing())
            dictation_.cancel();
    });
    connect(&keys_, &Shortcuts::changed, this, [this] {
        events_.append(Code::Shortcuts, keys_.status()["assigned"].toObject().size());
        if (!keys_.status()["error"].toString().isEmpty()) events_.append(Code::ShortcutFailed);
        server_.notify("shortcuts", keys_.status());
    });
    connect(&input_, &Insertion::changed, this, [this] {
        const auto status = input_.status();
        server_.notify("input", status);
        if (renewingAccess_ && !status["pending"].toBool()) {
            renewingAccess_ = false;
            // Keep the revocation across a denied or interrupted re-approval.
            if (status["ready"].toBool()) {
                if (auto error = settings_.update({{"pasteRevoked", false}}); !error.isEmpty())
                    return notify(error);
                configureInput();
                server_.notify("settings", snapshot());
            }
        }
        if (restoringAccess_)
            QTimer::singleShot(0, this, &Desktop::checkAccess);
    });
    auto* devices = new QMediaDevices(this);
    connect(devices, &QMediaDevices::audioInputsChanged, this, [this] {
        audio_.devicesChanged();
        if (meeting_)
            meeting_->devicesChanged();
        refreshDevices(true);
    });
    QTimer::singleShot(0, this, [this] { deviceSnapshot(); });
    connect(&audio_, &Capture::opened, this,
            [this](quint64 generation, const QString& id, bool switchedInput) {
                if (!dictation_.ownsCapture(generation))
                    return;
                activeMic_ = id;
                server_.notify("microphone", id);
                if (switchedInput && !server_.hasWindow())
                    notify("Recording continues on the next available microphone.");
            });
}
// Only local preferences remember endpoint names. Never mix offline rows into capture candidates.
static QJsonObject rememberedInputs(const QString& root, const QJsonArray& connected,
                                    const QString& forget = {}) {
    QSettings file(root + "/microphones.ini", QSettings::IniFormat);
    const auto previous = QJsonDocument::fromJson(file.value("inputs").toByteArray()).object();
    auto names = previous;
    if (!forget.isEmpty())
        names.remove(forget);
    for (const auto& entry : connected) {
        const auto id = entry.toObject()["id"].toString();
        if (!id.isEmpty())
            names.insert(id, entry.toObject()["name"]);
    }
    if (names != previous)
        file.setValue("inputs", QJsonDocument(names).toJson(QJsonDocument::Compact));
    return names;
}
QJsonObject Desktop::deviceSnapshot() {
    if (!devicesLoaded_) {
        devices_ = history_.withUsage(Capture::devices());
        devicesLoaded_ = true;
    }
    auto offline = rememberedInputs(root_, devices_);
    for (const auto& item : settings_.effective()["microphones"].toArray()) {
        const auto id = item.toObject()["id"].toString();
        if (!offline.contains(id))
            offline.insert(id, QString());
    }
    for (const auto& device : devices_)
        offline.remove(device.toObject()["id"].toString());
    QJsonArray missing;
    for (auto it = offline.begin(); it != offline.end(); ++it)
        missing.append(QJsonObject{{"id", it.key()}, {"name", it.value()}});
    QString automatic;
    const auto order = Capture::candidates(devices_, settings_.effective(), &automatic);
    return {{"devices", devices_},
            {"offlineMics", history_.withUsage(missing)},
            {"microphoneOrder", QJsonArray::fromStringList(order)},
            {"automaticMic", automatic}};
}
void Desktop::noteMicrophoneUse(const QString& id) {
    // Let the first audio notification and optional cue run before the SQLite write.
    QTimer::singleShot(0, this, [this, id] {
        if (history_.countMicrophone(id))
            refreshDevices();
    });
}
void Desktop::refreshDevices(bool hardwareChanged) {
    if (hardwareChanged || !server_.hasWindow())
        devicesLoaded_ = false;
    if (!server_.hasWindow()) {
        if (hardwareChanged)
            rememberedInputs(root_, Capture::devices());
        return;
    }
    if (devicesLoaded_)
        devices_ = history_.withUsage(devices_);
    server_.notify("devices", deviceSnapshot());
}
void Desktop::clearOpeningIndicator() {
#ifdef Q_OS_WIN
    openingIndicator_.stop();
    if (tray_.icon().cacheKey() != QApplication::windowIcon().cacheKey()) {
        tray_.setIcon(QApplication::windowIcon());
        tray_.setToolTip("Kol");
    }
#endif
}
void Desktop::prepareWindow() {
#ifdef Q_OS_WIN
    // Compile the window in its own process while idle. It has no ticket,
    // settings, history or visible window until the user actually opens Kol.
    QTimer::singleShot(1500, this, [this] {
        if (quitting_ || ui_.state() != QProcess::NotRunning || server_.hasWindow())
            return;
        if (dictation_.busy() || recordingMeeting() || importing_) {
            prepareWindow();
            return;
        }
        preparing_ = true;
        stripCredentials(ui_);
        ui_.setStandardOutputFile(QProcess::nullDevice());
        ui_.setStandardErrorFile(QProcess::nullDevice());
        ui_.start(sibling("kol-window"), {"--prepare"});
    });
#endif
}
void Desktop::show(const QString& page, const QString& activation) {
    // A cold launch receives the grant in QProcess::started.
    if (ui_.state() == QProcess::Running)
        allowLibraryActivation(ui_);
    page_ = recordingMeeting() ? "meeting:" + meeting_->id() : page;
    if (server_.hasWindow()) {
        if (!windowOpen_)
            return; // init consumes the most recent requested page.
        windowClock_.start();
        events_.append(Code::WindowReactivated, 0);
        server_.notify("show", page_);
        // Plasma grants focus to the tray process, but the window lives in kol-window.
        if (!activation.isEmpty())
            server_.notify("activate", activation);
        return;
    }
    if (!preparing_ && ui_.state() != QProcess::NotRunning)
        return;
    windowClock_.start();
    events_.append(preparing_ ? Code::WindowPrepared : Code::WindowRequested, 0);
#ifdef Q_OS_WIN
    openingIndicator_.start(200);
#endif
    if (!std::exchange(preparing_, false)) {
        stripCredentials(ui_);
        if (!activation.isEmpty()) {
            auto env = ui_.processEnvironment();
            env.insert("XDG_ACTIVATION_TOKEN", activation);
            ui_.setProcessEnvironment(env);
        }
        ui_.setStandardOutputFile(QProcess::nullDevice());
        ui_.setStandardErrorFile(QProcess::nullDevice());
        ui_.start(sibling("kol-window"), QStringList{"--attach"});
    }
    ui_.write(frame({{"socket", socketPath(root_)}, {"ticket", server_.windowTicket()}, {"timings", true}}));
    ui_.closeWriteChannel();
    events_.append(Code::WindowStarted);
}
void Desktop::quit() {
    if (recordingMeeting()) {
        show();
        notify("Pause or finish the meeting before quitting.");
        return;
    }
    if (importing_) {
        notify("Wait for the local import to finish.");
        return;
    }
    if (dictation_.busy()) {
        notify(dictation_.quitReason());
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
    const auto& prefs = settings_.effective();
    const bool meeting = recordingMeeting();
    meetingAction_->setVisible(prefs["featureMeetings"].toBool());
    meetingAction_->setText(meeting ? "Return to meeting" : "New meeting…");
    file_->setVisible(prefs["featureFiles"].toBool() && !workbenchPath().isEmpty());
    youtube_->setVisible(prefs["featureYouTube"].toBool() && !workbenchPath().isEmpty());
    rules_->setVisible(prefs["featureRules"].toBool());
    const auto recording = dictation_.capturing();
    const auto busy = dictation_.busy() || importing_;
    toggle_->setText(recording ? "Stop dictation" : "Start dictation");
    toggle_->setEnabled(recording || (!meeting && !importing_ && dictation_.canStart(prefs["allowQueue"].toBool())));
    const auto* current = dictation_.current();
    send_->setEnabled(recording && current && current->mode() == Dictation::Mode::Toggle &&
                      current->preferences()["paste"].toBool() && !current->copyOnly());
    cancel_->setEnabled(dictation_.busy());
    const QString tip = meeting ? "Kol · Recording meeting" : dictation_.state() == State::Starting ? "Kol · Starting microphone" :
                        recording ? "Kol · Recording" : warm_ ? "Kol · Microphone warm" :
                        busy ? "Kol · Working" : "Kol";
#ifdef KOL_KDE_TRAY
    if (kdeTray_)
        kdeTray_->setToolTipTitle(tip);
    else
#endif
        tray_.setToolTip(tip);
    auto snapshot=status();
    snapshot["route"]=lastRoute_;
    server_.notify("status", snapshot);
}
QJsonObject Desktop::status() const {
    return {{"state", QMetaEnum::fromType<State>().valueToKey(int(dictation_.state()))},
            {"windowOpen", windowOpen_},
            {"meetingRecording", recordingMeeting()},
            {"canStart", !recordingMeeting() && !importing_ && dictation_.canStart(settings_.effective()["allowQueue"].toBool())},
            {"jobs", dictation_.status()},
            {"capacity", settings_.effective()["allowQueue"].toBool() ? 5 : 1},
            {"busy", dictation_.busy() || importing_},
            {"importing", importing_},
            {"recording", dictation_.capturing()},
            {"warm", warm_},
            {"startup", startup_},
            {"organization", organizationStatus()},
            {"update",updateStatus()},
            {"updateError",updateError_},
#ifdef Q_OS_WIN
            {"overlayDisplay", overlay_.displayMetrics()},
#endif
            {"test", dictation_.testing()},
            {"comparing", !comparisonId_.isEmpty()},
            {"lastApp", lastApp_},
            {"pasteMode", settings_.effective()["plasmaPaste"]},
            {"pasteStatus", input_.status()},
            {"overlayDesktopWarning", overlayDesktopWarning_},
            {"lastPasteFailure", lastPasteFailure_},
            {"canSend", send_ && send_->isEnabled()},
            {"id", dictation_.id()},
            {"version", KOL_VERSION}};
}
QJsonObject Desktop::snapshot() {
    auto visible = settings_.effective();
    auto locked = managedFeatures(settings_.values());
    if (workbenchPath().isEmpty()) {
        for (const auto* key : {"featureFiles", "featureYouTube", "featureShared"}) {
            visible[key] = false;
            locked[key] = false;
        }
    }
    const auto devices = deviceSnapshot();
    auto state=status();
    state["route"]=lastRoute_;
    auto cleanupPrefs = settings_.effective();
    cleanupPrefs["cleanup"] = true;
    const Submission cleanup{true, requestSnapshot(cleanupPrefs), {}, {}};
    const auto initial = defaults();
    auto appearance = subset(initial, overlayKeys());
    for (const auto* key : {"theme","accentColor","colorsLinked","backgroundColor","foregroundColor"})
        appearance[key] = initial[key];
    appearance["overlayPreset"]="";
    return {
        {"meeting", meeting_ ? meeting_->status() : QJsonObject{}},
        {"modsInstalled", settings_.effective()["featureMods"].toBool() && modsInstalled()},
        {"managedFeatures", locked},
        {"importProgress", importProgress_},
        {"writing", writingModels()},
        {"imageCapable", cleanup.supportsImage()},
        {"appearanceDefaults", appearance},
        {"settings", visible},
        {"profileSources", resolveSettings(settings_.values()).sources},
        {"profileKeys", QJsonArray::fromStringList(profileKeys())},
        {"cleanupKeys", QJsonArray::fromStringList(cleanupKeys())},
        {"overlayKeys", QJsonArray::fromStringList(overlayKeys())},
        {"loadingKeys", QJsonArray::fromStringList(loadingKeys())},
        {"overlayDefaults", builtInOverlays()},
        {"overlayInitial",subset(initial,overlayKeys())},
        {"systemReducedMotion", systemReducedMotion()},
        {"defaultPasteMode", initial["plasmaPaste"]},
        {"needsPasteAccess", needsPasteAccess(settings_.effective())},
        {"state", state},
        {"activeMic", activeMic_},
        {"fileJobs", workbench_.jobs()},
        {"devices", devices["devices"]},
        {"offlineMics", devices["offlineMics"]},
        {"microphoneOrder", devices["microphoneOrder"]},
        {"automaticMic", devices["automaticMic"]},
        {"shortcuts", keys_.status()},
        {"input", input_.status()},
        {"models", dictationModels()},
        {"notice", notice_},
        {"page", page_},
        {"platform", QSysInfo::kernelType()}};
}
QString Desktop::resolveJob(const QString& id, const QString& action) {
    if (action == "cancel")
        return dictation_.cancel(id);
    auto* job = dictation_.find(id);
    if (job && action == "retry") retried_.insert(id);
    if (job && job->issue() == Dictation::Issue::Paste && (action == "retry" || action == "copy"))
        events_.append(action == "copy" ? Code::CopyInstead : Code::PasteRetry);
    if (action == "omit" && job && job->wantsImage() && job->state() != State::Cleaning) {
        screen_.cancel(id);
        job->omitScreenshot();
        updatePill();
        publish();
        return {};
    }
    return dictation_.resolve(id, action);
}
QString Desktop::action(const QString& command, Dictation::Mode testMode, const QString& binding) {
    if (quitting_)
        return "Kol is waiting for active requests before quitting.";
    if (importing_ && command != "open")
        return "Wait for the local import to finish.";
    if (command == "open") {
        if (!binding.isEmpty())
            events_.append(Code::WindowShortcut);
        show();
        return {};
    }
    if (command == "cool") {
        audio_.cool();
        return {};
    }
    if (command == "copy-last") {
        if (input_.busy())
            return "Finish pasting before copying the last text.";
        checkRetention();
        const auto text = history_.lastText();
        if (text.isEmpty())
            return "No saved text yet.";
        auto* clipboard = QApplication::clipboard();
        clipboard->setText(text);
        return clipboard->text() == text ? QString{} : "Unable to copy the dictation.";
    }
    if (recordingMeeting())
        return "Pause or finish the meeting first. Dictation shortcuts do not control meetings.";
    if (command == "cancel")
        return dictation_.cancel();
    if (command == "send")
        return dictation_.stop(true);
    if (command == "ruleStop" || command == "reverseRule") {
        if (canEnter_ && dictation_.capturing()) {
            if (command == "reverseRule")
                enterRules_.reverseOnce();
            else
                enterRules_.selectRules();
            applyEnterDecision();
        }
        return dictation_.stop();
    }
    if (command == "stop") {
        // Explicit Stop stays paste-only, unless the user chose Enter on the pill.
        if (canEnter_ && !enterClicked_ && dictation_.capturing()) {
            dictation_.current()->ruleEnter(false, false);
            lastRoute_["enter"] = false;
        }
        return dictation_.stop();
    }
    if (command == "toggle" && dictation_.capturing()) {
        if (dictation_.mode() == Dictation::Mode::Hold)
            return "Release the held shortcut to stop.";
        return dictation_.stop();
    }
    if (command == "pasteLast") {
        if (inKol())
            return {};
        if (!settings_.effective()["paste"].toBool())
            return "Paste last text is unavailable in history-only mode. Copy the text from the Library.";
        if (dictation_.busy() || input_.busy())
            return "Finish the current recording first.";
        checkRetention();
        const auto text = history_.lastText();
        if (text.isEmpty())
            return "There is no saved text to paste.";
        // A pinned app may keep the keyboard backend ready while the
        // independent global Copy last text shortcut must still only copy.
        if (settings_.effective()["plasmaPaste"] == "copy" && input_.pasteMode != "copy") {
            auto* clipboard = QApplication::clipboard();
            clipboard->setText(text);
            return clipboard->text() == text ? QString{} : "Unable to copy the dictation.";
        }
        input_.mark(false);
        deliveryContext_ = binding + QStringLiteral("/pasteLast/paste/") +
            (settings_.effective()["protectPasteFocus"].toBool() ? "focusOn" : "focusOff") + "/first";
        deliveryStage_ = "prepare";
        lastDelivery_ = {{"trigger", binding}, {"action", "pasteLast"},
                         {"protectPasteFocus", settings_.effective()["protectPasteFocus"]}};
        input_.paste(lastPaste, text, false);
        return {};
    }
    if (command != "toggle" && command != "hold" && command != "start" &&
        command != "ruleStart" && command != "quick" && command != "test")
        return "Unknown recording command.";
    if (command != "test" && !settings_.effective()["onboarded"].toBool()) {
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
    clock_.start();
    const auto target = command == "test" ? Destination{} : destination(settings_.effective()["featureRules"].toBool());
    auto resolved = resolveDestination(settings_.values(), target);
    if (!resolved.error.isEmpty())
        return resolved.error;
    auto prefs = resolved.values;
    if (!dictation_.canStart(command != "test" && prefs["allowQueue"].toBool()))
        return dictation_.status().size() >= 5 ? "Five dictations pending"
                                               : "Another operation is still in progress.";
    if (command == "test") {
        canEnter_ = false;
        overlay_.setEnter(false, false);
        return dictation_.start(prefs, testMode);
    }
    lastApp_ = target.apps.value(0);
    QString origin = resolved.site ? "Site rule" : !resolved.app.isEmpty() ? "App rule"
                     : !prefs["activeProfile"].toString().isEmpty() ? "Profile" : "Defaults";
    if (!prefs["featureCleanup"].toBool())
        prefs["cleanup"] = false;
    selectDelivery(prefs, input_.pasteMode);
    QScopedValueRollback quick(quickStart_, command == "quick");
    if (quickStart_) {
        prefs["overlay"] = "off";
        prefs["loadingOverrides"] = QJsonObject{};
    }
    const auto delivery = !prefs["paste"].toBool()         ? "history"
                          : prefs["plasmaPaste"] == "copy" ? "copy"
                                                           : "paste";
    const auto mode = command == "hold" ? Dictation::Mode::Hold : Dictation::Mode::Toggle;
    enterClicked_ = false;
    canEnter_ = mode == Dictation::Mode::Toggle && delivery == QStringLiteral("paste") &&
                input_.pasteMode != "copy";
    enterRules_.begin(target, resolved, command == "ruleStart", enterClock_.elapsed());
    const bool autoEnter = canEnter_ && enterRules_.usingRules() && enterRules_.enabled();
    overlay_.setEnter(autoEnter, canEnter_);
    lastRoute_ = {{"delivery", delivery},          {"origin", origin},
                  {"sources", resolved.references}, {"app", resolved.app},
                  {"rules", resolved.ruleOrder},
                  {"provider", prefs["provider"]}, {"model", prefs["model"]},
                  {"cleanup", prefs["cleanup"]},   {"enter", autoEnter}};
    recordingTarget_ = target;
    recordingRules_ = settings_.values();
    const auto error = dictation_.start(prefs, mode, false, resolved.app);
    if (!error.isEmpty() || !dictation_.current())
        return error;
    lastRoute_["trigger"] = binding;
    lastRoute_["command"] = command;
    lastRoute_["id"] = dictation_.id();
    lastRoute_["protectPasteFocus"] = prefs["protectPasteFocus"];
    routes_[dictation_.id()] = lastRoute_;
    const bool guard = !prefs["allowCrossAppEnter"].toBool() || prefs["protectPasteFocus"].toBool();
    dictation_.current()->ruleEnter(autoEnter, guard);
    // Bind delivery to the same tab that supplied the rule. A second request
    // here can capture a different tab while the first frame is starting.
    // A loading-time toggle can request guarded Enter even without a rule shortcut.
    const bool mayUseRuleStop = canEnter_ && guard;
    if (prefs["paste"].toBool() && !dictation_.current()->copyOnly() &&
        (prefs["protectPasteFocus"].toBool() || mayUseRuleStop))
        rememberTarget(dictation_.id(), target.app(), target.context);
    if (dictation_.capturing() && dictation_.current()->wantsImage())
        screen_.prepare(dictation_.id(), prefs, target.window);
    return error;
}
QString Desktop::configure(const QJsonObject& patch) {
    if (meeting_ && meeting_->working() && !patch["featureMeetings"].toBool(true))
        return "Finish meeting capture and transcription before hiding Meetings.";
    // A stale settings window must not hide the only controls for an
    // active transcription, including a job started by another client.
    for (const auto& job : workbench_.jobs()) {
        const auto key = job.toObject()["kind"] == "file" ? "featureFiles" : "featureYouTube";
        if (patch.contains(key) && !patch[key].toBool())
            return "Pause or finish active transcriptions before disabling this source.";
    }
    // The audio/provider job has its own snapshot. Only shared resources
    // such as an in-flight clipboard transaction need a save barrier.
    if (dictation_.busy()) {
        for (const auto* key : {"paste", "plasmaPaste", "protectPasteFocus", "checkClipboardAvailability", "requireClipboardRead",
                                "keepTranscriptOnClipboard", "keepAudio", "keepText",
                                "keepCanceledAudio",
                                "audioDays", "textDays", "shortcutBindings", "shortcutHoldMs", "toggle", "send", "hold", "open", "pasteLast"}) {
            if (patch.contains(key) && patch[key] != settings_.effective()[key])
                return "Finish pending dictations before changing this setting.";
        }
    }
    const auto raw = settings_.values();
    const auto before = settings_.effective();
    const bool routesChanged = patch.contains("appRules") || patch.contains("siteRules") || patch.contains("profiles") ||
                               patch.contains("featureRules") || patch.contains("activeProfile") ||
                               patch.contains("delivery");
    if (routesChanged && (dictation_.busy() || input_.busy())) {
        auto next = raw;
        for (auto it = patch.begin(); it != patch.end(); ++it)
            next.insert(it.key(), it.value());
        if (needsPasteAccess(before) != needsPasteAccess(resolveSettings(next).values))
            return "Finish pending dictations before changing paste access.";
    }
    if ((patch.contains("paste") || patch.contains("keepText")) &&
        !patch["paste"].toBool(before["paste"].toBool()) &&
        !patch["keepText"].toBool(before["keepText"].toBool()))
        return "History-only dictation requires Save text. Choose paste or copy before turning it off.";
    if (!before["screenEnabled"].toBool() && patch["screenEnabled"].toBool() && !requestScreenAccess())
        return "Allow Screen Recording for Kol in System Settings, then enable screenshot context again.";
    if (auto error = settings_.update(patch); !error.isEmpty())
        return error;
    const auto& prefs = settings_.effective();
    const bool onboarding = !before["onboarded"].toBool() && prefs["onboarded"].toBool();
    for (const auto* key : {"ruleEnterDefault", "enterOverrideSeconds", "appRules", "siteRules", "featureRules"})
        if (before[key] != prefs[key])
            enterRules_.clear();
    const bool bindingsChanged = shortcutActions(before) != shortcutActions(prefs) ||
                                 before["shortcutHoldMs"] != prefs["shortcutHoldMs"] ||
                                 before["paste"] != prefs["paste"];
    if (bindingsChanged || onboarding) {
        const auto problem = prefs["onboarded"].toBool() ? keys_.update(prefs) : keys_.check(prefs);
        if (!problem.isEmpty()) {
            if (const auto error = settings_.update(raw); !error.isEmpty())
                return problem + " " + error;
            return problem + " The previous shortcut settings were kept.";
        }
    }
    if (before["startAtLogin"] != prefs["startAtLogin"] || before["startupMethod"] != prefs["startupMethod"] ||
        (prefs["startAtLogin"].toBool() && before["showAtLogin"] != prefs["showAtLogin"])) {
        const auto method = prefs["startupMethod"].toString();
        const bool enabled = prefs["startAtLogin"].toBool();
        const bool missing = method == "gitbash" && (enabled || before["startupMethod"] != method) &&
                             gitBashPath().isEmpty();
        if (auto error = missing ? QString(missingGit) : loginItem(enabled, method, prefs["showAtLogin"].toBool());
            !error.isEmpty()) {
            settings_.update(raw);
            if (before["onboarded"].toBool())
                keys_.update(before);
            return error;
        }
    }
    if (before["featureMods"] != prefs["featureMods"]) {
        setModsEnabled(prefs["featureMods"].toBool());
        workbench_.detach(); // Reload the worker's policy before the next request.
    }
    if (before["autoUpdate"] != prefs["autoUpdate"] || before["startupMethod"] != prefs["startupMethod"]) {
        updateError_.clear();
        if (prefs["autoUpdate"].toBool() && updateInstalled())
            updateTimer_.start(10000);
    }
    for (const auto* key : {"raceSpeech", "raceCleanup"}) {
        if (before[key].toBool() && !prefs[key].toBool())
            for (const auto& row : dictation_.status())
                if (auto* job = dictation_.find(row.toObject()["id"].toString()))
                    job->disableRace(key);
    }
    if (before["retryUnconfirmed"].toBool() && !prefs["retryUnconfirmed"].toBool()) {
        for (const auto& row : dictation_.status())
            if (auto* job = dictation_.find(row.toObject()["id"].toString()))
                job->disableUnconfirmedRetry();
    }
    if ((before["screenEnabled"].toBool() && !prefs["screenEnabled"].toBool()) ||
        (before["featureCleanup"].toBool() && !prefs["featureCleanup"].toBool())) {
        for (const auto& row : dictation_.status()) {
            if (auto* job = dictation_.find(row.toObject()["id"].toString())) {
                screen_.cancel(job->id());
                if (prefs["featureCleanup"].toBool())
                    job->omitScreenshot();
                else
                    job->disableCleanup();
            }
        }
        updatePill();
    }
    for (const auto* key : {"warmSeconds", "preRoll", "nativeInput", "device", "microphones", "micFallback"})
        if (before[key] != prefs[key]) {
            audio_.cool();
            break;
        }
    // Follow a bundled preset into the editable copy made on its first
    // change. Leave a recording with a distinct per-app preset alone.
    const auto* current = dictation_.current();
    const bool follow = current && !quietJobs_.contains(current->id()) &&
                        current->preferences()["activeProfile"] == prefs["activeProfile"] &&
                        livePreset_ == before["overlayPreset"].toString();
    if (follow)
        livePreset_ = prefs["overlayPreset"].toString();
    if ((!dictation_.busy() || follow) &&
        (before["accentColor"] != prefs["accentColor"] ||
         subset(before, overlayKeys()) != subset(prefs, overlayKeys()))) {
        overlay_.configure(prefs);
        if (before["overlay"] != prefs["overlay"] ||
            (before["loadingOverrides"] != prefs["loadingOverrides"] &&
             loadingValues(before)["overlay"] != loadingValues(prefs)["overlay"]))
            updatePill();
    }
    const bool inputChanged = onboarding || before["paste"] != prefs["paste"] ||
                              before["plasmaPaste"] != prefs["plasmaPaste"] ||
                              before["keepTranscriptOnClipboard"] != prefs["keepTranscriptOnClipboard"] ||
                              before["checkClipboardAvailability"] != prefs["checkClipboardAvailability"] ||
                              before["requireClipboardRead"] != prefs["requireClipboardRead"] ||
                              before["protectPasteFocus"] != prefs["protectPasteFocus"] ||
                              before["pasteRevoked"] != prefs["pasteRevoked"] ||
                              (routesChanged && needsPasteAccess(before) != needsPasteAccess(prefs));
    if (inputChanged && prefs["onboarded"].toBool() && !dictation_.busy()) {
        configureInput();
        checkAccess();
    }
    if (before["audioDays"] != prefs["audioDays"] || before["textDays"] != prefs["textDays"]) {
        if (!pruneHistory())
            return "Settings saved. Some expired items could not be removed.";
        server_.notify("history");
    }
    if (patch.contains("customProviders") || patch.contains("pendingEnrollment"))
        scheduleOrganization(raw);
    if (inputChanged || before["allowQueue"] != prefs["allowQueue"] ||
        before["featureMeetings"] != prefs["featureMeetings"] ||
        before["featureFiles"] != prefs["featureFiles"] ||
        before["featureYouTube"] != prefs["featureYouTube"] ||
        before["featureRules"] != prefs["featureRules"])
        publish();
    return {};
}
void Desktop::handle(QLocalSocket* socket, int id, const QString& cmd, const QJsonObject& args,
                     bool window) {
    auto reply = [this, socket = QPointer<QLocalSocket>(socket), id](const QJsonObject& result) {
        server_.reply(socket, id, result);
    };
    route(cmd, args, window, reply);
}
void Desktop::route(const QString& cmd,const QJsonObject& args,bool window,const Reply& reply) {
    if (quitting_) {
        reply(problem("Kol is waiting for active requests before quitting."));
        return;
    }
    const auto& policy = settings_.effective();
    if (!window && !policy["featureCli"].toBool() &&
        cmd != "show" && cmd != "status" && cmd != "setup.stop" && cmd != "setup.status" &&
        !cmd.startsWith("browser."))
        return reply(problem("Command line access is disabled."));
    if (cmd.startsWith("mods.") && !policy["featureMods"].toBool())
        return reply(problem("Desktop Mods is disabled."));
    if (cmd.startsWith("browser.") && (!policy["featureBrowser"].toBool() || !policy["featureRules"].toBool()))
        return reply(problem("Browser integration is disabled."));
    if (cmd == "control") return control(args,reply);
    const auto key = args["id"].toString();
    if (window && cmd.startsWith("meeting."))
        return meetingCommand(cmd.mid(8), args, reply);
    if (recordingMeeting() && (cmd == "quit" || cmd.startsWith("history.retry") ||
                               cmd == "history.retranscribe" || cmd == "history.cleanup"))
        return reply(problem("Pause or finish the meeting first."));
    if (cmd == "status") {
        if (!window && !policy["featureCli"].toBool()) {
            // Setup only needs to know whether an existing session can close.
            // Do not expose the queue, provider, last app or delivery history.
            return reply(ok(QJsonObject{
                {"state", QMetaEnum::fromType<State>().valueToKey(int(dictation_.state()))},
                {"windowOpen", windowOpen_}, {"meetingRecording", recordingMeeting()},
                {"busy", dictation_.busy() || importing_}, {"importing", importing_},
                {"recording", dictation_.capturing()}}));
        }
        return reply(ok(status()));
    }
    if (cmd.startsWith("update."))
        return reply(updateCommand(cmd,args));
    if (cmd == "organization.status")
        return reply(ok(organizationStatus()));
    if (cmd == "organization.cancelPending") {
        if (walletBusy_)
            return reply(problem("Wait for the current wallet operation to finish."));
        const auto pending = settings_.values()["pendingEnrollment"].toObject();
        if (pending.isEmpty())
            return reply(problem("No organization enrollment is pending."));
        if (const auto error = configure({{"pendingEnrollment", QJsonObject{}}}); !error.isEmpty())
            return reply(problem(error));
        server_.notify("settings", snapshot());
        return clearEnrollmentKey(pending, [reply](const QString& error) { reply(checked(error)); });
    }
    if (cmd == "organization.refresh")
        return checkOrganization(reply);
    if (window && cmd == "organization.connect") {
        const auto url = organizationUrl(args["url"].toString());
        if (url.isEmpty())
            return reply(problem("Enter an HTTPS organization URL without credentials, query or fragment."));
        return checkOrganization(reply, url);
    }
    if (window && cmd == "organization.defaults") {
        const auto row = workProvider(settings_.values());
        if (row.isEmpty() || row["id"] != args["id"])
            return reply(problem("Check the connected organization and try again."));
        if (!idleForProviderChange())
            return reply(problem("Finish recording or processing before changing defaults."));
        auto patch = workDefaults(row);
        rememberWorkChoices(settings_.values(), patch);
        const auto issue = configure(patch);
        return reply(issue.isEmpty() ? ok(snapshot()) : problem(issue));
    }
    if (cmd == "setup.status" || cmd == "setup.stop") {
        const bool stop = cmd == "setup.stop";
        if (stop && args.contains("updatePid") &&
            (args["updatePid"].toInteger() != QCoreApplication::applicationPid() || !idleForUpdate()))
            return reply(problem("Automatic update deferred until Kol is idle in the tray."));
#ifdef Q_OS_WIN
        if (stop && args.contains("updatePid") && settings_.values()["startupMethod"] == "gitbash" &&
            gitBashPath().isEmpty())
            return reply(problem(missingGit));
#endif
        if (stop && (recordingMeeting() || dictation_.busy() || importing_ || walletBusy_ ||
                     workbench_.busy() || input_.busy() || screen_.selecting()))
            return reply(problem("Kol is busy. Finish recording or processing before updating."));
        if (stop && args.contains("updatePid") && updateAction_=="rollback") {
            const auto back=updateStatus()["previous"].toString();
            if (back.isEmpty() || !settings_.values()["pendingEnrollment"].toObject().isEmpty())
                return reply(problem("Finish enrollment before restoring a previous version."));
            // 4.2 does not know the rollback hold in updates.ini.
            if (belowVersion(back,"4.3.0"))
                if (auto error=settings_.update({{"autoUpdate",false}}); !error.isEmpty())
                    return reply(problem(error));
            QSettings file(root_+"/updates.ini",QSettings::IniFormat);
            file.setValue("restoring",true);
        }
        reply(ok(QJsonObject{{"version", KOL_VERSION}, {"pid", QCoreApplication::applicationPid()},
                            {"windowOpen", windowOpen_}, {"onboarded", settings_.values()["onboarded"]},
                            {"startupMethod", settings_.values()["startupMethod"]},
                            {"launchId", qEnvironmentVariable("KOL_SETUP_LAUNCH")},
                            {"shortcutError", keys_.status()["error"]}}));
        // Use the tray's normal Quit path. An open window flushes pending edits
        // and can decline to close while work is outstanding.
        if (stop)
            quit();
        return;
    }
    if (cmd == "show") {
        show(args["page"].toString());
        reply(ok());
        return;
    }
    if (window && cmd == "queue.changeSpeech") {
        const auto prefs = settings_.effective();
        auto* job = dictation_.find(key);
        const auto source = requestSnapshot(prefs).value(prefs["provider"].toString() + "Source");
        if (!job || job != dictation_.front() || args["mods"].toBool() != (source == "mods") ||
            args["provider"] != prefs["provider"] ||
            args["model"] != prefs["model"])
            return reply(problem("The recording or model changed. Check your selection and retry."));
        return reply(checked(job->changeSpeech(prefs)));
    }
    if (cmd == "queue.resolve") {
        const auto op = args["action"].toString();
        reply(checked(resolveJob(key, op)));
        return;
    }
    if (window && cmd == "test.formats") {
        reply(checked(action("test", args["startup"].toBool() ? Dictation::Mode::StartupBenchmark
                                                             : Dictation::Mode::CompareFormats)));
        return;
    }
    if (cmd == "record") {
        if (args.contains("dictationId") && args["dictationId"].toString() != dictation_.id())
            return reply(problem("The active dictation changed. Check the recording controls."));
        const auto error = action(args["command"].toString());
        reply(error.isEmpty() ? ok(status()) : problem(error));
        return;
    }
    if (cmd.startsWith("history."))
        checkRetention();
    if (cmd == "diagnostics") {
        reply(ok(events_.diagnostics()));
        return;
    }
    if (window && cmd == "diagnostics.recent") {
        auto result = events_.diagnostics(true);
        result["lastReport"] = lastReport_;
        return reply(ok(result));
    }
    if (window && cmd == "diagnostics.send")
        return sendDiagnostics(events_.diagnostics(true)["events"].toArray(), args["provider"].toString(), reply);
    if (window && cmd == "stats.typingSpeed") {
        const auto wpm = args["wpm"].toInt();
        if (wpm < 1 || wpm > 999)
            return reply(problem("Enter a typing speed from 1 to 999 WPM."));
        QSettings file(root_ + "/stats.ini", QSettings::IniFormat);
        file.setValue("wpm", wpm);
        file.sync();
        if (file.status() != QSettings::NoError)
            return reply(problem("Could not save typing speed."));
        return reply(ok(QJsonObject{{"wpm", wpm}}));
    }
    if (window && cmd == "stats.sharing") {
        const auto provider = managedProvider(settings_.values());
        const auto id = provider["id"].toString();
        if (!args["enabled"].isBool() || id.isEmpty() || id != args["provider"].toString())
            return reply(problem("Refresh stats and check your work connection."));
        if (const auto e=setSharing(root_,provider,args["enabled"].toBool()); !e.isEmpty())
            return reply(problem(e));
        if (healthReply_)
            healthReply_->abort();
        reportTimer_.start(500);
        server_.notify("status",status());
        return reply(ok(QJsonObject{{"enabled", sharingStats(root_, provider)}}));
    }
    if (window && cmd == "history.stats") {
        auto* watcher = new QFutureWatcher<QJsonObject>(this);
        connect(watcher, &QFutureWatcher<QJsonObject>::finished, this, [watcher, reply] {
            watcher->deleteLater();
            reply(watcher->result());
        });
        watcher->setFuture(QtConcurrent::run([root = root_, prefs = settings_.values(), args] {
            return readStats(root,prefs,args);
        }));
        return;
    }
    if (window && cmd == "history.usage") {
        reply(ok(history_.usage(qBound(0,args["days"].toInt(),36500),QDateTime::currentMSecsSinceEpoch())));
        return;
    }
    if (cmd == "history.page") {
        if (window && args["feed"].toBool()) {
            // Counting words and checking audio can touch thousands of old rows.
            // Keep the resident event loop available for audio and shortcuts.
            auto* watcher = new QFutureWatcher<QJsonObject>(this);
            connect(watcher,&QFutureWatcher<QJsonObject>::finished,this,[watcher,reply] {
                watcher->deleteLater();
                reply(watcher->result());
            });
            watcher->setFuture(QtConcurrent::run([root=root_, args, prefs=settings_.values()] {
                History reader(root);
                if (!reader.openReadOnly(prefs,QDateTime::currentMSecsSinceEpoch()))
                    return problem("Cannot open dictation history.");
                return ok(reader.page(args["search"].toString(),0,50,args));
            }));
            return;
        }
        reply(ok(
            history_.page(args["search"].toString(), args["offset"].toInt(), args["limit"].toInt(50))));
        return;
    }
    if (cmd == "history.get") {
        auto row = history_.get(key);
        if (row["archived"].toBool() && !(window && args["showArchived"].toBool()))
            row = {};
        if (row.isEmpty()) {
            // A selected temporary row can disappear on successful delivery.
            if (window && args["optional"].toBool())
                return reply(ok(QJsonObject{}));
            reply(problem("Dictation not found."));
            return;
        }
        const auto previous = row.take("request").toObject();
        if (window && (row["status"] == "interrupted" || row["status"] == "failed")) {
            const auto prefs = requestSnapshot(settings_.effective());
            row["retryUploads"] = !Dictation::reuseSpeech(previous, prefs) ||
                                  history_.parts(key).size() * ChunkBytes < row["bytes"].toInteger();
        }
        if (row["hasAudio"].toBool() && window)
            row["audio"] = QUrl::fromLocalFile(history_.audioPath(key)).toString();
        reply(ok(row));
        return;
    }
    if (window && cmd.startsWith("import."))
        return importData(cmd, args, reply);
    if (importing_ && (cmd.startsWith("history.") || cmd == "settings.save" ||
                       cmd == "provider.add" || cmd.startsWith("auth.") || cmd == "quit")) {
        reply(problem("Wait for the local import to finish."));
        return;
    }
    if (window && (cmd == "history.reveal" || cmd == "history.play")) {
        const auto path = history_.audioPath(key);
        if (!validId(key) || dictation_.find(key) || !history_.get(key)["hasAudio"].toBool() ||
            path.isEmpty() || QFileInfo(path).isSymLink())
            return reply(problem("This recording is unavailable."));
        const bool opened = cmd == "history.reveal" ? revealFile(path) :
                            QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        return reply(opened ? ok() : problem("Cannot open the recording. Check your default apps."));
    }
    if (window && cmd == "history.cleanup") {
        if (!settings_.effective()["featureCleanup"].toBool())
            return reply(problem("Enable AI cleanup in Features first."));
        auto prefs = settings_.effective();
        const auto row = history_.get(key);
        const auto field = args["field"].toString();
        if (testingProvider_ || row["status"] != "completed" ||
            !QStringList{"raw","cleaned","text"}.contains(field) || row[field].toString().isEmpty() ||
            args["provider"] != prefs["cleanupProvider"] || args["model"] != prefs["cleanupModel"]) {
            reply(problem("Check the saved text and cleanup settings and try again."));
            return;
        }
        prefs["cleanup"]=true;
        testingProvider_=true;
        auto* task = new Provider(&settings_, this);
        connect(task,&Provider::completed,this,[this,task,reply](quint64,const Outcome& result){
            testingProvider_=false;
            task->deleteLater();
            reply(result.error.isEmpty() && !result.text.trimmed().isEmpty() ? ok(result.text)
                  : problem(result.error.isEmpty() ? "No text returned." : result.error));
        });
        task->start(1,{true,requestSnapshot(prefs),{},row[field].toString()});
        return;
    }
    if (window && cmd == "history.retryOnce") {
        auto prefs=settings_.effective();
        prefs["provider"]=args["provider"];
        prefs["model"]=args["model"];
        const auto error=dictation_.retranscribe(key,prefs);
        reply(error.isEmpty()?ok(dictation_.id()):problem(error));
        return;
    }
    if (cmd == "history.retryCurrent") {
        const auto prefs = settings_.effective();
        if (window && (args["provider"] != prefs["provider"] || args["model"] != prefs["model"])) {
            reply(problem("Dictation settings changed. Check the selected provider and try again."));
            return;
        }
        if (window && !args["confirmedUpload"].toBool()) {
            const auto row = history_.get(key);
            if (!Dictation::reuseSpeech(row["request"].toObject(), requestSnapshot(prefs)) ||
                history_.parts(key).size() * ChunkBytes < row["bytes"].toInteger())
                return reply(
                    problem("Retry now requires an audio upload. Reopen the recording to confirm."));
        }
        const auto error = dictation_.retryCurrent(key, prefs);
        reply(error.isEmpty() ? ok(dictation_.id()) : problem(error));
        return;
    }
    if (cmd == "history.retry") {
        if (!settings_.effective()["featureCleanup"].toBool() &&
            history_.get(key)["request"].toObject()["cleanup"].toBool())
            return reply(
                problem("This saved request includes cleanup. Retry with current settings instead."));
        reply(checked(dictation_.retry(key)));
        return;
    }
    if (!window) {
        reply(problem("Unknown command."));
        return;
    }
    if (cmd == "provider.username")
        return reply(ok(liteLLMUsername()));
    if (cmd == "provider.add") {
        auto rows = settings_.effective()["customProviders"].toArray();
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
    if (cmd == "overlay.example") {
        if (!args["open"].toBool()) {
            example_.closeExample();
            return reply(ok());
        }
        if (dictation_.busy() || importing_ || recordingMeeting())
            return reply(problem("Finish the active recording before showing a preview on screen."));
        auto prefs=settings_.effective();
        const auto patch=subset(args["settings"].toObject(),overlayKeys());
        for (auto it=patch.begin(); it!=patch.end(); ++it) prefs.insert(it.key(),it.value());
        if (auto error=validateValues(prefs); !error.isEmpty()) return reply(problem(error));
        const auto peaks=args["peaks"].toArray();
        if (peaks.size()>1024) return reply(problem("Preview sample is too long."));
        example_.example(prefs,args["stage"].toString("Recording"),peaks);
        return reply(ok());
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
        auto job = sampleSubmission(settings_.effective(), args["provider"].toString(), args["model"].toString());
        if (job.source() != args["source"].toString()) {
            reply(problem("Provider access changed. Check settings and try again."));
            return;
        }
        testingProvider_ = true;
        auto* test = new Provider(&settings_, this);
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
        const auto& prefs = settings_.effective();
        auto params = args;
        const auto action = cmd.mid(10);
        if (action != "library" && !prefs["featureFiles"].toBool() && !prefs["featureYouTube"].toBool())
            return reply(problem("File and video transcription are disabled."));
        if (action == "library" && !prefs["featureShared"].toBool())
            return reply(problem("Enable shared transcripts in Features first."));
        if (action == "libraryFiles" || action == "create" || action == "settings" || action == "init" ||
            action == "preview") {
            if (action != "preview" && args["kind"] != "file" && args["kind"] != "youtube")
                return reply(problem("Choose Files or YouTube."));
            const bool link = action == "preview" || args["kind"] == "youtube";
            if (!prefs[link ? "featureYouTube" : "featureFiles"].toBool())
                return reply(problem("Enable this source in Features first."));
        }
        if (action == "start" || action == "restart" || action == "completed") {
            params["files"] = prefs["featureFiles"];
            params["youtube"] = prefs["featureYouTube"];
        }
        if (!prefs["featureCleanup"].toBool()) {
            if (action == "compare" && !args["local"].toBool())
                return reply(problem("Enable cleanup to compare with AI."));
            if (action == "create" && args["settings"].toObject()["cleanup"].toBool())
                return reply(problem("Enable cleanup to edit captions."));
            if (action == "start" || action == "restart")
                params["allowCleanup"] = false;
        }
        workbench_.request(action, params, reply);
        return;
    }
    if (window && cmd == "window.timing" && windowClock_.isValid()) {
        const auto stage = args["stage"].toString();
        if (stage == "attached") events_.append(Code::WindowAttached, windowClock_.elapsed());
        if (stage == "frame") {
            events_.append(Code::WindowFrame, windowClock_.elapsed());
            clearOpeningIndicator();
        }
        if (stage == "responsive") {
#ifdef Q_OS_WIN
            DWORD foregroundPid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
            const bool inFront = foregroundPid && foregroundPid == ui_.processId();
            events_.append({{Code::WindowResponsive, windowClock_.elapsed()},
                            {Code::WindowForegroundAtFrame, inFront ? 1 : 0}});
#else
            events_.append(Code::WindowResponsive, windowClock_.elapsed());
#endif
        }
        if (stage == "input") events_.append(Code::WindowInput, windowClock_.elapsed());
        return;
    }
    if (cmd == "init") {
        if (window && windowClock_.isValid())
            events_.append(Code::WindowQml, windowClock_.elapsed());
        // A started process or an attached socket alone doesn't mean QML loaded.
        windowOpen_ = true;
        reply(ok(snapshot()));
        if (window && windowClock_.isValid())
            events_.append(Code::WindowSnapshot, windowClock_.elapsed());
        page_.clear();
        return;
    }
    if (window && cmd == "microphone.forget") {
        const auto prefs = settings_.effective();
        if (key.isEmpty() || prefs["device"] == key)
            return reply(problem("Choose an offline microphone that is not selected."));
        for (const auto& mic : prefs["microphones"].toArray())
            if (mic.toObject()["id"] == key)
                return reply(problem("Remove the microphone from saved priorities before forgetting it."));
        const auto offline = deviceSnapshot()["offlineMics"].toArray();
        if (std::none_of(offline.begin(), offline.end(), [&](const auto& mic) {
                return mic.toObject()["id"] == key;
            }))
            return reply(problem("Unknown or connected microphone."));
        rememberedInputs(root_, devices_, key);
        refreshDevices();
        return reply(ok());
    }
    if (cmd == "test.end") {
        if (dictation_.testing() && dictation_.capturing())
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
        const auto zip = exportExtension();
        if (zip.isEmpty())
            reply(problem("Cannot save the extension in Downloads."));
        else {
            const auto error = installBrowser();
            revealFile(zip);
            reply(ok(QJsonObject{{"file", QFileInfo(zip).fileName()}, {"error", error}}));
        }
        return;
    }
    if (cmd == "browser.addRule") {
        addSiteRule(root_, this, args, [reply](const QJsonObject& result) { reply(ok(result)); });
        return;
    }
    if (cmd == "browser.status") {
        checkBrowser(root_, this, [this, reply](const QJsonObject& status) {
            if (status["compatible"].toBool() && notice_.startsWith("Update the Kol extension")) {
                notice_.clear();
                server_.notify("status", this->status());
            }
            reply(ok(status));
        });
        return;
    }
    if (cmd == "browser.install") {
        reply(checked(installBrowser()));
        return;
    }
    if (cmd == "settings.save") {
        auto patch = args;
        auto error = !patch.contains("pendingEnrollment") && validWorkEdit(settings_.values(), patch)
                         ? editSettings(settings_.values(), patch)
                         : QString("The work provider changed. Check its settings and try again.");
        if (error.isEmpty())
            error = configure(patch);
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
    if (cmd == "window.active") {
        windowActive_ = args["active"].toBool();
        return reply(ok());
    }
    if (cmd == "shortcuts.editing") {
        keys_.setEditing(args["active"].toBool());
        reply(ok());
        return;
    }
    if (cmd == "paste.grant") {
        requestedAccess_ = true;
        if (const auto e = settings_.update({{"pasteAsked", true}}); !e.isEmpty())
            return reply(problem(e));
        renewingAccess_ = settings_.effective()["pasteRevoked"].toBool();
        input_.grant();
        reply(ok());
        return;
    }
    if (cmd == "paste.revoke") {
        restoringAccess_ = false;
        renewingAccess_ = false;
        requestedAccess_ = true;
        const auto error = settings_.update({{"pasteAsked", true}, {"pasteRevoked", true}});
        input_.revoke();
        reply(checked(error));
        return;
    }
    if (cmd == "notice.clear") {
        notice_.clear();
        reply(ok());
        return;
    }
    if (cmd == "quit") {
        if (dictation_.busy()) {
            reply(problem(dictation_.quitReason()));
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
        const auto prefs = settings_.effective();
        if (args["provider"] != prefs["provider"] || args["model"] != prefs["model"]) {
            reply(problem("Dictation settings changed. Check the selected provider and try again."));
            return;
        }
        const auto error = dictation_.retranscribe(key, prefs);
        reply(error.isEmpty() ? ok(dictation_.id()) : problem(error));
        return;
    }
    if (window && cmd == "history.archive") {
        if (dictation_.find(key) || !args["archived"].isBool() ||
            !history_.setArchived(key, args["archived"].toBool()))
            return reply(problem("Could not change the archive status of this dictation."));
        return reply(ok());
    }
    if (cmd == "history.delete" || cmd == "history.edit") {
        if (!validId(key) || dictation_.find(key)) {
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
        connect(watcher, &QFutureWatcher<QJsonObject>::finished, this, [this, watcher, reply, provider] {
            walletBusy_ = false;
            if (managedProvider(settings_.values())["id"]==provider && watcher->result()["ok"].toBool())
                credentialHealth_=watcher->result()["data"].toObject()["ready"].toBool()?"ready":"missing";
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
