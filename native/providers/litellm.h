#pragma once

#include <QJsonObject>

class QNetworkRequest;

namespace kol {
// The automatic identity is resolved on this machine, never serialized into
// settings or the recording database. Organization error reports can
// include the current account as a support label.
QString liteLLMAccountId(const QString& name);
QString liteLLMUsername();
QString diagnosticReporter(const QJsonObject& config);
QString validateLiteLLM(const QJsonObject& config);
QString applyLiteLLM(QNetworkRequest& request, const QJsonObject& config);
} // namespace kol
