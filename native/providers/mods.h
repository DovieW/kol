#pragma once
#include "failure.h"
#include <QJsonObject>
#include <QProcess>
#include <functional>

namespace kol {
// One invocation per operation. No local key lookup and no retry/fallback.
// Applies to every bridge invocation in the resident process, including
// live dictation, screenshot preflight and reusable workbench workers.
void setModsEnabled(bool enabled);
bool modsEnabled();
bool modsInstalled();
struct ModsResult {
    QJsonObject data;
    QString error;
    ProviderFailure failure = ProviderFailure::None;
};
using ModsCallback = std::function<void(ModsResult)>;
class ModsRequest : public QObject {
  public:
    explicit ModsRequest(QObject* parent = nullptr);
    ~ModsRequest() override;
    void start(QJsonObject packet, ModsCallback callback);
    void cancel();
    std::function<void(QString)> partial;

  private:
    void invoke(QJsonObject packet, int version);
    void discover(int version);
    QJsonObject pending_;
    ModsRequest* probe_ = nullptr;
    void drain();
    void done(ModsResult result);
    QProcess* process_ = nullptr;
    ModsCallback callback_;
    QByteArray response_;
    bool status_ = false;
};
} // namespace kol
