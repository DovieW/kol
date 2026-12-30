#include "deployment.h"
#include "organization.h"
#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QSettings>
#include <QUrl>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace kol {
Deployment Deployment::current() {
#ifdef Q_OS_WIN
    // Opening a missing QSettings registry path can create it when elevated.
    // A user install must never create machine enrollment or policy keys.
    constexpr auto policy = L"SOFTWARE\\Policies\\Kol";
    constexpr auto install = L"SOFTWARE\\Kol";
    auto readString = [](const wchar_t* path, const wchar_t* name) -> QString {
        const DWORD flags = RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY;
        DWORD bytes = 0;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, path, name, flags, nullptr, nullptr, &bytes) != ERROR_SUCCESS)
            return {};
        QString value(bytes / sizeof(wchar_t), Qt::Uninitialized);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, path, name, flags, nullptr, value.data(), &bytes) != ERROR_SUCCESS)
            return {};
        return value.left(qMax(0, int(bytes / sizeof(wchar_t)) - 1));
    };
    const auto app = QDir::cleanPath(QCoreApplication::applicationDirPath());
    const auto machine = QDir::fromNativeSeparators(readString(install, L"InstallDir"));
    const bool allUsers = !machine.isEmpty() && app.compare(QDir::cleanPath(machine), Qt::CaseInsensitive) == 0;
    auto url = readString(policy, L"ConfigUrl");
    if (url.isNull()) url = readString(install, L"ConfigUrl");
    DWORD external = 0, size = sizeof(external);
    const auto result = RegGetValueW(HKEY_LOCAL_MACHINE, policy, L"ExternalUpdates",
                                     RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &external, &size);
    return {url, allUsers || (result == ERROR_SUCCESS && external != 0)};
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
