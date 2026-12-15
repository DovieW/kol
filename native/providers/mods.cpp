#include "mods.h"
#include "core/settings.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

namespace kol {
namespace {
QString program() {
    QString path = qEnvironmentVariable("DESKTOP_MODS_BIN");
    if (path.isEmpty()) {
#ifdef Q_OS_WIN
        const auto base = qEnvironmentVariable("LOCALAPPDATA");
        if (base.isEmpty())
            return {};
        path = base + "/Desktop Mods/Programs/commands/mods.exe";
#elif defined(Q_OS_LINUX)
        path = QDir::homePath() + "/.local/lib/kol-provider-bridge/kol-bridge";
        if (!QFileInfo::exists(path))
            path = QDir::homePath() + "/.local/bin/mods";
#else
        return {};
#endif
    }
    const QFileInfo info(path);
    if (!info.isAbsolute() || !info.isFile() || !info.isExecutable())
        return {};
    return info.absoluteFilePath();
}
constexpr auto unavailable =
    "Desktop Mods is unavailable. Check the installation and grant in AI Providers.";
constexpr auto unknown =
    "No confirmed result from Desktop Mods. Check before retrying; a charge may apply.";
ModsResult failed(bool status) {
    return {{}, status ? unavailable : unknown, !status};
}
ModsResult decode(QByteArray bytes, bool status) {
    const auto result = QJsonDocument::fromJson(bytes).object();
    if (result["v"] != 1 || !result["ok"].isBool())
        return failed(status);
    if (!result["ok"].toBool()) {
        const auto code = result["code"].toString();
        if (code == "unconfirmed")
            return failed(status);
        if (code == "unrecognized_client" || code == "access_denied" || code == "unconfigured")
            return {{}, "Allow this build in Desktop Mods → AI Providers and check the saved key."};
        if (code == "unsupported_selection" || code == "unsupported_option")
            return {{}, "Desktop Mods does not support this model or option."};
        if (code == "invalid_request" || code == "request_too_large")
            return {{}, "Desktop Mods rejected this request. Check the recording size and settings."};
        if (code == "provider_429")
            return {{}, "Provider rate or quota limit reached. Check before retrying."};
        if (code == "provider_401" || code == "provider_403")
            return {{}, "Provider denied access. Check credentials in Desktop Mods."};
        if (code == "provider_400" || code == "provider_404" || code == "provider_413" ||
            code == "provider_422")
            return {{}, "Provider rejected the request. Check the model and settings."};
        return failed(status);
    }
    auto data = result["data"].toObject();
    if (!status) {
        if (data["session"].isString())
            return {QJsonObject{{"session", data["session"]}}, {}};
        if (!data["text"].isString())
            return failed(false);
        return {QJsonObject{{"text", data["text"]}}, {}};
    }
    if (!data["providers"].isObject() || !data["defaults"].isObject())
        return failed(true);
    QJsonObject providers, defaults;
    for (auto name : QStringList{"openai", "groq"}) {
        const auto info = data["providers"].toObject()[name].toObject();
        QJsonObject models;
        for (auto task : QStringList{"transcribe", "text"}) {
            QJsonArray items;
            for (const auto& entry : info["models"].toObject()[task].toArray()) {
                const auto id = entry.toString();
                if (task == "text" && name == "openai" && writingModel(id).isEmpty())
                    continue;
                if (task == "transcribe" && modelInfo(name, id).isEmpty())
                    continue;
                if (id.isEmpty() || id.size() > 128 || items.size() >= 100)
                    continue;
                items.append(id);
            }
            models[task] = items;
            const auto choice = data["defaults"].toObject()[task].toObject();
            if (choice["provider"] == name && items.contains(choice["model"]))
                defaults[task] = QJsonObject{{"provider", name}, {"model", choice["model"]}};
        }
        providers[name] = QJsonObject{{"granted", info["granted"].toBool()},
                                      {"configured", info["configured"].toBool()},
                                      {"models", models}};
    }
    const auto entries = data["providers"].toObject();
    for (const auto &key : entries.keys()) {
        auto info = entries[key].toObject();
        if (key.startsWith("custom-") && info["granted"].toBool() && customId(info["base"].toString()) == key)
            providers[key] = QJsonObject{{"base", info["base"]}, {"models", info["models"]},
                                         {"configured", info["configured"].toBool()}, {"granted", true}};
    }
    return {QJsonObject{{"providers", providers}, {"defaults", defaults}}, {}};
}
} // namespace
ModsRequest::ModsRequest(QObject* parent) : QObject(parent) {
}
ModsRequest::~ModsRequest() {
    cancel();
}
void ModsRequest::start(QJsonObject packet, ModsCallback callback) {
    callback_ = std::move(callback);
    status_ = packet["op"] == "status";
    auto exe = program();
    if (exe.isEmpty()) {
        done({{}, unavailable});
        return;
    }
    packet["v"] = 1;
    packet["client"] = "kol";
    auto bytes = QJsonDocument(packet).toJson(QJsonDocument::Compact);
    if (bytes.size() > 40 * 1024 * 1024) {
        done({{}, "Request exceeds the Desktop Mods size limit."});
        return;
    }
    auto env = QProcessEnvironment::systemEnvironment();
    for (auto name : env.keys()) {
        if (name.endsWith("_KEY", Qt::CaseInsensitive) || name.contains("TOKEN", Qt::CaseInsensitive) ||
            name.contains("SECRET", Qt::CaseInsensitive) ||
            name.contains("PASSWORD", Qt::CaseInsensitive) || name == "KOL_HOME" ||
            name == "KOL_NATIVE_EXE")
            env.remove(name);
    }
    process_.setProcessEnvironment(env);
    process_.setStandardErrorFile(QProcess::nullDevice());
    connect(&process_, &QProcess::readyReadStandardOutput, this, &ModsRequest::drain);
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            done({{}, unavailable});
        else
            done(failed(status_));
    });
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        drain();
        if (callback_)
            done(!code && status == QProcess::NormalExit ? decode(std::move(response_), status_)
                                                         : failed(status_));
    });
    connect(&process_, &QProcess::started, this, [this, bytes = std::move(bytes)] {
        if (process_.write(bytes) != bytes.size()) {
            done(failed(status_));
            return;
        }
        process_.closeWriteChannel();
    });
    QTimer::singleShot(status_ ? 10000 : 180000, this, [this] { done(failed(status_)); });
    process_.start(exe, {"provider-bridge", "--stdio"});
}
void ModsRequest::drain() {
    response_.append(process_.readAllStandardOutput());
    while (partial && response_.startsWith('@')) {
        const auto pos = response_.indexOf('\n');
        if (pos < 0)
            break;
        auto delta = QJsonDocument::fromJson(response_.mid(1, pos - 1)).object()["delta"].toString();
        response_.remove(0, pos + 1);
        partial(delta);
    }
    if (response_.size() > (status_ ? 128 * 1024 : 8 * 1024 * 1024))
        done(failed(status_));
}
void ModsRequest::done(ModsResult result) {
    if (!callback_)
        return;
    auto send = std::move(callback_);
    cancel();
    send(std::move(result));
}
void ModsRequest::cancel() {
    callback_ = {};
    process_.disconnect(this);
    if (process_.state() != QProcess::NotRunning)
        process_.kill();
    response_.clear();
}
} // namespace kol
