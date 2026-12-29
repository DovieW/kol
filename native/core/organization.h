#pragma once

#include <QJsonObject>
#include <functional>

namespace kol {
// One optional work provider. Its wallet identity is scoped to the trusted
// configuration URL and never aliases a personal provider at the same gateway.
QString organizationUrl(QString address);
QString workProviderId(const QString& url);
bool isWorkProvider(const QString& id);
QJsonObject workProvider(const QJsonObject& settings);
QString validateWorkProvider(const QJsonObject& row);
QJsonObject managedFeatures(const QJsonObject& settings);
void enforceFeatures(QJsonObject& settings);
bool validWorkEdit(const QJsonObject& settings, const QJsonObject& edits);

using OrganizationReply = std::function<void(QString error, QJsonObject document, QByteArray gatewayKey)>;
void fetchOrganization(QObject* owner, const QString& url, OrganizationReply done);

// Build a patch against the latest local settings, never the snapshot at fetch time.
// Only initial CLI enrollment selects the work provider automatically.
QString organizationPatch(const QJsonObject& settings, const QString& url, const QJsonObject& document,
                          bool selectNew, QJsonObject& patch, bool managedKey = false);
QJsonObject workDefaults(const QJsonObject& row);
void rememberWorkChoices(const QJsonObject& settings, QJsonObject& edits);
} // namespace kol
