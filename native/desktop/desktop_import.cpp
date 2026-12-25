#include "core/import.h"
#include "core/kolboo_store.h"
#include "desktop.h"
#include "providers/kolboo_wallet.h"
#include <QFutureWatcher>
#include <QPromise>
#include <QtConcurrentRun>

namespace kol {
// Keep the latest transfer visible across page changes and window restarts.
// The watcher often emits both text and value changes for the same update.
void Desktop::setImportProgress(QJsonObject progress) {
    if (importStop_)
        progress["stopping"] = importStop_->load();
    if (importProgress_ == progress)
        return;
    importProgress_ = std::move(progress);
    server_.notify("import.progress", importProgress_);
}

void Desktop::importData(const QString& command, const QJsonObject& args,
                         const std::function<void(QJsonObject)>& reply) {
    if (command == "import.cancel") {
        if (importStop_) {
            importStop_->store(true);
            setImportProgress(importProgress_);
        }
        return reply(ok());
    }
    if (command == "import.inspect") {
        auto* worker = new QFutureWatcher<QJsonObject>(this);
        connect(worker, &QFutureWatcher<QJsonObject>::finished, this, [worker, reply, this] {
            worker->deleteLater();
            auto info = worker->result();
            info["moved"] = KolbooStore(history_).moved();
            reply(ok(info));
        });
        worker->setFuture(
            QtConcurrent::run(inspectKolboo, args["folder"].toString(), settings_.values()));
        return;
    }
    if (importStop_)
        return reply(problem("Another import is running."));
    const bool restore = command == "import.restore";
    const bool apply = command == "import.apply";
    const auto token = args["token"].toString();
    if (!(apply || restore || command == "import.preview"))
        return reply(problem("Unknown import action."));
    if (apply && token.isEmpty())
        return reply(problem("Preview the selection again."));
    if (restore && (!args["confirmed"].toBool() || !args["files"].toInt() ||
                    KolbooStore(history_).moved()["files"] != args["files"]))
        return reply(problem("Review the number of recordings and confirm the return again."));
    const auto options = args["options"].toObject();
    const auto providers = options["providers"].toObject();
    bool transferring = false;
    for (auto it = providers.constBegin(); it != providers.constEnd(); ++it) {
        const auto action = it.value().toObject().value("key");
        if (action == "missing" || action == "replace")
            transferring = true;
    }
    if (apply && transferring && (!args["confirmKeys"].toBool() || walletBusy_))
        return reply(problem("Wait for the wallet and confirm the selected key transfers."));
    if ((apply || restore) && (dictation_.busy() || recordingMeeting()))
        return reply(problem("Finish recording before importing or returning recordings."));
    const auto stop = std::make_shared<std::atomic_bool>(false);
    importStop_ = stop;
    // Metadata inspection and previews are independent read-only tasks. Leave
    // recording shortcuts usable while previews scan a large folder.
    importing_ = apply || restore;
    setImportProgress({{"operation", command}});
    if (importing_)
        publish();
    auto* watcher = new QFutureWatcher<ImportReport>(this);
    auto progress = [this, watcher, command] {
        setImportProgress({{"operation", command},
                           {"done", watcher->progressValue()},
                           {"total", watcher->progressMaximum()},
                           {"stage", watcher->progressText()}});
    };
    connect(watcher, &QFutureWatcher<ImportReport>::progressValueChanged, this, progress);
    connect(watcher, &QFutureWatcher<ImportReport>::progressTextChanged, this, progress);
    auto finish = [this, reply](const QJsonObject& response) {
        importStop_.reset();
        setImportProgress({});
        if (importing_) {
            importing_ = false;
            pruneHistory();
            publish();
            server_.notify("history");
            if (!server_.hasWindow())
                notify(response["ok"].toBool()
                           ? response["data"].toObject()["cancelled"].toBool()
                                 ? "Kolboo transfer stopped. Completed items were kept."
                                 : "Kolboo transfer finished."
                           : response["error"].toString());
        }
        reply(response);
    };
    connect(watcher, &QFutureWatcher<ImportReport>::finished, this, [this, watcher, finish, apply, stop] {
        watcher->deleteLater();
        const auto result = watcher->result();
        if (!result.error.isEmpty())
            return finish(problem(result.error));
        if (apply && !result.patch.isEmpty() && !stop->load()) {
            if (const auto issue = configure(result.patch); !issue.isEmpty())
                return finish(problem("Saved history entries were kept. Check Settings. " + issue));
            server_.notify("settings", snapshot());
        }
        auto summary = result.summary;
        if (stop->load())
            summary["cancelled"] = true;
        if (!apply || result.transfers.isEmpty() || stop->load())
            return finish(ok(summary));
        // The window or an explicitly confirmed CLI import can approve this work, and only
        // after the selected endpoints are committed to local settings.
        if (walletBusy_)
            return finish(problem("Settings imported. The wallet is busy. Retry the selected keys."));
        walletBusy_ = true;
        setImportProgress({{"operation", "import.apply"}, {"stage", "Saving keys in the system wallet"}});
        auto* wallet = new QFutureWatcher<QJsonArray>(this);
        connect(wallet, &QFutureWatcher<QJsonArray>::finished, this,
                [this, wallet, finish, summary, stop]() mutable {
                    walletBusy_ = false;
                    wallet->deleteLater();
                    summary["keys"] = wallet->result();
                    if (stop->load())
                        summary["cancelled"] = true;
                    finish(ok(summary));
                });
        wallet->setFuture(QtConcurrent::run([keys = result.transfers, prefs = settings_.values(), stop] {
            return transferKolbooKeys(keys, prefs, [stop] { return stop->load(); });
        }));
    });
    watcher->setFuture(QtConcurrent::run([root = root_, settings = settings_.values(), options, token,
                                          apply, restore, stop](QPromise<ImportReport>& promise) {
        ImportTask task;
        task.cancelled = [stop] { return stop->load(); };
        QElapsedTimer time;
        QString last;
        task.progress = [&](int done, int total, const QString& stage) {
            if (stage == last && time.isValid() && time.elapsed() < 75 && done < total)
                return;
            last = stage;
            time.start();
            promise.setProgressRange(0, qMax(1, total));
            promise.setProgressValueAndText(done, stage);
        };
        if (restore) {
            ImportReport report;
            History history(root);
            if (!history.open())
                report.error = "Cannot open the local library.";
            else
                report.error =
                    KolbooStore(history).restore(report.summary, task.cancelled, task.progress);
            promise.addResult(std::move(report));
        } else
            promise.addResult(importKolboo(root, settings, options, apply, token, task));
    }));
}
} // namespace kol
