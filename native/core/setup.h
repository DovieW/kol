#pragma once

#include <QJsonObject>
#include <QStringList>

namespace kol {
// Non-secret settings only. Credentials travel separately.
struct SetupOptions {
    QString folder, gateway, name, speech, text, organization, customer, configUrl, diagnostics;
    QJsonObject organizationConfig;
    bool managedKey = false, optionalConfig = false;
    QString updateOnStartup = "keep";
    QString showAtLogin = "keep";
    QString closeToTray = "keep";
    QString startupMethod = "keep";
    QString proxy = "auto", bypass;
    QString providers = "auto", migration = "auto", cleanup = "keep", startup = "keep";
    bool apply = false, keyStdin = false, noIdentity = false, noAudio = false;
    int waitSeconds = 0;
    bool disableKolboo = false, restart = false, show = false;
};
QString parseSetup(const QStringList& args, SetupOptions& options);

struct SetupPlan {
    QJsonObject settings, selection, summary;
    QString token, gatewayId;
};
QString planSetup(const QString& root, const QJsonObject& current, const SetupOptions& options,
                  SetupPlan& plan);
QString copySetupHistory(const QString& root, const QJsonObject& current, SetupPlan& plan);
} // namespace kol
