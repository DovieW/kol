#include "wallet.h"
#include "core/organization.h"
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrl>
#if defined(Q_OS_LINUX)
#include <QtDBus>
#include <QProcess>
#include <QStandardPaths>
#elif defined(Q_OS_WIN)
#include <windows.h>
#include <wincred.h>
#elif defined(Q_OS_MACOS)
#include <Security/Security.h>
#endif

namespace kol {
namespace {
const QString unavailable = "Cannot access the system wallet. Unlock it or use an environment variable.";
const QString malformed = "Invalid credential. Replace it in Settings.";
const QString app = "transcribe-cli";
enum class Action { Read, Write, Remove };
#if defined(Q_OS_LINUX)
bool kwallet(Action action, const QString& provider, QByteArray& data) {
    const auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    const QString version = bus.interface()->isServiceRegistered("org.kde.kwalletd5").value() &&
                                    !bus.interface()->isServiceRegistered("org.kde.kwalletd6").value()
                                ? "5"
                                : "6";
    QDBusInterface wallet("org.kde.kwalletd" + version, "/modules/kwalletd" + version, "org.kde.KWallet",
                          bus);
    if (!wallet.isValid())
        return false;
    wallet.setTimeout(15000);
    const QDBusReply<QString> name = wallet.call("localWallet");
    if (!name.isValid())
        return false;
    const QDBusReply<int> opened = wallet.call("open", name.value(), qlonglong(0), app);
    if (!opened.isValid() || opened.value() < 0)
        return false;
    const auto handle = opened.value();
    const auto entry = app + ":" + provider;
    const QDBusReply<bool> folder = wallet.call("hasFolder", handle, app, app);
    if (!folder.isValid())
        return false;
    if (!folder.value()) {
        if (action != Action::Write)
            return true;
        const QDBusReply<bool> created = wallet.call("createFolder", handle, app, app);
        if (!created.isValid() || !created.value())
            return false;
    }
    if (action == Action::Write) {
        const QDBusReply<int> result =
            wallet.call("writePassword", handle, app, entry, QString::fromUtf8(data), app);
        return result.isValid() && result.value() == 0;
    }
    const QDBusReply<bool> exists = wallet.call("hasEntry", handle, app, entry, app);
    if (!exists.isValid() || !exists.value())
        return exists.isValid();
    if (action == Action::Remove) {
        const QDBusReply<int> result = wallet.call("removeEntry", handle, app, entry, app);
        return result.isValid() && result.value() == 0;
    }
    const QDBusReply<QString> result = wallet.call("readPassword", handle, app, entry, app);
    data = result.value().toUtf8();
    return result.isValid() && !data.isEmpty();
}
bool store(Action action, const QString& provider, QByteArray& data) {
    const auto secretTool = QStandardPaths::findExecutable("secret-tool");
    if (secretTool.isEmpty() || (qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("KDE") &&
                                 (!QStandardPaths::findExecutable("kwallet-query").isEmpty() ||
                                  !QStandardPaths::findExecutable("kwallet6-query").isEmpty())))
        return kwallet(action, provider, data);
    QStringList args;
    switch (action) {
    case Action::Read:
        args << "lookup";
        break;
    case Action::Remove:
        args << "clear";
        break;
    case Action::Write:
        args << "store" << "--label" << app + " " + provider;
        break;
    }
    args << "application" << app << "provider" << provider;
    QProcess child;
    child.start(secretTool, args);
    if (!child.waitForStarted(2000))
        return false;
    if (action == Action::Write && child.write(data) != data.size())
        return false;
    child.closeWriteChannel();
    if (!child.waitForFinished(15000) || child.exitStatus() != QProcess::NormalExit)
        return false;
    if (action == Action::Read)
        data = child.readAllStandardOutput().trimmed();
    return child.exitCode() == 0 || (action != Action::Write && child.exitCode() == 1 &&
                                     child.readAllStandardError().isEmpty() && data.isEmpty());
}
#elif defined(Q_OS_WIN)
bool store(Action action, const QString& provider, QByteArray& data) {
    // Bun.secrets stores a generic credential under service/name, as UTF-8.
    auto key = (app + "/" + provider).toStdWString();
    if (action == Action::Remove)
        return CredDeleteW(key.c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
    if (action == Action::Read) {
        PCREDENTIALW credential = nullptr;
        if (!CredReadW(key.c_str(), CRED_TYPE_GENERIC, 0, &credential))
            return GetLastError() == ERROR_NOT_FOUND;
        data = QByteArray(reinterpret_cast<const char*>(credential->CredentialBlob),
                          credential->CredentialBlobSize);
        CredFree(credential);
        return true;
    }
    if (data.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE)
        return false;
    CREDENTIALW entry{};
    entry.Type = CRED_TYPE_GENERIC;
    entry.TargetName = key.data();
    entry.Persist = CRED_PERSIST_LOCAL_MACHINE;
    entry.CredentialBlob = reinterpret_cast<LPBYTE>(data.data());
    entry.CredentialBlobSize = DWORD(data.size());
    return CredWriteW(&entry, 0);
}
#elif defined(Q_OS_MACOS)
bool store(Action action, const QString& provider, QByteArray& data) {
    const auto account = provider.toCFString();
    const void* keys[] = {kSecClass, kSecAttrService, kSecAttrAccount};
    const void* values[] = {kSecClassGenericPassword, CFSTR("transcribe-cli"), account};
    const auto base = CFDictionaryCreate(nullptr, keys, values, 3, &kCFTypeDictionaryKeyCallBacks,
                                         &kCFTypeDictionaryValueCallBacks);
    auto query = CFDictionaryCreateMutableCopy(nullptr, 0, base);
    CFRelease(account);
    CFRelease(base);
    OSStatus status;
    if (action == Action::Remove)
        status = SecItemDelete(query);
    else if (action == Action::Read) {
        CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
        CFTypeRef result = nullptr;
        status = SecItemCopyMatching(query, &result);
        if (status == errSecSuccess && result)
            data = QByteArray::fromCFData(static_cast<CFDataRef>(result));
        if (result)
            CFRelease(result);
    } else {
        auto secret = data.toCFData();
        const void* updateKeys[] = {kSecValueData};
        const void* updateValues[] = {secret};
        auto updates =
            CFDictionaryCreate(nullptr, updateKeys, updateValues, 1, &kCFTypeDictionaryKeyCallBacks,
                               &kCFTypeDictionaryValueCallBacks);
        status = SecItemUpdate(query, updates);
        if (status == errSecItemNotFound) {
            CFDictionarySetValue(query, kSecValueData, secret);
            status = SecItemAdd(query, nullptr);
        }
        CFRelease(updates);
        CFRelease(secret);
    }
    CFRelease(query);
    return status == errSecSuccess || (action != Action::Write && status == errSecItemNotFound);
}
#endif
bool stagingSlot(const QString& provider) {
    return provider.startsWith("pending-") && isWorkProvider(provider.mid(8));
}

bool validKey(const QByteArray& key) {
    if (key.isEmpty() || key.size() > 2048)
        return false;
    for (const auto c : key)
        if (c < '!' || c > '~')
            return false;
    return true;
}
} // namespace
QString stagedWorkKeyId(const QJsonObject& pending) {
    const auto id = workProviderId(pending["url"].toString());
    return pending["stagedKey"].toBool() && !id.isEmpty() ? "pending-" + id : QString{};
}

QString environmentKey(const QString& provider) {
    if (isWorkProvider(provider))
        return "KOL_WORK_" + provider.mid(12).toUpper() + "_KEY";
    if (QRegularExpression(R"(^custom-[a-f0-9]{32}$)").match(provider).hasMatch())
        return "KOL_CUSTOM_" + provider.mid(7).toUpper() + "_KEY";
    if (provider == "openai")
        return "OPENAI_API_KEY";
    if (provider == "groq")
        return "GROQ_API_KEY";
    if (provider == "fireworks")
        return "FIREWORKS_API_KEY";
    if (provider == "microsoft")
        return "AZURE_SPEECH_KEY";
    if (provider == "assemblyai")
        return "ASSEMBLYAI_API_KEY";
    if (provider == "deepgram")
        return "DEEPGRAM_API_KEY";
    if (provider == "elevenlabs")
        return "ELEVENLABS_API_KEY";
    return {};
}
QJsonObject Credential::status() const {
    return {{"ready", ready()},
            {"source", environment ? "environment"
                       : ready()   ? "wallet"
                                   : "none"},
            {"error", error},
            {"endpoint", endpoint}};
}
Credential readCredential(const QString& provider, bool allowEnvironment) {
    Credential result;
    const auto env = environmentKey(provider);
    if (env.isEmpty() && (allowEnvironment || !stagingSlot(provider))) {
        result.error = "Unknown provider.";
        return result;
    }
    if (allowEnvironment) {
        result.key = qgetenv(env.toLatin1().constData());
        result.environment = !result.key.isEmpty();
        if (provider == "microsoft")
            result.endpoint = qEnvironmentVariable("AZURE_SPEECH_ENDPOINT");
    }
    if (!result.environment || (provider == "microsoft" && result.endpoint.isEmpty())) {
        QByteArray data;
        if (!store(Action::Read, provider, data)) {
            result.error = unavailable;
            return result;
        }
        if (!data.isEmpty()) {
            const auto json = QJsonDocument::fromJson(data);
            if (!json.isObject()) {
                result.error = malformed;
                return result;
            }
            if (result.key.isEmpty())
                result.key = json.object()["key"].toString().toUtf8();
            if (provider == "microsoft" && result.endpoint.isEmpty())
                result.endpoint = json.object()["endpoint"].toString();
        }
    }
    if (!result.key.isEmpty() && !validKey(result.key))
        result.error = malformed;
    return result;
}
QString saveCredential(const QString& provider, const QByteArray& key, const QString& endpoint) {
    if ((environmentKey(provider).isEmpty() && !stagingSlot(provider)) || !validKey(key))
        return malformed;
    QJsonObject json{{"key", QString::fromLatin1(key)}};
    if (provider == "microsoft") {
        const QUrl url(endpoint, QUrl::StrictMode);
        if (!url.isValid() || url.scheme() != "https" || url.host().isEmpty() || url.hasQuery() ||
            url.hasFragment() || !url.userInfo().isEmpty() ||
            (url.path() != "/" && !url.path().isEmpty()))
            return "Use an Azure Speech HTTPS origin.";
        json["endpoint"] = url.toString(QUrl::RemovePath);
    }
    auto data = QJsonDocument(json).toJson(QJsonDocument::Compact);
    return store(Action::Write, provider, data) ? QString{} : unavailable;
}
QString removeCredential(const QString& provider) {
    if (environmentKey(provider).isEmpty() && !stagingSlot(provider))
        return malformed;
    QByteArray empty;
    return store(Action::Remove, provider, empty) ? QString{} : unavailable;
}
QByteArray loadPasteGrant() {
    QByteArray token;
    if (!store(Action::Read, "kol-wayland-paste", token) || !validKey(token))
        return {};
    return token;
}
bool savePasteGrant(QByteArray value) {
    return store(value.isEmpty() ? Action::Remove : Action::Write, "kol-wayland-paste", value);
}
} // namespace kol
