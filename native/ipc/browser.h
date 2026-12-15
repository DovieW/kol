#pragma once
#include <QJsonObject>
namespace kol {
bool chromiumApp(const QString& name);
QJsonObject siteContext(const QString& root);
int browserHost();
QString installBrowser();
QString exportExtension();
bool extensionMismatch();
} // namespace kol
