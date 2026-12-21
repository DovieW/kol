#pragma once
#include <QJsonObject>
namespace kol {
bool chromiumApp(const QString& name);
QJsonObject siteContext(const QString& root);
int browserHost();
QString installBrowser();
QString exportExtension(QString downloads = {});
bool extensionMismatch();
} // namespace kol
