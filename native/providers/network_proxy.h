#pragma once
#include <QJsonObject>

namespace kol {
// Only connection settings, never credentials or changes to certificate trust.
QString validateNetworkProxy(const QJsonObject& config);
QString importNetworkProxy(const QJsonObject& source, QJsonObject& config, bool& skippedTrust);
void configureNetworkProxy(const QJsonObject& config);
} // namespace kol
