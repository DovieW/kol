#pragma once
#include <QJsonObject>

namespace kol {
// The enrollment can be pending before there is a usable speech provider.
QJsonObject managedProvider(const QJsonObject& prefs);
bool sharingStats(const QString& root, const QJsonObject& provider);
QString reportingID(const QString& root, const QJsonObject& provider);
QString setSharing(const QString& root, const QJsonObject& provider, bool enabled);
QString managementUrl(const QJsonObject& provider, const QString& path);
void saveReportResult(const QString& root, const QString& provider, const QString& kind,
                      const QString& state, int httpStatus, bool manual = false);
QJsonValue lastReportResult(const QString& root, const QString& provider, const QString& kind);
bool validPolicy(const QJsonObject& policy);
bool belowVersion(const QString& version, const QString& target);
QJsonObject releaseSource(const QString& root, bool content);
QString saveReleaseSource(const QString& root, const QString& value, bool reset);
QJsonObject releaseStatus(const QString& root, const QJsonObject& prefs);
void savePolicy(const QString& root, const QString& provider, const QJsonObject& policy);
void initializeUpdates(const QString& root);
} // namespace kol
