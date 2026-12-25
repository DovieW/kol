#pragma once
#include <QJsonObject>

namespace kol {
struct Credential {
    QByteArray key;
    QString endpoint;
    QString error;
    bool environment = false;
    bool ready() const { return error.isEmpty() && !key.isEmpty(); }
    QJsonObject status() const;
};
QString environmentKey(const QString& provider);
// The pending slot is wallet-only and cannot be selected as a provider.
QString stagedWorkKeyId(const QJsonObject& pending);
// Blocking calls: use from a worker, never the window or capture thread.
Credential readCredential(const QString& provider, bool allowEnvironment = true);
QString saveCredential(const QString& provider, const QByteArray& key, const QString& endpoint = {});
QString removeCredential(const QString& provider);
QByteArray loadPasteGrant();
bool savePasteGrant(QByteArray value);
} // namespace kol
