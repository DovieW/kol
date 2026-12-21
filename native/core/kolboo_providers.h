#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>

namespace kol {
// An approved pairing is rebuilt from the local Kolboo metadata on Apply.
// Credential values are never part of a preview, patch, summary or progress event.
struct ProviderTransfer {
    QString legacy, id, base;
    bool replace = false;
};
struct KolbooProviders {
    struct Provider {
        QJsonObject view, config;
    };
    QList<Provider> rows;
    QHash<QString, QString> aliases;
    explicit KolbooProviders(const QJsonObject& old, const QJsonObject& current);
    QJsonArray choices() const;
    QString apply(const QJsonObject& options, bool local, QJsonObject& next, QJsonObject& summary,
                  QList<ProviderTransfer>& transfers) const;
    QString resolve(const QString& legacy, const QJsonObject& settings) const;
};
bool kolbooBuiltin(const QString& id);
bool kolbooCustom(const QString& id);
} // namespace kol
