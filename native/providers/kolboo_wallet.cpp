#include "kolboo_wallet.h"
#include "core/import.h"
#include "core/settings.h"
#include "wallet.h"
#ifdef Q_OS_WIN
#include <windows.h>

#include <wincred.h>
#elif defined(Q_OS_MACOS)
#include <Security/Security.h>
#elif defined(Q_OS_LINUX)
#include <QProcess>
#include <QStandardPaths>
#endif

namespace kol {
namespace {
// Kolboo uses keyring-rs with service "kolboo". This adapter only handles
// the BYOK provider field selected in the importer. Session credentials,
// restore grants and managed accounts never participate in migration.
enum class Result { Missing, Unavailable, Copied };
Result transfer(const ProviderTransfer& provider) {
    if (!kolbooBuiltin(provider.legacy) && !kolbooCustom(provider.legacy))
        return Result::Unavailable;
    const auto account = provider.legacy + "_api_key";
    QByteArray key;
#if defined(Q_OS_WIN)
    PCREDENTIALW entry = nullptr;
    const auto target = (account + ".kolboo").toStdWString();
    if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &entry))
        return GetLastError() == ERROR_NOT_FOUND ? Result::Missing : Result::Unavailable;
    if (entry->CredentialBlob && entry->CredentialBlobSize > 0 &&
        entry->CredentialBlobSize % sizeof(wchar_t) == 0 &&
        entry->CredentialBlobSize <= CRED_MAX_CREDENTIAL_BLOB_SIZE) {
        key = QString::fromWCharArray(reinterpret_cast<const wchar_t*>(entry->CredentialBlob),
                                      int(entry->CredentialBlobSize / sizeof(wchar_t)))
                  .toUtf8();
        SecureZeroMemory(entry->CredentialBlob, entry->CredentialBlobSize);
    }
    CredFree(entry);
#elif defined(Q_OS_MACOS)
    const auto user = account.toCFString();
    const void* fields[] = {kSecClass, kSecAttrService, kSecAttrAccount, kSecReturnData, kSecMatchLimit};
    const void* values[] = {kSecClassGenericPassword, CFSTR("kolboo"), user, kCFBooleanTrue,
                            kSecMatchLimitOne};
    const auto request = CFDictionaryCreate(nullptr, fields, values, 5, &kCFTypeDictionaryKeyCallBacks,
                                            &kCFTypeDictionaryValueCallBacks);
    CFRelease(user);
    CFTypeRef result = nullptr;
    const auto status = SecItemCopyMatching(request, &result);
    CFRelease(request);
    if (status == errSecSuccess && result && CFGetTypeID(result) == CFDataGetTypeID())
        key = QByteArray::fromCFData(static_cast<CFDataRef>(result));
    if (result)
        CFRelease(result);
    if (status == errSecItemNotFound)
        return Result::Missing;
    if (status != errSecSuccess)
        return Result::Unavailable;
#elif defined(Q_OS_LINUX)
    const auto tool = QStandardPaths::findExecutable("secret-tool");
    if (tool.isEmpty())
        return Result::Unavailable;
    QProcess query;
    query.start(tool, {"lookup", "service", "kolboo", "username", account});
    if (!query.waitForStarted(2000) || !query.waitForFinished(15000) ||
        query.exitStatus() != QProcess::NormalExit)
        return Result::Unavailable;
    if (query.exitCode() == 1 && query.readAllStandardError().isEmpty())
        return Result::Missing;
    if (query.exitCode() != 0)
        return Result::Unavailable;
    key = query.readAllStandardOutput().trimmed();
#endif
    if (key.isEmpty())
        return Result::Unavailable;
    const auto error = saveCredential(provider.id, key);
    key.fill(0);
    return error.isEmpty() ? Result::Copied : Result::Unavailable;
}
} // namespace
QJsonArray transferKolbooKeys(const QList<ProviderTransfer>& approved, const QJsonObject& settings,
                              const std::function<bool()>& cancelled) {
    QJsonArray outcomes;
    if (approved.isEmpty())
        return outcomes;
    // Reread only this device's original app metadata. A backup must not
    // redirect a custom provider key to a different endpoint.
    const auto local = inspectKolboo({}, settings);
    QHash<QString, QJsonObject> available;
    if (local["local"].toBool())
        for (const auto& value : local["providers"].toArray()) {
            const auto row = value.toObject();
            if (!row.contains("issue") && row["exists"].toBool())
                available.insert(row["legacy"].toString(), row);
        }
    for (const auto& provider : approved) {
        if (cancelled && cancelled())
            break;
        const auto row = available.take(provider.legacy);
        QString state = "unavailable";
        if (row["id"] == provider.id && !provider.id.isEmpty() &&
            row["base"].toString() == provider.base &&
            (kolbooBuiltin(provider.id) ? provider.id == provider.legacy
                                        : customId(provider.base) == provider.id)) {
            const auto current = readCredential(provider.id);
            if (current.environment || (current.ready() && !provider.replace))
                state = "kept";
            else if (current.error.isEmpty() && !(cancelled && cancelled())) {
                switch (transfer(provider)) {
                case Result::Copied:
                    state = "copied";
                    break;
                case Result::Missing:
                    state = "missing";
                    break;
                case Result::Unavailable:
                    break;
                }
            }
        }
        outcomes.append(QJsonObject{{"id", provider.id}, {"status", state}});
    }
    return outcomes;
}
} // namespace kol
