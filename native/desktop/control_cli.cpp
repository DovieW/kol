#include "control.h"
#include "control_settings.h"
#include "core/settings.h"
#include "ipc/channel.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QMap>

namespace kol {
namespace {
QString camel(const QString& field) {
    const auto parts = field.split('-');
    QString key = parts.value(0);
    for (const auto& word : parts.mid(1))
        key += word.left(1).toUpper() + word.mid(1);
    return key;
}
QJsonValue parse(const QString& text, const QString& type) {
    if (type == "string")
        return text;
    if (type == "bool" && (text == "true" || text == "false"))
        return text == "true";
    if (type == "int") {
        bool ok = false;
        const auto number = text.toLongLong(&ok);
        if (ok)
            return number;
    }
    if (type == "object" || type == "array") {
        const auto json = QJsonDocument::fromJson(text.toUtf8());
        if (json.isObject())
            return json.object();
        if (json.isArray())
            return json.array();
    }
    return QJsonValue::Null;
}
} // namespace

std::optional<QJsonObject> runControl(QStringList args, const QString& root) {
    const bool json = args.contains("--json");
    if (args.value(0) == "--json")
        args.removeFirst();
    if (args.value(1) == "--json")
        args.removeAt(1);
    const auto group = args.value(0);
    QString op = args.value(1);
    if (group == "settings" && op.isEmpty())
        return {};
    if (group == "doctor" && op.isEmpty() && json)
        op = "status";
    if (group == "stats" && (op.isEmpty() || (op.startsWith("--") && op != "--help"))) {
        op = "report";
        args.insert(1, op);
    }
    const auto& table = operations();
    const auto name = group == "agent" ? op : group + "." + camel(op);
    if (group == "agent" && (op == "--help" || op.isEmpty()))
        return ok(controlSchema());
    if (op == "--help" && group != "workbench" && group != "setup") {
        QJsonObject details;
        for (auto it = table.begin(); it != table.end(); ++it)
            if (it.key().startsWith(group + "."))
                details[it.key()] = it->describe();
        if (!details.isEmpty())
            return ok(details);
    }
    if (!table.contains(name)) {
        if (group == "agent" || group == "settings" || group == "stats" || group == "forms" ||
            group == "update" || group == "migration" || group == "files" || group == "shared" ||
            group == "queue" || group == "devices")
            return problem("Unknown action. See kol schema.");
        return {};
    }
    const auto info = table[name].describe();
    const auto fields = info["parameters"].toObject();
    args = args.mid(2);
    if (args == QStringList{"--help"} || args == QStringList{"-h"})
        return ok(info);
    QJsonObject options{{"name", name}};
    const QStringList flags{"content", "confirm", "apply", "preview", "stdin"};
    QJsonObject values;
    QJsonArray keys;
    for (int index = 0; index < args.size(); ++index) {
        const auto arg = args[index];
        if (arg == "--json")
            continue;
        if (arg.startsWith("--") && flags.contains(arg.mid(2))) {
            const auto flag = arg.mid(2);
            if (options.contains(flag))
                return problem("Repeated flag.");
            options.insert(flag, true);
            continue;
        }
        if (!arg.startsWith("--") && fields.contains("keys")) {
            keys.append(arg);
            continue;
        }
        const bool positional = !arg.startsWith("--");
        const auto key = positional ? "id" : camel(arg.mid(2));
        const auto type = fields[key].toObject()["type"].toString();
        if (!fields.contains(key) || values.contains(key) || key == "patch" ||
            (key == "key" && name == "auth.save") ||
            ((key == "text" || key == "content" || key == "notes" || key == "prior") &&
             info["effects"].toArray().contains("stdin")))
            return problem("Unexpected or repeated argument. Use --stdin for sensitive values and --help "
                           "for parameters.");
        if (type == "bool" && (index + 1 == args.size() || args[index + 1].startsWith("--"))) {
            values[key] = true;
        } else {
            if (!positional && (++index >= args.size() || args[index].startsWith("--")))
                return problem("Missing value for " + key + ".");
            values[key] = parse(args[index], type);
        }
    }
    if (options["preview"].toBool() &&
        (options["apply"].toBool() || !info["effects"].toArray().contains("preview")))
        return problem("Use --preview only for a settings or form change without --apply.");
    if (options["stdin"].toBool()) {
        QFile input;
        if (!input.open(stdin, QIODevice::ReadOnly))
            return problem("Cannot read standard input.");
        auto bytes = input.read(requestLimit + 1);
        if (bytes.size() > requestLimit)
            return problem("Input exceeds Kol's 2 MiB request limit.");
        if (bytes.startsWith("\xEF\xBB\xBF"))
            bytes.remove(0, 3);
        const auto json = QJsonDocument::fromJson(bytes);
        if (!json.isObject())
            return problem("Expected one UTF-8 JSON object on standard input.");
        if (name == "settings.patch")
            values["patch"] = json.object();
        else {
            const auto fieldsFromInput = json.object();
            for (auto it = fieldsFromInput.begin(); it != fieldsFromInput.end(); ++it) {
                if (values.contains(it.key()))
                    return problem("Specify " + it.key() + " only once.");
                values.insert(it.key(), it.value());
            }
        }
    }
    if (!keys.isEmpty()) {
        if (values.contains("keys"))
            return problem("Specify keys only once.");
        values["keys"] = keys;
    }
    // Resolve paths in the caller's directory. The tray may have started at login.
    for (const auto* key : {"output", "folder", "firstPath", "secondPath", "input"}) {
        if (!values.value(key).isString() || values[key].toString().isEmpty())
            continue;
        if (QString(key) == "input" && values.value("kind") != "file")
            continue;
        values[key] = QFileInfo(values[key].toString()).absoluteFilePath();
    }
    options["params"] = values;
    if (auto error = validateControl(name, options); !error.isEmpty())
        return problem(error);
    if (name == "settings.list")
        return ok(settingsSchema());
    bool connected = false;
    auto response = call(root, {{"action", "control"}, {"params", options}}, connected, 180000);
    // Never replay an unacknowledged write. A second app may already own the lock.
    if (connected)
        return response;
    if (info["requiresDesktop"].toBool())
        return problem("Kol desktop is offline. Start it with kol desktop --tray.");
    QLockFile lock(root + "/session.lock");
    lock.setStaleLockTime(0);
    if (options["apply"].toBool() && (!privateDirectory(root) || !lock.tryLock()))
        return problem("Kol is starting or busy. Check status before retrying.");
    Settings settings(root);
    if (const auto issue = settings.load(); !issue.isEmpty())
        return problem(issue);
    if (name.startsWith("settings.")) {
        values["content"] = options["content"];
        values["apply"] = options["apply"];
        values["confirm"] = options["confirm"];
        return settingsCommand(
            settings, name.mid(9), values,
            [&](const QJsonObject& patch) { return settings.update(patch); }, false);
    }
    return localControl(name, options, root, settings);
}
} // namespace kol
