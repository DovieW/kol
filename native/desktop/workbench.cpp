#include "workbench.h"
#include "ipc/channel.h"
#include "runtime.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <utility>
namespace kol {
namespace {
// Match stateRoot() in src/config.ts. A dictation-only profile should not
// start Bun, create two empty databases, or pay for a legacy scan on launch.
QString libraryRoot() {
    const auto overridePath = qEnvironmentVariable("TRANSCRIBE_STATE_DIR");
    if (!overridePath.isEmpty())
        return QDir(overridePath).absolutePath();
    auto state = qEnvironmentVariable("XDG_STATE_HOME");
    if (state.isEmpty())
        state = QDir::homePath() + "/.local/state";
    const auto preferred = state + "/transcribe";
    const auto legacy = state + "/dotfiles/transcribe";
    return QFileInfo::exists(preferred) || !QFileInfo::exists(legacy) ? preferred : legacy;
}
} // namespace
Workbench::Workbench() {
    process_.setStandardErrorFile(QProcess::nullDevice());
    connect(&process_, &QProcess::readyReadStandardOutput, this, &Workbench::read);
    connect(&process_, &QProcess::errorOccurred, this, [this](auto error) {
        if (error == QProcess::FailedToStart)
            failAll();
        else if (error == QProcess::WriteError || error == QProcess::ReadError) {
            broken_ = true;
            process_.kill();
        }
    });
    connect(&process_, &QProcess::finished, this, [this] {
        read();
        const bool expected = stopping_ && !broken_;
        stopping_ = broken_ = false;
        buffer_.clear();
        if (!expected)
            failAll();
        else if (!queued_.isEmpty())
            launch();
    });
}
Workbench::~Workbench() {
    process_.disconnect(this);
    if (process_.state() != QProcess::NotRunning) {
        process_.closeWriteChannel();
        if (!process_.waitForFinished(1500)) {
            process_.terminate();
            process_.waitForFinished(1500);
        }
    }
}
void Workbench::launch() {
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("KOL_NATIVE_EXE", QCoreApplication::applicationFilePath());
    process_.setProcessEnvironment(env);
    process_.start(sibling("transcribe"), {"--native-bridge"});
    if (!queued_.isEmpty() && process_.state() != QProcess::NotRunning) {
        process_.write(queued_);
        queued_.clear();
    }
}
void Workbench::request(QString action, const QJsonObject& args, Reply reply) {
    const bool sharedList = action == "library" && args["action"] == "list";
    if (sharedList || action == "libraryFiles") {
        if (process_.state() == QProcess::NotRunning && !busy()) {
            const auto root = libraryRoot();
            if (sharedList ? !QFileInfo::exists(root + "/speech/library.sqlite")
                           : !QFileInfo::exists(root + "/library.sqlite3") &&
                                 !QFileInfo::exists(root + "/sources")) {
                reply(ok(QJsonArray{}));
                return;
            }
        }
    } else {
        attached_ = true;
    }
    if (pending_.size() >= 32 || queued_.size() + process_.bytesToWrite() > requestLimit * 2) {
        reply(problem("Wait for the file engine to catch up."));
        return;
    }
    const int id = ++sequence_;
    const auto data = frame({{"id", id}, {"action", action}, {"params", args}});
    pending_.insert(id, std::move(reply));
    if (stopping_ || process_.state() == QProcess::NotRunning) {
        queued_.append(data);
        if (!stopping_)
            launch();
    } else if (process_.write(data) != data.size()) {
        auto cb = pending_.take(id);
        if (cb)
            cb(problem("Unable to reach the file engine."));
    }
}
void Workbench::read() {
    buffer_ += process_.readAllStandardOutput();
    for (;;) {
        const auto pos = buffer_.indexOf('\n');
        if (pos < 0 && buffer_.size() <= responseLimit)
            return;
        const auto obj = pos >= 0 && pos <= responseLimit
                             ? QJsonDocument::fromJson(buffer_.left(pos)).object()
                             : QJsonObject{};
        if (obj.isEmpty()) {
            broken_ = true;
            process_.kill();
            return;
        }
        buffer_.remove(0, pos + 1);
        if (obj["event"] == "workbench") {
            const auto data = obj["data"].toObject();
            active_ = data["active"].toInt();
            jobs_ = data["jobs"].toArray();
            emit update(data);
        } else {
            auto cb = pending_.take(obj["id"].toInt());
            if (cb)
                cb(obj);
        }
        closeIfIdle();
    }
}
void Workbench::pauseAll() {
    const bool wasAttached = attached_;
    request("pauseAll", {}, [](const QJsonObject&) {});
    attached_ = wasAttached;
}
void Workbench::drain() {
    if (!busy()) {
        emit drained();
        return;
    }
    if (draining_)
        return;
    draining_ = true;
    request("shutdown", {}, [](const QJsonObject&) {});
}
void Workbench::detach() {
    attached_ = false;
    closeIfIdle();
}
void Workbench::closeIfIdle() {
    if (draining_ && !busy()) {
        draining_ = false;
        emit drained();
    }
    if (attached_ || busy() || stopping_ || process_.state() == QProcess::NotRunning)
        return;
    stopping_ = true;
    process_.closeWriteChannel();
}
void Workbench::failAll() {
    const auto message =
        "File engine unavailable. Check the installation and review unfinished runs before resuming.";
    const auto pending = std::exchange(pending_, {});
    const auto notify = active_ > 0;
    queued_.clear();
    active_ = 0;
    jobs_ = {};
    for (const auto& cb : pending)
        cb(problem(message));
    if (notify) {
        emit update({{"active", 0}, {"jobs", jobs_}});
        emit failed(message);
    }
    closeIfIdle();
}
} // namespace kol
