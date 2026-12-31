#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QSet>
#include <QTimer>
#include <memory>

namespace kol {
using Bindings = QMap<QString, QKeySequence>;
// Qt portable text has no way to represent the side of a modifier.
QString modifierSide(const QKeySequence& sequence);
QString shortcutLabel(const QString& action);
QJsonObject shortcutActions(const QJsonObject& preferences);
constexpr int maxShortcutHoldMs = 60000;
QJsonObject boundHoldTimes(const QJsonObject& preferences);
QString validateShortcuts(const QJsonObject& preferences);
Bindings shortcutsFor(const QJsonObject& preferences);
QString portalTrigger(const QKeySequence& sequence);
// Static key mapping only. A preview must never register or grab shortcuts.
bool platformShortcutSupported(const QKeySequence& sequence);
class ShortcutBackend : public QObject {
    Q_OBJECT
  public:
    virtual void bind(const Bindings& keys) = 0;
    virtual bool supports(const QKeySequence&) const { return true; }
    virtual bool modifiersDown() const { return false; }
    virtual bool keyboardGrabbed() const { return false; }
    // Backends that poll for key-up can double-check at the deadline.
    virtual bool stillHeld(const QKeySequence&) const { return true; }
    virtual void armEscape(bool) {}
    virtual void configure() {}
    virtual QString name() const = 0;
  signals:
    void assignment(const QJsonObject& assigned, const QString& error);
    void key(const QString& action, bool down);
    void lost();
};
std::unique_ptr<ShortcutBackend> platformShortcuts();
class Shortcuts final : public QObject {
    Q_OBJECT
  public:
    explicit Shortcuts(std::unique_ptr<ShortcutBackend> platform = platformShortcuts());
    QString update(const QJsonObject& preferences);
    QString check(const QJsonObject& preferences) const;
    void loadingEnter(const QString& job);
    void recording(bool active, bool allowEscape = true);
    void setEditing(bool enabled);
    bool keyboardGrabbed() const { return platform_->keyboardGrabbed(); }
    void configure();
    QJsonObject status() const;
  signals:
    void changed();
    void pressed(const QString& action, const QString& binding = {});
    void released(const QString& action, const QString& binding = {});
    void interrupted();
    void pasteTimedOut();
    void taken(const QString& action);

  private:
    void reset();
    void cancelPending(const QString& action);
    void cancelPending();
    void activate(const QString& action, const QString& command, const QString& combo);
    std::unique_ptr<ShortcutBackend> platform_;
    Bindings desired_;
    QJsonObject assigned_;
    QString error_;
    QJsonObject holdMs_;
    QMap<QString, QTimer*> pending_;
    QString escapeAction_;
    bool allowEscape_ = true;
    QString loadingJob_;
    bool bound_ = false, recording_ = false, editing_ = false, escapeArmed_ = false;
    QMap<QString, QString> down_;
    QSet<QString> suppressed_;
    QTimer paste_;
    QString pasteBinding_;
    int releaseChecks_ = 0;
};
} // namespace kol
