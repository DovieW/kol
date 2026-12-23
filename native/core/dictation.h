#pragma once
#include "audio/wave.h"
#include "providers/provider.h"
#include <QObject>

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
    enum class Issue { None, Transcription, Cleanup, Screenshot, Paste, Enter, Clipboard, Copy };
    Q_ENUM(Issue)
    Dictation(History& history, Provider& provider, QObject* parent = nullptr);
    State state() const { return state_; }
    Mode mode() const { return mode_; }
    QString id() const { return id_; }
    bool busy() const { return state_ != State::Idle; }
    bool capturing() const { return state_ == State::Starting || state_ == State::Recording; }
    QString start(const QJsonObject& preferences, Mode mode = Mode::Toggle, bool autoEnter = false,
                  const QString& matchedApp = {});
    QString stop(bool send = false);
    void retarget(const Resolution& destination);
    QString cancel();
    QString retry(const QString& id);
    static bool reuseSpeech(const QJsonObject& previous, const QJsonObject& current);
    QString retryCurrent(const QString& id, const QJsonObject& preferences);
    QString retranscribe(const QString& id, const QJsonObject& preferences);
    // A queued job owns its provider and transient data until final delivery.
    void queueDelivery() { queued_ = true; }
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
    bool automaticEnter() const { return automaticEnter_; }
    bool overlayEnter() const { return overlayEnter_; }
    void ruleEnter(bool enabled, bool verify, bool clicked = false) {
        if (capturing() && mode_ == Mode::Toggle) {
            send_ = enabled && paste_ && !copyOnly_;
            automaticEnter_ = send_ && verify;
            overlayEnter_ = clicked && send_;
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
    void result(quint64 token, const Outcome& outcome);
    void fail(const QString& error);
    void complete(const QString& cleaned = {}, const QString& error = {});
    void reset(QString message = {});
    Live* live_ = nullptr;
    QString liveError_;
    void finalizeTranscript();
    History& history_;
    Provider& provider_;
    State state_ = State::Idle;
    Mode mode_ = Mode::Toggle;
    quint64 token_ = 0;
    QString id_;
    QString notice_, detail_;
    QJsonObject request_, preferences_;
    QStringList parts_;
    qint64 bytes_ = 0;
    bool send_ = false;
    bool automaticEnter_ = false, overlayEnter_ = false;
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
