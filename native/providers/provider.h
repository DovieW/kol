#pragma once
#include "failure.h"
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QPointer>

namespace kol {
class ModsRequest;
class Settings;
struct Submission {
    bool cleanup = false;
    QJsonObject request;
    QByteArray audio;
    QString input;
    QByteArray image = {};
    QString provider() const;
    QString model() const;
    QString source() const;
    QString validate() const;
    bool supportsImage(const QJsonObject& modsStatus = {}) const;
    QString instructions() const;
    QJsonObject parameters() const;
};
Submission sampleSubmission(const QJsonObject& settings, const QString& provider, const QString& model);
struct Outcome {
    QString text;
    QString error;
    ProviderFailure failure = ProviderFailure::None;
    bool deferRetry = false;
    // Unknown and measured zero must remain distinct.
    qint64 inputTokens = -1, outputTokens = -1, totalTokens = -1;
    double costUsd = -1;
    void readUsage(const QJsonObject& usage);
    bool uncertain() const { return unconfirmed(failure); }
};
Outcome parseResult(const Submission& job, int status, const QByteArray& data);
class Provider : public QObject {
    Q_OBJECT
  public:
    explicit Provider(const Settings* settings = nullptr, QObject* parent = nullptr);
    ~Provider() override;
    virtual void start(quint64 token, Submission job);
    virtual void cancel();
  signals:
    void preview(QString text);
    void milestone(quint64 token, const QString& name);
    void progress(quint64 token, const QString& phase);
    void completed(quint64 token, const kol::Outcome& result);

  protected:
    virtual QNetworkAccessManager* transport();

  private:
    void submit(quint64 token, const Submission& job, const QByteArray& key);
    void finish(quint64 token, const Outcome& outcome);
    const Settings* settings_;
    quint64 token_ = 0;
    QPointer<QNetworkReply> reply_;
    QNetworkAccessManager* network_ = nullptr;
    ModsRequest* mods_ = nullptr;
    QByteArray body_;
    QString draft_;
    qsizetype cursor_ = 0;
    QByteArray finalEvent_;
};
} // namespace kol
Q_DECLARE_METATYPE(kol::Outcome)
