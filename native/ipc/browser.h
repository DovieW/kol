#pragma once
#include <QJsonObject>
#include <functional>
class QObject;
namespace kol {
bool chromiumApp(const QString& name);
QJsonObject siteContext(const QString& root);
int browserHost();
QString installBrowser();
QString exportExtension(QString downloads = {});
bool extensionMismatch();
void addSiteRule(const QString& root, QObject* owner, const QJsonObject& rule, std::function<void(QJsonObject)> reply);
void checkBrowser(const QString& root, QObject* owner, std::function<void(QJsonObject)> reply);
} // namespace kol
