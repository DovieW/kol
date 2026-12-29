#pragma once

#include <QJsonObject>

namespace kol {
// Only administrator-controlled locations are consulted. There is no API key
// in installation metadata and no path to an updater supplied by the client.
struct Deployment {
    QString configUrl;
    bool externalUpdates = false;
    static Deployment current();
    QString apply(QJsonObject& values, bool loading) const;
};
}
