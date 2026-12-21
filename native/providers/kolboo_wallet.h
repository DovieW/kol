#pragma once
#include "core/kolboo_providers.h"
#include <functional>

namespace kol {
// Worker-only, after the local window's import confirmation. Returns provider
// identifiers and outcomes only. No API key ever returns to the window.
QJsonArray transferKolbooKeys(const QList<ProviderTransfer>& approved, const QJsonObject& settings,
                              const std::function<bool()>& cancelled);
} // namespace kol
