#include "shortcuts.h"

namespace kol {
namespace {
const QStringList idleActions{"start", "quick", "hold", "pasteLast"};
const QStringList recordingActions{"stop", "send", "ruleStop", "cancel"};
// The portal persists IDs. Keep the original IDs for a 3.x toggle, send, hold,
// open or paste-last shortcut, and register a shared chord only once.
QStringList route(const QString& id) {
    const auto parts = id.section('_', 0, 0).split('-');
    if (parts.size() == 2)
        return parts;
    const auto action = parts.first() == "discard" ? QStringLiteral("cancel") : parts.first();
    if (action == "open")
        return {action, action};
    if (action == "toggle")
        return {"start", "stop"};
    if (idleActions.contains(action))
        return {action, {}};
    return {{}, action};
}
QString canonical(const QString& text) {
    return QKeySequence::fromString(text, QKeySequence::PortableText)
        .toString(QKeySequence::PortableText);
}
} // namespace
QString shortcutLabel(const QString& id) {
    static const QMap<QString, QString> labels{
        {"start", "Start dictation"},  {"stop", "Stop dictation"},      {"send", "Stop, paste and send"},
        {"ruleStop", "Stop using rules"}, {"quick", "Quick transcribe"}, {"cancel", "Cancel recording"},  {"hold", "Hold to dictate"},
        {"open", "Show Kol"},          {"pasteLast", "Paste last text"}};
    const auto actions = route(id);
    if (actions.first() == "start" && actions.last() == "stop")
        return "Start or stop dictation";
    QStringList names;
    for (const auto& action : actions)
        if (labels.contains(action) && !names.contains(labels[action]))
            names.append(labels[action]);
    return names.join(" / ");
}
QJsonObject shortcutActions(const QJsonObject& prefs) {
    const auto configured = prefs["shortcutBindings"].toObject();
    if (!configured.isEmpty())
        return configured;
    QJsonObject result;
    for (const auto& action : idleActions + recordingActions + QStringList{"open"}) {
        const auto value = prefs[action == "start" || action == "stop" ? "toggle" : action].toString();
        result[action] = value.isEmpty() ? QJsonArray{} : QJsonArray{value};
    }
    return result;
}
QString validateShortcuts(const QJsonObject& prefs) {
    const auto actions = shortcutActions(prefs);
    QSet<QString> idle, recording;
    for (auto it = actions.begin(); it != actions.end(); ++it) {
        const auto keys = it.value().toArray();
        const bool anytime = it.key() == "open";
        const bool start = anytime || idleActions.contains(it.key());
        const bool stop = anytime || recordingActions.contains(it.key());
        if ((!start && !stop) || !it.value().isArray() || keys.size() > 8)
            return "Choose up to eight shortcuts per action.";
        for (const auto& key : keys) {
            const auto value = key.toString();
            const auto sequence = QKeySequence::fromString(value, QKeySequence::PortableText);
            const auto text = canonical(value);
            if (value.size() > 80 || sequence.count() != 1 || text.isEmpty() ||
                sequence[0].key() == Qt::Key_unknown ||
                (sequence[0].keyboardModifiers() == Qt::NoModifier &&
                 !(it.key() == "cancel" && sequence[0].key() == Qt::Key_Escape) &&
                 (sequence[0].key() < Qt::Key_F1 || sequence[0].key() > Qt::Key_F35)))
                return "Use a function key or a key with a modifier. Plain Escape is only for Cancel dictation.";
            if ((start && idle.contains(text)) || (stop && recording.contains(text)))
                return QStringLiteral(
                           "%1 is already used %2. Choose another shortcut or move the existing one.")
                    .arg(text, start && idle.contains(text) ? "while idle" : "while recording");
            if (start)
                idle.insert(text);
            if (stop)
                recording.insert(text);
        }
    }
    return {};
}
Bindings shortcutsFor(const QJsonObject& prefs) {
    const auto configured = shortcutActions(prefs);
    // Stable order matters when the desktop assigns its own accelerators.
    QStringList order;
    QMap<QString, QString> idle, recording;
    for (const auto& action : idleActions + recordingActions + QStringList{"open"}) {
        if (action == "pasteLast" && !prefs["paste"].toBool(true))
            continue;
        for (const auto& value : configured[action].toArray()) {
            const auto combo = canonical(value.toString());
            // Plain Escape is grabbed only while recording, never across the desktop.
            if (combo == "Esc")
                continue;
            if (!order.contains(combo))
                order.append(combo);
            (recordingActions.contains(action) ? recording : idle)[combo] = action;
        }
    }
    Bindings out;
    for (const auto& combo : order) {
        auto before = idle.value(combo), after = recording.value(combo);
        auto id = before.isEmpty() ? after : before;
        if (!before.isEmpty() && !after.isEmpty())
            id = before == "start" && after == "stop" ? "toggle" : before + "-" + after;
        if (id == "cancel")
            id = "discard";
        const auto sequence = QKeySequence::fromString(combo, QKeySequence::PortableText);
        if (out.contains(id))
            id += "_" + QString::number(sequence[0].toCombined(), 16);
        out[id] = sequence;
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
    else if (key == Qt::Key_PageUp)
        result << "Page_Up";
    else if (key == Qt::Key_PageDown)
        result << "Page_Down";
    else if (key == Qt::Key_Backspace)
        result << "BackSpace";
    else if (key == Qt::Key_Delete)
        result << "Delete";
    else if (key == Qt::Key_Insert)
        result << "Insert";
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
        if (!editing_ && !down_.values().contains("pasteLast")) {
            emit pressed("pasteLast", pasteBinding_);
            emit released("pasteLast", pasteBinding_);
        }
    });
    escape_.setSingleShot(true);
    escape_.setInterval(600);
    escape_.setTimerType(Qt::PreciseTimer);
    connect(&escape_, &QTimer::timeout, this, [this] {
        if (escapeArmed_)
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
            if (tapEscape_) {
                if (down && escapeArmed_)
                    emit pressed("cancel");
            } else if (!down)
                escape_.stop();
            else if (escapeArmed_ && !escape_.isActive())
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
            // Store the action as of key-down. A hold can start recording
            // synchronously and its release still belongs to the same action.
            const auto actions = route(action);
            auto command = actions.at(recording_ ? 1 : 0);
            if (command == "start" && actions.last() == "ruleStop")
                command = "ruleStart";
            down_.insert(action, command);
            if (!command.isEmpty() && command != "pasteLast")
                emit pressed(command, desired_.value(action).toString(QKeySequence::PortableText));
        } else if (down_.contains(action)) {
            const auto command = down_.take(action);
            if (command == "pasteLast") {
                pasteBinding_ = desired_.value(action).toString(QKeySequence::PortableText);
                releaseChecks_ = 0;
                paste_.start();
            } else if (!command.isEmpty()) {
                emit released(command, desired_.value(action).toString(QKeySequence::PortableText));
            }
        }
    });
}
void Shortcuts::reset() {
    paste_.stop();
    escape_.stop();
    const bool held = down_.values().contains("hold");
    down_.clear();
    suppressed_.clear();
    if (held)
        emit interrupted();
}
QString Shortcuts::check(const QJsonObject& preferences) const {
    if (const auto issue = validateShortcuts(preferences); !issue.isEmpty())
        return issue;
    const auto keys = shortcutsFor(preferences);
    for (auto it = keys.begin(); it != keys.end(); ++it) {
        if (it.value() != desired_.value(it.key()) && !platform_->supports(it.value()))
            return "That key is not supported on this system. Try a letter, digit or function key.";
    }
    return {};
}
QString Shortcuts::update(const QJsonObject& preferences) {
    if (const auto issue = validateShortcuts(preferences); !issue.isEmpty())
        return issue;
    const auto keys = shortcutsFor(preferences);
    const bool tapEscape = shortcutActions(preferences)["cancel"].toArray().contains("Esc");
    if (bound_ && keys == desired_) {
        tapEscape_ = tapEscape;
        return {};
    }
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
    tapEscape_ = tapEscape;
    return {};
}
void Shortcuts::recording(bool active, bool allowEscape) {
    // A screenshot picker temporarily owns Escape. F3 and any other shared
    // chords must still use their recording action during that interval.
    recording_ = active;
    if (active)
        editing_ = false;
    const bool arm = active && allowEscape;
    if (arm == escapeArmed_)
        return;
    escapeArmed_ = arm;
    escape_.stop();
    platform_->armEscape(arm);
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
    QJsonObject requested;
    for (auto it = desired_.cbegin(); it != desired_.cend(); ++it)
        requested[it.key()] = it.value().toString(QKeySequence::PortableText);
    return {{"backend", platform_->name()},
            {"assigned", assigned_},
            {"requested", requested},
            {"error", error_}};
}
} // namespace kol
