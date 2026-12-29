#pragma once
#include "dictation.h"
#include <QJsonArray>
#include <functional>

namespace kol {
// Owns the single microphone and the ordered delivery lane. Provider state,
// checkpoints, retries and transient screenshots stay inside each job.
class DictationQueue final : public QObject {
    Q_OBJECT
  public:
    using State = Dictation::State;
    using Mode = Dictation::Mode;
    using Factory = std::function<Provider*()>;
    explicit DictationQueue(History& history, Factory factory = [] { return new Provider; });
    ~DictationQueue() override;
    bool busy() const { return !jobs_.isEmpty(); }
    bool capturing() const { return recording_ && recording_->capturing(); }
    bool ownsCapture(quint64 epoch) const { return epoch == captureEpoch_ && capturing(); }
    bool canStart(bool parallel) const;
    Dictation* current() const;
    Dictation* front() const { return busy() ? jobs_.first() : nullptr; }
    Dictation* find(const QString& id) const;
    State state() const { return busy() ? current()->state() : State::Idle; }
    Mode mode() const { return busy() ? current()->mode() : Mode::Toggle; }
    bool testing() const { return Dictation::testing(mode()); }
    QString id() const { return busy() ? current()->id() : QString(); }
    QJsonArray status() const;
    QString quitReason() const;
    QString start(const QJsonObject& prefs, Mode mode = Mode::Toggle, bool send = false,
                  const QString& matchedApp = {});
    QString stop(bool send = false);
    QString cancel(const QString& id = {});
    QString resolve(const QString& id, const QString& action);
    QString retry(const QString& id);
    QString retryCurrent(const QString& id, const QJsonObject& prefs);
    QString retranscribe(const QString& id, const QJsonObject& prefs);
    void received(quint64 token, const Levels& sample);
    void captured(quint64 token, qint64 bytes, const QString& error);
    void insertionTiming(quint64 token, const QString& name) {
        if (token == deliveryEpoch_ && delivering_)
            delivering_->markTiming(name);
    }
    void skipDelivery(quint64 token);
    void inserted(quint64 token, const QString& message, bool enterOnly = false);
    void blockDelivery(bool blocked);
  signals:
    void stage(kol::Dictation::State state);
    void cleanupFailed(kol::ProviderFailure reason);
    void transcriptionFailed(kol::ProviderFailure reason);
    void transcriptionRetried(bool automatic);
    void changed(kol::Dictation::State state);
    void preview(QString text);
    void levels(const kol::Levels& levels);
    void beginCapture(quint64 token, const QString& device, const QString& path);
    void endCapture(quint64 token);
    void insert(quint64 token, const QString& text, bool send);
    void cancelInsertion();
    void retryImage(QString id);
    void retryEnter(QString id);
    void ended(const QString& id, const QString& message, bool cancelled);

  private:
    QString begin(bool record, bool parallel, const std::function<QString(Dictation*)>& start);
    void advance();
    History& history_;
    Factory factory_;
    QList<Dictation*> jobs_;
    Dictation* recording_ = nullptr;
    Dictation* delivering_ = nullptr;
    quint64 captureEpoch_ = 0, captureTag_ = 0;
    quint64 deliveryEpoch_ = 0, deliveryTag_ = 0;
    bool blocked_ = false, exclusive_ = false, clipboardInUse_ = false;
};
} // namespace kol
