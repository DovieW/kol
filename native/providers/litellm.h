#pragma once

#include <QJsonObject>

class QNetworkRequest;

namespace kol {
// The automatic identity is resolved on this machine, never serialized into
// settings, the recording database or a request body.
QString liteLLMAccountId(const QString& name);
QString liteLLMUsername();
QString validateLiteLLM(const QJsonObject& config);
QString applyLiteLLM(QNetworkRequest& request, const QJsonObject& config);
} // namespace kol
