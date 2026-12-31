#include "shortcuts.h"

namespace kol {
namespace {
const QStringList idleActions{"start", "quick", "hold", "pasteLast"};
const QStringList recordingActions{"stop", "send", "ruleStop", "reverseRule", "toggleEnter", "cancel"};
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
// The side marker is internal. Persist readable names, never Qt's encoded flags.
const QMap<QString, QKeySequence> sideKeys = [] {
    QMap<QString, QKeySequence> keys;
    const QMap<QString, Qt::Key> modifiers{{"Ctrl", Qt::Key_Control}, {"Alt", Qt::Key_Alt},
                                          {"Shift", Qt::Key_Shift}, {"Win", Qt::Key_Meta}};
    for (auto it = modifiers.begin(); it != modifiers.end(); ++it) {
        keys["Left " + it.key()] = QKeySequence(QKeyCombination(it.value()));
        keys["Right " + it.key()] = QKeySequence(QKeyCombination(Qt::GroupSwitchModifier, it.value()));
    }
    return keys;
}();
QKeySequence parseShortcut(const QString& value) {
    if (sideKeys.contains(value))
        return sideKeys.value(value);
    return QKeySequence::fromString(value, QKeySequence::PortableText);
}
QString portable(const QKeySequence& sequence) {
    const auto side = modifierSide(sequence);
    return side.isEmpty() ? sequence.toString(QKeySequence::PortableText) : side;
}
} // namespace
QString modifierSide(const QKeySequence& sequence) {
    return sideKeys.key(sequence);
}
QString shortcutLabel(const QString& id) {
    static const QMap<QString, QString> labels{
        {"start", "Start dictation"},  {"stop", "Stop dictation"},      {"send", "Stop, paste and send"},
        {"ruleStop", "Stop using rules"}, {"reverseRule", "Stop and reverse rule"},
        {"toggleEnter", "Reverse rule"},
         {"quick", "Quick transcribe"}, {"cancel", "Cancel recording"},  {"hold", "Hold to dictate"},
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
QJsonObject boundHoldTimes(const QJsonObject& prefs) {
    const auto durations = prefs["shortcutHoldMs"].toObject();
    QJsonObject result;
    for (const auto& keys : shortcutActions(prefs)) {
        for (const auto& key : keys.toArray()) {
            const auto combo = portable(parseShortcut(key.toString()));
            if (durations.contains(combo))
                result[combo] = durations[combo];
        }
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
            const auto sequence = parseShortcut(value);
            const auto text = portable(sequence);
#ifdef Q_OS_WIN
            if (sideKeys.contains(text) && value != text)
                return "Choose the left or right modifier key.";
            const bool standalone = sideKeys.contains(value) ||
                (sequence.count() == 1 && sequence[0].key() != Qt::Key_Escape &&
                 platformShortcutSupported(sequence));
#else
            const bool standalone = false;
            if (sideKeys.contains(value))
                return "Left and right modifier shortcuts require Windows.";
#endif
            if (value.size() > 80 || sequence.count() != 1 || text.isEmpty() ||
                sequence[0].key() == Qt::Key_unknown ||
                (!standalone && sequence[0].keyboardModifiers() == Qt::NoModifier &&
                 !(recordingActions.contains(it.key()) && sequence[0].key() == Qt::Key_Escape) &&
                 (sequence[0].key() < Qt::Key_F1 || sequence[0].key() > Qt::Key_F35)))
                return "Use a function key or a key with a modifier. Plain Escape is only available while recording.";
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
    if (prefs.contains("shortcutHoldMs") && !prefs["shortcutHoldMs"].isObject())
        return "Specify shortcut hold times by key combination.";
    const auto durations = prefs["shortcutHoldMs"].toObject();
    for (auto it = durations.begin(); it != durations.end(); ++it) {
        if (!idle.contains(it.key()) && !recording.contains(it.key()))
            return "Set a hold time only for an assigned shortcut.";
        const int ms = it.value().toInt(-1);
        if (ms < 0 || ms > maxShortcutHoldMs)
            return "Enter a whole number from 0 to 60000 milliseconds.";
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
            const auto combo = portable(parseShortcut(value.toString()));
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
        const auto sequence = parseShortcut(combo);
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
        // The portal can deliver activation before ShortcutsChanged. Only
        // filter by the actions we requested, not by the initial assignment.
        const bool escape = action == "escape";
        if (escape ? !escapeArmed_ : !desired_.contains(action))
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
        const auto sequence = escape ? QKeySequence(Qt::Key_Escape) : desired_.value(action);
        const auto combo = portable(sequence);
        if (down) {
            if (down_.contains(action) || pending_.contains(action))
                return;
            // Store the action as of key-down. A hold can start recording
            // synchronously and its release still belongs to the same action.
            const auto actions = route(escape ? escapeAction_ : action);
            const bool loadingToggle = !loadingJob_.isEmpty() && actions.last() == "toggleEnter";
            auto command = actions.at(recording_ || loadingToggle ? 1 : 0);
            if (command == "start" && (actions.last() == "ruleStop" || actions.last() == "reverseRule"))
                command = "ruleStart";
            const int delay = holdMs_.value(combo).toInt();
            if (!delay || command.isEmpty()) {
                activate(action, command, combo);
                return;
            }
            auto* timer = new QTimer(this);
            timer->setSingleShot(true);
            timer->setTimerType(Qt::PreciseTimer);
            pending_.insert(action, timer);
            connect(timer, &QTimer::timeout, this, [this, action, command, combo, sequence] {
                cancelPending(action);
                if (platform_->stillHeld(sequence))
                    activate(action, command, combo);
                else
                    suppressed_.insert(action);
            });
            timer->start(delay);
        } else if (pending_.contains(action)) {
            cancelPending(action);
        } else if (down_.contains(action)) {
            const auto command = down_.take(action);
            if (command == "pasteLast") {
                pasteBinding_ = combo;
                releaseChecks_ = 0;
                paste_.start();
            } else if (!command.isEmpty()) {
                emit released(command, combo);
            }
        }
    });
}
void Shortcuts::activate(const QString& action, const QString& command, const QString& combo) {
    down_.insert(action, command);
    if (!command.isEmpty() && command != "pasteLast")
        emit pressed(command, combo);
}
void Shortcuts::cancelPending(const QString& action) {
    if (auto* timer = pending_.take(action)) {
        timer->stop();
        timer->deleteLater();
    }
}
void Shortcuts::cancelPending() {
    paste_.stop();
    for (const auto& action : pending_.keys()) {
        cancelPending(action);
        suppressed_.insert(action);
    }
}
void Shortcuts::reset() {
    cancelPending();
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
    // Only the scope of plain Escape is special. The binding controls the
    // recording action and the same timer handles it as any other key.
    const auto actions = shortcutActions(preferences);
    QString escape;
    for (const auto& action : recordingActions) {
        for (const auto& key : actions[action].toArray())
            if (parseShortcut(key.toString()) == QKeySequence(Qt::Key_Escape))
                escape = action;
    }
    const auto durations = preferences["shortcutHoldMs"].toObject();
    const auto applyTiming = [&] {
        if (durations != holdMs_ || escape != escapeAction_)
            cancelPending();
        holdMs_ = durations;
        escapeAction_ = escape;
        recording(recording_, allowEscape_);
    };
    if (bound_ && keys == desired_) {
        applyTiming();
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
    escapeArmed_ = false; // Rebinding clears the temporary recording-only grab too.
    platform_->bind(desired_);
    // Local backends report registration synchronously. Portal shortcuts
    // are assigned later by the desktop and keep their own saved grants.
    if (changing && !error_.isEmpty()) {
        for (auto it = keys.begin(); it != keys.end(); ++it) {
            if (it.value() != previous.value(it.key()) && !assigned_.contains(it.key())) {
                const auto reason = error_;
                desired_ = previous;
                platform_->bind(desired_);
                recording(recording_, allowEscape_);
                return reason;
            }
        }
    }
    applyTiming();
    return {};
}
void Shortcuts::loadingEnter(const QString& job) {
    if (loadingJob_ == job)
        return;
    for (const auto& action : pending_.keys())
        if (route(action).last() == "toggleEnter")
            cancelPending(action);
    loadingJob_ = job;
}
void Shortcuts::recording(bool active, bool allowEscape) {
    // A screenshot picker temporarily owns Escape. F3 and any other shared
    // chords must still use their recording action during that interval.
    if (active != recording_)
        cancelPending();
    recording_ = active;
    allowEscape_ = allowEscape;
    if (active)
        editing_ = false;
    const bool arm = active && allowEscape && !escapeAction_.isEmpty();
    if (arm == escapeArmed_)
        return;
    escapeArmed_ = arm;
    cancelPending("escape");
    down_.remove("escape");
    suppressed_.remove("escape");
    platform_->armEscape(arm);
}
void Shortcuts::setEditing(bool enabled) {
    editing_ = enabled && !recording_;
    if (editing_)
        cancelPending();
}
void Shortcuts::configure() {
    platform_->configure();
}
QJsonObject Shortcuts::status() const {
    QJsonObject requested;
    for (auto it = desired_.cbegin(); it != desired_.cend(); ++it)
        requested[it.key()] = portable(it.value());
    return {{"backend", platform_->name()},
            {"assigned", assigned_},
            {"requested", requested},
            {"error", error_}};
}
} // namespace kol
