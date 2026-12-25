#pragma once

#include <QString>
#include <functional>

class QObject;
namespace kol {
bool macUpdatesAvailable();
void startMacRollback(const QString& root, QObject* parent, std::function<bool()> idle,
                      std::function<void(bool)> completed);
void checkMacUpdate(const QString& root, const QString& channel, QObject* parent,
                    std::function<bool()> idle, std::function<void(QString, QString)> completed);
} // namespace kol
