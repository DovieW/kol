#include "litellm.h"

#include <QNetworkRequest>
#include <QRegularExpression>
#ifdef Q_OS_WIN
#include <windows.h>

#include <lmcons.h>
#else
#include <cerrno>
#include <pwd.h>
#include <unistd.h>
#endif

namespace kol {
namespace {
QString accountName() {
#ifdef Q_OS_WIN
    wchar_t buffer[UNLEN + 1];
    DWORD length = UNLEN + 1;
    if (GetUserNameW(buffer, &length) && length > 1)
        return QString::fromWCharArray(buffer, length - 1);
#else
    // The tray can be started without a login shell. USER and LOGNAME can
    // also refer to a different account when a launcher sets them.
    for (int size = 16384; size <= 1024 * 1024; size *= 2) {
        QByteArray buffer(size, Qt::Uninitialized);
        passwd entry{}, *found = nullptr;
        const auto error = getpwuid_r(geteuid(), &entry, buffer.data(), buffer.size(), &found);
        if (error == ERANGE)
            continue;
        if (!error && found && found->pw_name)
            return QString::fromUtf8(found->pw_name);
        break;
    }
#endif
    return {};
}
bool headerValue(const QString& value) {
    if (value.isEmpty() || value.size() > 256 || value != value.trimmed())
        return false;
    for (const auto c : value)
        if (c.unicode() < 0x20 || c.unicode() > 0x7e)
            return false;
    return true;
}
} // namespace

QString liteLLMAccountId(const QString& name) {
    if (!headerValue(name))
        return {};
#ifdef Q_OS_WIN
    // Windows logins are case-insensitive, but gateway customer IDs are case-sensitive.
    return name.toLower();
#else
    return name;
#endif
}

QString liteLLMUsername() {
    static const auto name = liteLLMAccountId(accountName());
    return name;
}

QString validateLiteLLM(const QJsonObject& config) {
    const bool custom = config["identity"] == "custom";
    const bool member = config.contains("organization");
    if ((!custom && config["identity"] != "username") || config.size() != 1 + int(custom) + int(member) ||
        (custom && !headerValue(config["id"].toString())) ||
        (member && !headerValue(config["organization"].toString())))
        return "Check the LiteLLM identity. Use 1–256 printable ASCII characters per field.";
    return {};
}

QString diagnosticReporter(const QJsonObject& config) {
    // Never substitute a login when the organization identity was disabled or customized.
    if (!validateLiteLLM(config).isEmpty())
        return {};
    const auto id = config["identity"] == "username" ? liteLLMUsername() : config["id"].toString();
    static const QRegularExpression supported(QStringLiteral(R"(\A[A-Za-z0-9_.@+-]{1,128}\z)"));
    return supported.match(id).hasMatch() ? id : QString{};
}

QString applyLiteLLM(QNetworkRequest& request, const QJsonObject& config) {
    if (const auto error = validateLiteLLM(config); !error.isEmpty())
        return error;
    const auto id = config["identity"] == "username" ? liteLLMUsername() : config["id"].toString();
    if (id.isEmpty())
        return "Kol couldn't use your system username. Set a custom LiteLLM ID in AI providers.";
    if (config.contains("organization")) {
        request.setRawHeader("x-litellm-customer-org-alias",
                             config["organization"].toString().toLatin1());
        request.setRawHeader("x-litellm-customer-member-id", id.toLatin1());
    } else {
        request.setRawHeader("x-litellm-customer-id", id.toLatin1());
    }
    return {};
}
} // namespace kol
