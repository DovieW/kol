#include "deployment.h"
#include "organization.h"
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QSettings>
#include <QUrl>

namespace kol {
Deployment Deployment::current() {
#ifdef Q_OS_WIN
    QSettings policy("HKEY_LOCAL_MACHINE\\SOFTWARE\\Policies\\Kol", QSettings::Registry64Format);
    QSettings install("HKEY_LOCAL_MACHINE\\SOFTWARE\\Kol", QSettings::Registry64Format);
    const auto app = QDir::cleanPath(QCoreApplication::applicationDirPath());
    const auto machine = QDir::fromNativeSeparators(install.value("InstallDir").toString());
    const bool allUsers = !machine.isEmpty() && app.compare(QDir::cleanPath(machine), Qt::CaseInsensitive) == 0;
    return {policy.value("ConfigUrl", install.value("ConfigUrl")).toString(),
            allUsers || policy.value("ExternalUpdates").toBool()};
#elif defined(Q_OS_MACOS)
    QSettings policy("/Library/Managed Preferences/app.kol.dictation.plist", QSettings::NativeFormat);
    policy.setFallbacksEnabled(false);
    return {policy.value("ConfigUrl").toString(), policy.value("ExternalUpdates").toBool()};
#else
    return {};
#endif
}

QString Deployment::apply(QJsonObject& values, bool loading) const {
    if (configUrl.isEmpty()) return {};
    const auto url = organizationUrl(configUrl);
    if (url.isEmpty() || QUrl(url).scheme() != "https")
        return "The administrator must specify an HTTPS organization URL.";
    const auto work = workProvider(values)["work"].toObject();
    const auto pending = values["pendingEnrollment"].toObject();
    if ((!work.isEmpty() && (work["url"] != url || !work["sync"].toBool())) ||
        (!pending.isEmpty() && pending["url"] != url))
        return "The configured organization conflicts with this device’s management policy.";
    if (!work.isEmpty() && !work.contains("features")) {
        // A legacy enrollment on a managed machine has no grants. Keep the
        // existing gateway usable while the client waits for a policy.
        auto rows = values["customProviders"].toArray();
        for (int i = 0; i < rows.size(); ++i) {
            auto row = rows[i].toObject();
            if (row["work"] != work) continue;
            auto restricted = work;
            restricted["features"] = QJsonObject{};
            row["work"] = restricted;
            rows[i] = row;
            values["customProviders"] = rows;
            break;
        }
    }
    if (work.isEmpty() && pending.isEmpty()) {
        if (!loading) return "This device requires organization enrollment.";
        // Resolve and store the key later in the interactive user's wallet.
        // Reuse normal offline enrollment and its idle retry behavior.
        values["pendingEnrollment"] = QJsonObject{{"url", url}, {"diagnostics", "auto"}};
    }
    return {};
}
}
