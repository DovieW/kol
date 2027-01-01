#pragma once
#include "audio/wave.h"
#include "providers/provider.h"
#include <QObject>
#include <QElapsedTimer>
#include <QJsonArray>

namespace kol {
class Live;
class History;
struct Resolution;
class Dictation final : public QObject {
    Q_OBJECT
  public:
    enum class State {
        Idle,
        Starting,
        Recording,
        Stopping,
        Cancelling,
        Copying,
        Transcribing,
        Cleaning,
        Inserting,
        Waiting,
        Selecting,
        NeedsAttention
    };
    Q_ENUM(State)
    enum class Mode { Toggle, Hold, Test, CompareFormats, StartupBenchmark };
    static bool comparing(Mode mode) {
        return mode == Mode::CompareFormats || mode == Mode::StartupBenchmark;
    }
    static bool testing(Mode mode) { return mode == Mode::Test || comparing(mode); }
    enum class Issue { None, Transcription, Cleanup, Screenshot, Paste, Enter, Clipboard, Copy, WeakSignal };
    Q_ENUM(Issue)
    Dictation(History& history, Provider& provider, QObject* parent = nullptr);
    void useTriggerClock(const QElapsedTimer& trigger) {
        if (clock_.isValid() && trigger.isValid())
            clock_ = trigger;
    }
    void captureTiming(const QJsonObject& timing);
    void markTiming(const QString& name);
    State state() const { return state_; }
    Mode mode() const { return mode_; }
    QString id() const { return id_; }
    bool busy() const { return state_ != State::Idle; }
    bool discardingShort() const { return discardShort_; }
    bool capturing() const { return state_ == State::Starting || state_ == State::Recording; }
    QString start(const QJsonObject& preferences, Mode mode = Mode::Toggle, bool autoEnter = false,
                  const QString& matchedApp = {});
    QString stop(bool send = false);
    void retarget(const Resolution& destination);
    QString cancel();
    QString retry(const QString& id);
    static bool reuseSpeech(const QJsonObject& previous, const QJsonObject& current);
    bool canChangeSpeech() const;
    bool speechUsesMods() const { return request_[request_["provider"].toString() + "Source"] == "mods"; }
    QString changeSpeech(const QJsonObject& prefs);
    QString retryCurrent(const QString& id, const QJsonObject& preferences);
    QString retranscribe(const QString& id, const QJsonObject& preferences);
    // A queued job owns its provider and transient data until final delivery.
    void queueDelivery(Provider* peer) {
        queued_ = true;
        if (peer) {
            peer_ = peer;
            peer_->setParent(this);
            watch(*peer, true);
        }
    }
    void disableRace(const QString& key) { preferences_[key] = false; }
    void deliver();
    void waitForClipboard();
    const QJsonObject& preferences() const { return preferences_; }
    bool copyOnly() const { return copyOnly_; }
    Issue issue() const { return issue_; }
    ProviderFailure providerFailure() const {
        return issue_ == Issue::Transcription || issue_ == Issue::Cleanup ? providerFailure_
                                                                         : ProviderFailure::None;
    }
    QString detail() const { return state_ == State::Inserting && copyOnly_ ? "Copy" : detail_; }
    QString message() const { return notice_; }
    QString resolve(const QString& action);
    bool wantsImage() const { return imageRequested_; }
    bool hasImage() const { return !image_.isEmpty(); }
    bool sendsEnter() const { return send_; }
    bool canAdjustEnter() const {
        return mode_ == Mode::Toggle && paste_ && !copyOnly_ &&
               (capturing() || state_ == State::Stopping || state_ == State::Transcribing ||
                state_ == State::Cleaning || (state_ == State::Waiting && notice_.isEmpty()));
    }
    bool automaticEnter() const { return automaticEnter_; }
    void ruleEnter(bool enabled, bool guardDestination) {
        if (canAdjustEnter()) {
            send_ = enabled && paste_ && !copyOnly_;
            automaticEnter_ = send_ && guardDestination;
        }
    }
    void screenshot(QByteArray image, const QString& error = {});
    void omitScreenshot();
    void disableCleanup();
    void disableUnconfirmedRetry() { preferences_["retryUnconfirmed"] = false; }
    void enterResult(bool ok);
  public slots:
    void received(quint64 token, const kol::Levels& levels);
    void captured(quint64 token, qint64 bytes, const QString& error);
    void skipDelivery(quint64 token);
    void inserted(quint64 token, const QString& message, bool enterOnly = false);
  signals:
    void detailChanged();
    void changed(kol::Dictation::State state);
    void preview(QString text);
    void levels(const kol::Levels& levels);
    void beginCapture(quint64 token, const QString& device, const QString& path);
    void endCapture(quint64 token);
    void insert(quint64 token, const QString& text, bool send);
    void cancelInsertion();
    void retryImage();
    void retryEnter();
    void transcriptionFailed(kol::ProviderFailure reason);
    void transcriptionRetried(bool automatic);
    void ended(const QString& id, const QString& message, bool cancelled);

  private:
    void set(State state);
    QString resume(const QString& id, const QJsonObject& snapshot);
    void upload();
    void startLive();
    void clean();
    void pause(Issue issue, const QString& message);
    void watch(Provider& provider, bool second);
    void submit(const Submission& job);
    void cancelRequests();
    void result(quint64 token, const Outcome& outcome, bool second);
    void fail(const QString& error);
    void complete(const QString& cleaned = {}, const QString& error = {});
    void reset(QString message = {});
    Live* live_ = nullptr;
    QString liveError_;
    void finalizeTranscript();
    History& history_;
    Provider& provider_;
    Provider* peer_ = nullptr;
    bool racing_ = false;
    bool pending_[2] = {};
    QJsonObject peerCall_;
    State state_ = State::Idle;
    Mode mode_ = Mode::Toggle;
    QElapsedTimer clock_, recordingClock_;
    bool discardShort_ = false, pendingLive_ = false;
    QJsonObject timing_, call_;
    QJsonObject outcome_;
    QString original_;
    QElapsedTimer sinceStop_;
    void saveOutcome(bool finished, bool success = false);
    void recoverFrom(const QString& id);
    QJsonArray calls_;
    void saveTiming();
    void beginCall(bool cleanup);
    quint64 token_ = 0;
    QString id_;
    QString notice_, detail_;
    QJsonObject request_, preferences_;
    QStringList parts_;
    qint64 bytes_ = 0;
    bool send_ = false;
    bool automaticEnter_ = false;
    bool paste_ = false;
    bool copyOnly_ = false;
    bool queued_ = false;
    bool retriedSpeech_ = false;
    bool imageRequested_ = false;
    bool imageSkipped_ = false;
    bool replacementImage_ = false;
    bool manualImage_ = false;
    bool retryingImage_ = false;
    Issue issue_ = Issue::None;
    ProviderFailure providerFailure_ = ProviderFailure::None;
    QByteArray image_;
    QString imageError_, delivery_;
};
} // namespace kol
