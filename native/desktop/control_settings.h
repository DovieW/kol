#pragma once
#include <QJsonObject>
#include <functional>

namespace kol {
class Settings;
using CommitSettings = std::function<QString(const QJsonObject&)>;
QJsonObject settingsSchema();
QJsonObject settingsCommand(const Settings& settings, const QString& action, const QJsonObject& options,
                            const CommitSettings& commit, bool live);
} // namespace kol
