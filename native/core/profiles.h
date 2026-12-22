#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

namespace kol {
struct Resolution {
    QJsonObject values;
    QJsonObject sources;
    QString app;
    QString error;
    bool enter = false;
    bool site = false;
    bool explicitScreen = false;
};
struct Destination {
    QStringList apps;
    QByteArray window;
    bool browser = false;
    QJsonObject context;
    QString app() const { return apps.isEmpty() ? QString{} : apps.last(); }
    bool operator==(const Destination&) const = default;
};
QStringList cleanupKeys();
QStringList overlayKeys();
QStringList loadingKeys();
QJsonObject loadingValues(const QJsonObject& values);
QStringList profileKeys();
QJsonArray builtInOverlays();
QJsonObject subset(const QJsonObject& values, const QStringList& keys);
Resolution resolveSettings(const QJsonObject& settings, const QStringList& appIds = {});
Resolution resolveDestination(const QJsonObject& settings, const Destination& target);
QString sitePattern(const QString& input);
// Keyboard access is shared by all jobs. Each recording still snapshots its
// own destination, including when two queued jobs have different rules.
bool needsPasteAccess(const QJsonObject& effective);
void selectDelivery(QJsonObject& recording, const QString& pasteMode);
QString validateValues(const QJsonObject& settings);
// Local to one validation pass. Presets and rules generally share their
// provider and vocabulary arrays, even when other settings differ.
class SettingsValidation {
  public:
    QString check(const QJsonObject& values);
    QString profiles(const QJsonObject& settings);

  private:
    QJsonObject previous_;
    QHash<QString, QJsonObject> providers_;
};
// Translate one settings-window edit into an atomic patch of global settings,
// the selected profile and any explicitly edited named presets.
QString editSettings(const QJsonObject& settings, QJsonObject& patch);
} // namespace kol
