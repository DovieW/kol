#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

namespace kol {
struct Resolution {
    QJsonObject values;
    QJsonObject sources;
    QString app;
    QString error;
    bool enter = false;
};
QStringList cleanupKeys();
QStringList overlayKeys();
QStringList profileKeys();
QJsonArray builtInOverlays();
QJsonObject subset(const QJsonObject& values, const QStringList& keys);
Resolution resolveSettings(const QJsonObject& settings, const QStringList& appIds = {});
QString validateValues(const QJsonObject& settings);
QString validateProfiles(const QJsonObject& settings);
// Translate one settings-window edit into an atomic patch of global settings,
// the selected profile and any explicitly edited named presets.
QString editSettings(const QJsonObject& settings, QJsonObject& patch);
} // namespace kol
