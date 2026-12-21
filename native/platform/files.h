#pragma once
#include <QString>

namespace kol {
// Only call this with an application-owned local file path.
bool revealFile(const QString& path);
} // namespace kol
