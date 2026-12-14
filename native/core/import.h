#pragma once
#include <QJsonObject>

namespace kol {
// All source access is read-only. The caller owns preference persistence so the
// running desktop can re-register shortcuts using its normal settings path.
struct ImportReport {
    QJsonObject summary;
    QJsonObject patch;
    QString error;
};
QString kolbooFolder();
ImportReport importKolboo(const QString& root, const QJsonObject& preferences, const QJsonObject& options,
                          bool apply = false, const QString& previewToken = {});
} // namespace kol
