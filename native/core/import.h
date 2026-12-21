#pragma once
#include <QJsonObject>
#include <functional>

namespace kol {
struct ImportTask {
    std::function<bool()> cancelled;
    std::function<void(int, int, QString)> progress;
    bool stopped() const { return cancelled && cancelled(); }
    void status(int done, int total, const QString& stage) const {
        if (progress)
            progress(done, total, stage);
    }
};
struct ImportReport {
    QJsonObject summary;
    QJsonObject patch;
    QString error;
};
QString kolbooFolder();
ImportReport importKolboo(const QString& root, const QJsonObject& preferences, const QJsonObject& options,
                          bool apply = false, const QString& previewToken = {},
                          const ImportTask& task = {});
} // namespace kol
