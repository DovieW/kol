#pragma once

#include <QString>
#include <functional>

class QObject;
namespace kol {
bool macUpdatesAvailable();
bool startMacRollback(const QString& root);
void checkMacUpdate(const QString& root, const QString& channel, QObject* parent,
                    std::function<bool()> idle, std::function<void(QString, QString)> completed);
} // namespace kol
