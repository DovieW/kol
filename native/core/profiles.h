#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

namespace kol {
struct Resolution {
    QJsonObject values;
    QJsonObject sources;
    QJsonObject references; // Stable identifiers for support output, independent of private labels.
    QJsonArray ruleOrder;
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
// Queued clips retain their original rule scope even after another capture begins.
class EnterRules {
  public:
    void begin(const Destination& target, const Resolution& route, bool usingRules, qint64 now);
    bool takeExpiryNotice();
    bool enabled() const { return enabled_; }
    bool usingRules() const { return rules_; }
    void toggle(qint64 now) {
        enabled_ = !rules_ || !enabled_;
        rules_ = true;
        // Commit the click even if this recording is cancelled.
        remember(now);
    }
    void selectRules() { rules_ = true; }
    void reverseOnce() {
        enabled_ = !enabled_;
        // Stop normally refreshes the remembered override. A one-shot stop
        // must neither replace it nor extend its expiry.
        rules_ = false;
    }
    void remember(qint64 now);
    void stopped(const QString& id, qint64 now) {
        remember(now);
        pending_.insert(id, current_);
    }
    void loadingClick(const QString& id, bool enabled, qint64 now) {
        remember(pending_.value(id), enabled, now);
    }
    void ended(const QString& id) { pending_.remove(id); }
    void clear() { overrides_.clear(); pending_.clear(); current_ = {}; }
  private:
    struct Override { bool enabled; qint64 until; };
    QHash<QString, Override> overrides_;
    struct Context {
        QString scope;
        int seconds = 0;
        bool baseline = false;
    };
    void remember(const Context& context, bool enabled, qint64 now);
    Context current_;
    QHash<QString, Context> pending_;
    bool rules_ = false, enabled_ = false, expired_ = false;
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
