#pragma once
#include <QJsonObject>
#include <QMap>
#include <QStringList>
#include <optional>

namespace kol {
class Settings;
struct Operation {
    QString route;
    QString fields;
    QString effects;
    QString summary;
    QJsonObject describe() const;
};
const QMap<QString, Operation>& operations();
QJsonObject controlSchema();
QString validateControl(const QString& name, const QJsonObject& options);
std::optional<QJsonObject> runControl(QStringList args, const QString& root);
QJsonObject readStats(const QString& root, const QJsonObject& prefs, const QJsonObject& options);
QJsonObject readLibrary(const QString& root, const QJsonObject& prefs, const QJsonObject& options);
QJsonObject localControl(const QString& name, const QJsonObject& options, const QString& root,
                         Settings& settings);
} // namespace kol
