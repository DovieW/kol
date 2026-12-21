#include "shortcuts.h"

namespace kol {
QString shortcutLabel(const QString& action) {
    static const QMap<QString, QString> labels{{"toggle", "Start or stop dictation"},
                                               {"send", "Stop, paste and send"},
                                               {"hold", "Hold to dictate"},
                                               {"open", "Show Kol"},
                                               {"pasteLast", "Paste last text"}};
    return labels.value(action);
}
Bindings shortcutsFor(const QJsonObject& prefs) {
    Bindings out;
    for (const auto* key : {"toggle", "hold", "send", "open", "pasteLast"}) {
        if (QString::fromLatin1(key) == "pasteLast" && !prefs["paste"].toBool(true))
            continue;
        const auto value = prefs[key].toString();
        if (!value.isEmpty())
            out[key] = QKeySequence::fromString(value, QKeySequence::PortableText);
    }
    return out;
}
QString portalTrigger(const QKeySequence& sequence) {
    if (sequence.count() != 1)
        return {};
    const auto chord = sequence[0];
    QStringList result;
    if (chord.keyboardModifiers().testFlag(Qt::ControlModifier))
        result << "CTRL";
    if (chord.keyboardModifiers().testFlag(Qt::AltModifier))
        result << "ALT";
    if (chord.keyboardModifiers().testFlag(Qt::ShiftModifier))
        result << "SHIFT";
    if (chord.keyboardModifiers().testFlag(Qt::MetaModifier))
        result << "LOGO";
    const auto key = chord.key();
    if (key == Qt::Key_Space)
        result << "space";
    else if (key == Qt::Key_Return)
        result << "Return";
    else if (key == Qt::Key_Escape)
        result << "Escape";
    else if (key >= Qt::Key_A && key <= Qt::Key_Z)
        result << QChar(int(key)).toLower();
    else
        result << QKeySequence(key).toString(QKeySequence::PortableText);
    return result.join('+');
}
Shortcuts::Shortcuts(std::unique_ptr<ShortcutBackend> platform) : platform_(std::move(platform)) {
    // A passive X11 grab remains active until the action key is up. A
    // modifier can remain down longer, so allow a short grace period too.
    paste_.setInterval(15);
    connect(&paste_, &QTimer::timeout, this, [this] {
        if (platform_->modifiersDown()) {
            if (++releaseChecks_ >= 100) {
                paste_.stop();
                emit pasteTimedOut();
            }
            return;
        }
        paste_.stop();
        if (!editing_ && !down_.contains("pasteLast")) {
            emit pressed("pasteLast");
            emit released("pasteLast");
        }
    });
    escape_.setSingleShot(true);
    escape_.setInterval(600);
    escape_.setTimerType(Qt::PreciseTimer);
    connect(&escape_, &QTimer::timeout, this, [this] {
        if (recording_)
            emit pressed("cancel");
    });
    connect(platform_.get(), &ShortcutBackend::assignment, this,
            [this](const QJsonObject& actual, const QString& error) {
                assigned_ = actual;
                error_ = error;
                emit changed();
            });
    connect(platform_.get(), &ShortcutBackend::lost, this, &Shortcuts::reset);
    connect(platform_.get(), &ShortcutBackend::key, this, [this](const QString& action, bool down) {
        if (down)
            paste_.stop();
        if (action == "cancel") {
            if (!down)
                escape_.stop();
            else if (recording_ && !escape_.isActive())
                escape_.start();
            return;
        }
        // The portal can deliver activation before ShortcutsChanged. Only
        // filter by the actions we requested, not by the initial assignment.
        if (!desired_.contains(action))
            return;
        // Desktop shortcuts are consumed by the OS before QML sees a key.
        // Keep the binding alive (especially portal grants), but route it to
        // the editor and suppress repeats until the corresponding release.
        if (suppressed_.contains(action)) {
            if (!down)
                suppressed_.remove(action);
            return;
        }
        if (down && editing_) {
            suppressed_.insert(action);
            emit taken(action);
            return;
        }
        if (down) {
            if (down_.contains(action))
                return;
            down_.insert(action);
            if (action != "pasteLast")
                emit pressed(action);
        } else if (down_.remove(action)) {
            if (action == "pasteLast") {
                releaseChecks_ = 0;
                paste_.start();
            } else {
                emit released(action);
            }
        }
    });
}
void Shortcuts::reset() {
    paste_.stop();
    escape_.stop();
    const bool held = down_.contains("hold");
    down_.clear();
    suppressed_.clear();
    if (held)
        emit interrupted();
}
QString Shortcuts::check(const QJsonObject& preferences) const {
    const auto keys = shortcutsFor(preferences);
    for (auto it = keys.begin(); it != keys.end(); ++it) {
        if (it.value() != desired_.value(it.key()) && !platform_->supports(it.value()))
            return "That key is not supported on this system. Try a letter, digit or function key.";
    }
    return {};
}
QString Shortcuts::update(const QJsonObject& preferences) {
    const auto keys = shortcutsFor(preferences);
    if (bound_ && keys == desired_)
        return {};
    const bool changing = bound_;
    const auto previous = desired_;
    if (changing) {
        if (const auto issue = check(preferences); !issue.isEmpty())
            return issue;
    }
    reset();
    desired_ = keys;
    assigned_ = {};
    error_.clear();
    bound_ = true;
    platform_->bind(desired_);
    // Local backends report registration synchronously. Portal shortcuts
    // are assigned later by the desktop and keep their own saved grants.
    if (changing && !error_.isEmpty()) {
        for (auto it = keys.begin(); it != keys.end(); ++it) {
            if (it.value() != previous.value(it.key()) && !assigned_.contains(it.key())) {
                const auto reason = error_;
                desired_ = previous;
                platform_->bind(desired_);
                return reason;
            }
        }
    }
    return {};
}
void Shortcuts::recording(bool active) {
    if (active == recording_)
        return;
    recording_ = active;
    if (active)
        editing_ = false;
    escape_.stop();
    platform_->armEscape(active);
}
void Shortcuts::setEditing(bool enabled) {
    editing_ = enabled && !recording_;
    if (editing_)
        paste_.stop();
}
void Shortcuts::configure() {
    platform_->configure();
}
QJsonObject Shortcuts::status() const {
    return {{"backend", platform_->name()}, {"assigned", assigned_}, {"error", error_}};
}
} // namespace kol
