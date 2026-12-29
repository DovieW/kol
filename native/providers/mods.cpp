#include "mods.h"
#include "core/settings.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>
#include <atomic>

namespace kol {
namespace {
std::atomic_bool enabled{true};
QString program() {
    if (!modsEnabled())
        return {};
    QString path = qEnvironmentVariable("DESKTOP_MODS_BIN");
    if (path.isEmpty()) {
#ifdef Q_OS_WIN
        const auto base = qEnvironmentVariable("LOCALAPPDATA");
        if (base.isEmpty())
            return {};
        path = base + "/Desktop Mods/Programs/commands/mods.exe";
#elif defined(Q_OS_LINUX)
        path = QDir::homePath() + "/.local/bin/mods";
        const auto installed = QFileInfo(path).canonicalFilePath();
        const auto companion = QDir::homePath() + "/.local/lib/kol-provider-bridge/kol-bridge";
        if (installed.contains(QRegularExpression(R"(/desktop-mods/0\.2\.[0-3]/mods$)")) &&
            QFileInfo::exists(companion))
            path = companion;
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
    return {{},
            status ? unavailable : unknown,
            status ? ProviderFailure::Unavailable : ProviderFailure::BridgeInterrupted};
}
ModsResult decode(QByteArray bytes, bool status, int version) {
    const auto result = QJsonDocument::fromJson(bytes).object();
    if (result["v"] != version || !result["ok"].isBool())
        return failed(status);
    if (!result["ok"].toBool()) {
        const auto code = result["code"].toString();
        if (code == "unconfirmed")
            return status ? failed(true) : ModsResult{{}, unknown, ProviderFailure::Unconfirmed};
        if (code == "unavailable")
            return {{}, unavailable, ProviderFailure::Unavailable};
        if (code == "unconfigured")
            return {{}, "Configure the selected provider in Desktop Mods → AI Providers.",
                    ProviderFailure::MissingKey};
        if (code == "unrecognized_client" || code == "access_denied")
            return {{},
                    "Allow this build in Desktop Mods → AI Providers and check the saved key.",
                    ProviderFailure::AccessDenied};
        if (code == "unsupported_selection" || code == "unsupported_option")
            return {{}, "Desktop Mods does not support this model or option.", ProviderFailure::Rejected};
        if (code == "invalid_request" || code == "request_too_large")
            return {{},
                    "Desktop Mods rejected this request. Check the recording size and settings.",
                    ProviderFailure::Rejected};
        if (code == "provider_429")
            return {{},
                    "Provider rate or quota limit reached. Check before retrying.",
                    ProviderFailure::RateLimited};
        if (code == "provider_401" || code == "provider_403")
            return {{},
                    "Provider denied access. Check credentials in Desktop Mods.",
                    ProviderFailure::AccessDenied};
        if (code == "provider_400" || code == "provider_404" || code == "provider_413" ||
            code == "provider_422")
            return {{},
                    "Provider rejected the request. Check the model and settings.",
                    ProviderFailure::Rejected};
        return failed(status);
    }
    auto data = result["data"].toObject();
    if (!status) {
        if (data["session"].isString())
            return {QJsonObject{{"session", data["session"]}}, {}};
        if (!data["text"].isString())
            return failed(false);
        return {QJsonObject{{"text", data["text"]}, {"usage", data["usage"].toObject()}}, {}};
    }
    if (!data["providers"].isObject())
        return failed(true);
    QJsonObject providers, defaults;
    const auto entries = data["providers"].toObject();
    for (const auto& name : entries.keys()) {
        const auto info = entries[name].toObject();
        const bool custom = name.startsWith("custom-") && validId(name.mid(7));
        if (name != "openai" && name != "groq" && !custom)
            continue;
        if (custom && !info["granted"].toBool())
            continue;
        if (custom && version == 1 && customId(info["base"].toString()) != name)
            continue;
        const auto kind =
            version == 1 ? (custom ? QString("custom") : name) : info["kind"].toString(name);
        if (!QStringList{"openai", "groq", "custom"}.contains(kind) || (!custom && kind != name))
            continue;
        QJsonObject models;
        for (auto task : QStringList{"transcribe", "text"}) {
            QJsonArray items;
            for (const auto& entry : info["models"].toObject()[task].toArray()) {
                const auto id = entry.toString();
                if (!validModsModel(id) || items.size() >= 256 || items.contains(id))
                    continue;
                if (task == "transcribe" && modelInfo("openai", id)["live"].toBool() && kind != "openai")
                    continue;
                if (info["granted"].toBool())
                    items.append(id);
            }
            models[task] = items;
            const auto choice = data["defaults"].toObject()[task].toObject();
            if (choice["provider"] == name && items.contains(choice["model"]))
                defaults[task] = QJsonObject{{"provider", name}, {"model", choice["model"]}};
        }
        QJsonArray vision;
        if (version == 2)
            for (const auto& id : info["imageInputModels"].toArray())
                if (models["text"].toArray().contains(id) && !vision.contains(id))
                    vision.append(id);
        QJsonObject row{{"granted", info["granted"].toBool()},
                        {"imageInputModels", vision},
                        {"configured", info["configured"].toBool()},
                        {"models", models},
                        {"kind", kind},
                        {"name", info["name"].toString(name).left(100)},
                        {"protocol", info["protocol"] == "responses" ? "responses" : "chat"}};
        if (custom && version == 1)
            row["base"] = info["base"];
        providers[name] = row;
    }
    return {QJsonObject{{"version", version}, {"providers", providers}, {"defaults", defaults}}, {}};
}
} // namespace
void setModsEnabled(bool allowed) { enabled = allowed; }
bool modsEnabled() { return enabled.load(); }
bool modsInstalled() { return !program().isEmpty(); }
ModsRequest::ModsRequest(QObject* parent) : QObject(parent) {
}
ModsRequest::~ModsRequest() {
    cancel();
}
void ModsRequest::start(QJsonObject packet, ModsCallback callback) {
    callback_ = std::move(callback);
    pending_ = packet;
    // Endpoint hashes are v1 aliases only. Never reinterpret one as a v2 account.
    discover(packet["provider"].toString().startsWith("custom-") ? 1 : 2);
}
void ModsRequest::discover(int version) {
    probe_ = new ModsRequest(this);
    probe_->callback_ = [this, version](ModsResult r) {
        probe_->deleteLater();
        probe_ = nullptr;
        if (!callback_)
            return;
        if (!r.error.isEmpty() && version == 2) {
            discover(1);
            return;
        }
        if (!r.error.isEmpty() || pending_["op"] == "status") {
            // A failed status probe has not submitted the pending audio.
            if (pending_["op"] == "transcribe" && r.failure == ProviderFailure::Unavailable)
                r.failure = ProviderFailure::PreflightFailed;
            done(r);
            return;
        }
        const auto provider = pending_["provider"].toString();
        const auto id = provider.section(':', -1);
        const auto info = r.data["providers"].toObject()[id].toObject();
        if (provider.startsWith("mods:") &&
            (version != 2 || info["kind"] != provider.section(':', 1, 1))) {
            done({{},
                  "Desktop Mods account unavailable. Refresh and reselect the account.",
                  ProviderFailure::Unavailable});
            return;
        }
        if (info["granted"].toBool() && !info["configured"].toBool()) {
            const auto label = id == "openai" ? QString("OpenAI") : id == "groq" ? QString("Groq")
                                                                                : pending_["model"].toString();
            done({{}, label + " needs setup in Desktop Mods → AI Providers.", ProviderFailure::MissingKey});
            return;
        }
        if (!info["granted"].toBool() ||
            !info["models"].toObject()[pending_["op"].toString()].toArray().contains(pending_["model"])) {
            done({{},
                  "Check this account, model and feature grant in Desktop Mods. Reselect if it changed.",
                  ProviderFailure::AccessDenied});
            return;
        }
        if (pending_["data"].toObject().contains("image") &&
            (version != 2 || pending_["op"] != "text" ||
             !info["imageInputModels"].toArray().contains(pending_["model"]))) {
            done({{},
                  "Desktop Mods does not support screenshot context with this model.",
                  ProviderFailure::Rejected});
            return;
        }
        pending_["provider"] = id;
        invoke(std::move(pending_), version);
    };
    probe_->invoke({{"op", "status"}}, version);
}
void ModsRequest::invoke(QJsonObject packet, int version) {
    status_ = packet["op"] == "status";
    auto exe = program();
    if (exe.isEmpty()) {
        done({{}, unavailable, ProviderFailure::Unavailable});
        return;
    }
    packet["v"] = version;
    packet["client"] = "kol";
    auto bytes = QJsonDocument(packet).toJson(QJsonDocument::Compact);
    if (bytes.size() > 40 * 1024 * 1024) {
        done({{}, "Request exceeds the Desktop Mods size limit.", ProviderFailure::Rejected});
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
    process_ = new QProcess(this);
    process_->setProcessEnvironment(env);
    process_->setStandardErrorFile(QProcess::nullDevice());
    connect(process_, &QProcess::readyReadStandardOutput, this, &ModsRequest::drain);
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            done({{}, unavailable, ProviderFailure::Unavailable});
        else
            done(failed(status_));
    });
    connect(process_, &QProcess::finished, this, [this, version](int code, QProcess::ExitStatus status) {
        drain();
        if (callback_)
            done(!code && status == QProcess::NormalExit ? decode(std::move(response_), status_, version)
                                                         : failed(status_));
    });
    connect(process_, &QProcess::started, this, [this, bytes = std::move(bytes)] {
        if (process_->write(bytes) != bytes.size()) {
            done(failed(status_));
            return;
        }
        process_->closeWriteChannel();
    });
    QTimer::singleShot(status_ ? 10000 : 180000, this, [this] { done(failed(status_)); });
    process_->start(exe, {"provider-bridge", "--stdio"});
}
void ModsRequest::drain() {
    response_.append(process_->readAllStandardOutput());
    while (partial && response_.startsWith('@')) {
        const auto pos = response_.indexOf('\n');
        if (pos < 0)
            break;
        auto delta = QJsonDocument::fromJson(response_.mid(1, pos - 1)).object()["delta"].toString();
        response_.remove(0, pos + 1);
        partial(delta);
    }
    if (response_.size() > (status_ ? 4096 * 1024 : 8 * 1024 * 1024))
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
    if (probe_)
        probe_->cancel();
    pending_ = {};
    if (auto* child = process_) {
        process_ = nullptr;
        child->disconnect(this);
        if (child->state() != QProcess::NotRunning) {
            // Reap the losing bridge asynchronously so delivery never waits for its exit.
            auto* app = QCoreApplication::instance();
            child->setParent(app && app->thread() == thread() ? app : nullptr);
            connect(child, &QProcess::stateChanged, child, [child](QProcess::ProcessState state) {
                if (state == QProcess::NotRunning)
                    child->deleteLater();
                else if (state == QProcess::Running)
                    child->kill();
            });
            child->kill();
        }
    }
    response_.clear();
}
} // namespace kol
