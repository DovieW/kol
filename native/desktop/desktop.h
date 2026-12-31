#pragma once
#include "audio/capture.h"
#include "core/dictation_queue.h"
#include "core/history.h"
#include "core/profiles.h"
#include "core/settings.h"
#include "desktop/overlay.h"
#include "desktop/runtime.h"
#include "desktop/screen_context.h"
#include "desktop/workbench.h"
#include "ipc/channel.h"
#include "meetings/session.h"
#include "platform/insertion.h"
#include "platform/shortcuts.h"
#include <QMenu>
#include <QSystemTrayIcon>
#include <QTimer>
#include <memory>
#include <atomic>
#include <QNetworkReply>
#ifdef KOL_KDE_TRAY
class KStatusNotifierItem;
#endif

namespace kol {
class Desktop final : public QObject {
    Q_OBJECT
  public:
    explicit Desktop(const QString& root);
    ~Desktop() override;
    QString start(bool trayOnly);

  private:
    void wire();
    void setupTray();
    bool idleForProviderChange() const;
    bool idleForUpdate() const;
    void checkForUpdates(bool startup = false);
    QJsonObject updateCommand(const QString& command,const QJsonObject& args);
    QJsonObject updateStatus() const;
    void resultOfUpdate(const QString& state,const QString& error={});
    bool updateInstalled() const;
    bool updating_=false;
    bool policyReady_=false;
    QTimer updateTimer_;
    QString updateError_, updateAction_, updateChannel_;
    void show(const QString& page = {}, const QString& activation = {});
    void notify(const QString& message);
    void publish();
    void updatePill();
    void quit();
    QString action(const QString& command, Dictation::Mode testMode = Dictation::Mode::Test,
                   const QString& binding = "app");
    QString resolveJob(const QString& id, const QString& action);
    QString configure(const QJsonObject& patch);
    QJsonObject status() const;
    QJsonObject snapshot();
    void handle(QLocalSocket* socket, int id, const QString& command, const QJsonObject& params,
                bool window);
    Settings settings_;
    History history_;
    std::unique_ptr<MeetingStore> meetings_;
    std::unique_ptr<MeetingSession> meeting_;
    bool recordingMeeting() const { return meeting_ && meeting_->recording(); }
    bool ensureMeetings();
    bool takingPicture_ = false;
    bool capturingMeeting_ = false;
    bool transcribingMeeting_ = false;
    using Reply = std::function<void(QJsonObject)>;
    void route(const QString& cmd, const QJsonObject& args, bool window, const Reply& reply);
    void control(const QJsonObject& options, const Reply& reply);
    QJsonObject lastTest_, lastDelivery_, lastFailure_;
    QMap<QString,QJsonObject> routes_;
    QJsonArray recentJobs_;
    void clearEnrollmentKey(const QJsonObject& pending, std::function<void(QString)> finished);
    void scheduleOrganization(const QJsonObject& before);
    QJsonObject organizationStatus() const;
    enum class ReportFormat { Current, Legacy, WithoutReporter, Basic };
    void sendDiagnostics(const QJsonArray& events, const QString& id, const Reply& reply = {},
                         ReportFormat format = ReportFormat::Current);
    int reportsInFlight_ = 0;
    QString lastReport_;
    void checkOrganization(const Reply& reply = {}, const QString& connectUrl = {});
    QTimer organizationTimer_, reportTimer_;
    void refreshPolicy();
    void sendHealth();
    QNetworkReply* healthReply_ = nullptr;
    QString healthState_ = "unknown", credentialHealth_ = "unknown";
    bool legacyStats_ = false;
    QString organizationError_;
    qint64 organizationCheckedAt_ = 0;
    quint64 organizationGeneration_ = 0;
    bool organizationChecking_ = false;
    void meetingCommand(const QString& command, const QJsonObject& args, const Reply& reply);
    void meetingPicture(const QString& id, const Reply& reply);
    QTimer retention_;
    qint64 nextExpiry_ = 0;
    bool pruneHistory();
    void checkRetention();
    Events events_;
    Capture audio_;
    DictationQueue dictation_;
    QHash<QString, std::function<bool()>> targets_;
    QHash<QString, QString> stopTriggers_;
    QSet<QString> retried_;
    QString deliveryContext_, deliveryStage_;
    QString deliveryTrace() const;
    // Only one job owns the microphone at a time. Delivery targets remain per job.
    EnterRules enterRules_;
    QElapsedTimer enterClock_;
    bool canEnter_ = false, enterClicked_ = false;
    void toggleEnter();
    void applyEnterDecision();
    Destination recordingTarget_;
    QJsonObject recordingRules_;
    Destination destination(bool rules) const;
    void finishCapture(Dictation* job);
    void rememberTarget(const QString& id, const QString& app, const QJsonObject& site);
    bool windowOpen_ = false;
    bool windowActive_ = false;
    bool inKol() const;
    void checkAccess();
    void configureInput();
    bool restoringAccess_ = false;
    bool requestedAccess_ = false;
    bool renewingAccess_ = false;
    Insertion input_;
    Shortcuts keys_;
    Server server_;
    Workbench workbench_;
    QProcess ui_;
    QElapsedTimer windowClock_;
    bool preparing_ = false;
    QTimer openingIndicator_;
    void clearOpeningIndicator();
    void prepareWindow();
    std::unique_ptr<QMenu> menu_;
#ifdef KOL_KDE_TRAY
    std::unique_ptr<KStatusNotifierItem> kdeTray_;
#endif
    QSystemTrayIcon tray_;
    Overlay overlay_, example_;
    QString overlayDesktopWarning_;
    ScreenContext screen_;
    QElapsedTimer clock_;
    qint64 lastTimerSecond_ = -1;
    bool warm_ = false;
    bool quickStart_ = false;
    QString comparisonId_;
    quint64 comparisonToken_ = 0;
    QSet<QString> quietJobs_;
    QString overlayJob_, livePreset_;
    QJsonObject startup_;
    void noteMicrophoneUse(const QString& id);
    void refreshDevices(bool hardwareChanged = false);
    QJsonObject deviceSnapshot();
    QJsonArray devices_;
    bool devicesLoaded_ = false;
    QString root_, page_, notice_;
    QJsonObject lastRoute_;
    QString lastApp_, lastPasteFailure_, activeMic_, alertedId_;
    QAction* releaseMic_ = nullptr;
    QAction* toggle_ = nullptr;
    QAction* send_ = nullptr;
    QAction* cancel_ = nullptr;
    QAction* meetingAction_ = nullptr;
    QAction* file_ = nullptr;
    QAction* youtube_ = nullptr;
    QAction* rules_ = nullptr;
    bool quitting_ = false;
    bool walletBusy_ = false;
    bool testingProvider_ = false;
    bool importing_ = false;
    QJsonObject importProgress_;
    void setImportProgress(QJsonObject progress);
    std::shared_ptr<std::atomic_bool> importStop_;
    void importData(const QString& command, const QJsonObject& args, const std::function<void(QJsonObject)>& reply);
};
} // namespace kol
