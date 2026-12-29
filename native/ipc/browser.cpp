#include "browser.h"
#include "channel.h"
#include "core/settings.h"
#include "core/profiles.h"
#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QSettings>
#include <QThread>
#include <QStandardPaths>
#include <QElapsedTimer>
#include <QTimer>
#include <QTemporaryFile>
#include <cstdio>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif
namespace kol {
static const QString origin = "chrome-extension://bglocbmjdnabacenioijcnlpdfgdnfpk/";
static QString endpoint(const QString& root) {
    auto path = socketPath(root);
    return path.isEmpty() ? QString{} : path + ".web";
}
bool chromiumApp(const QString& name) {
    static const QStringList ids{"chrome",        "chrome.exe",           "google chrome",
                                 "google-chrome", "google-chrome-stable", "com.google.chrome",
                                 "chromium",      "chromium-browser",     "org.chromium.chromium"};
    return ids.contains(name, Qt::CaseInsensitive);
}
static QString extensionVersion() {
    QFile manifest(":/extension/manifest.json");
    if (!manifest.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(manifest.readAll()).object()["version"].toString();
}
bool extensionMismatch() {
    QFile marker(dataRoot()+"/browser-version");
    return marker.open(QIODevice::ReadOnly) && marker.read(64)!=extensionVersion().toUtf8();
}
// Only a user-entered rule is sent. The browser retains its collection and active URL.
void addSiteRule(const QString& root, QObject* owner, const QJsonObject& rule, std::function<void(QJsonObject)> reply) {
    const auto path = socketPath(root);
    const auto data = frame(rule);
    if (path.isEmpty() || data.size() > 32768)
        return reply({{"error", "Check the site address and rule length."}});
    auto* socket = new QLocalSocket(owner);
    socket->setReadBufferSize(4096);
    auto* timer = new QTimer(socket);
    const auto finish = [socket, timer, reply] {
        timer->stop();
        socket->disconnect(socket);
        socket->deleteLater();
        auto result = socket->canReadLine() ? QJsonDocument::fromJson(socket->readLine()).object() : QJsonObject{};
        if (!result["saved"].toBool() && result["error"].toString().isEmpty())
            result = {{"error", "Could not confirm the save. Check the Kol extension and its version in Chrome."}};
        reply(result);
    };
    QObject::connect(socket, &QLocalSocket::connected, socket, [socket, data] { socket->write(data); });
    QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket, finish] {
        if (socket->canReadLine()) finish();
    });
    QObject::connect(socket, &QLocalSocket::errorOccurred, socket, finish);
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, socket, finish);
    timer->start(4500);
    socket->connectToServer(path + ".add");
}
// A version file can outlive a browser. Ask the live helper instead, without
// triggering a site lookup or waiting on the recording thread.
void checkBrowser(const QString& root, QObject* owner, std::function<void(QJsonObject)> reply) {
    const auto path = socketPath(root);
    if (path.isEmpty())
        return reply({});
    auto* socket = new QLocalSocket(owner);
    socket->setReadBufferSize(64);
    auto* timer = new QTimer(socket);
    const auto finish = [socket, timer, reply] {
        timer->stop();
        socket->disconnect(socket);
        socket->deleteLater();
        const auto version = socket->canReadLine() ? socket->readLine().trimmed() : QByteArray{};
        reply({{"connected", !version.isEmpty()}, {"compatible", version == extensionVersion().toUtf8()}});
    };
    QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket, finish] {
        if (socket->canReadLine())
            finish();
    });
    QObject::connect(socket, &QLocalSocket::errorOccurred, socket, finish);
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, socket, finish);
    timer->start(500);
    socket->connectToServer(path + ".ack");
}
static QJsonObject browserSettings(const QString& root) {
    QFile file(root + "/settings.json");
    if (QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
// Only user-entered addresses cross into Chrome. Keep the corresponding
// devices, profiles, instructions and screenshot choices inside Kol.
static QJsonArray desktopPatterns(const QJsonObject& settings) {
    QJsonArray patterns;
    if (!settings["featureRules"].toBool(true) || !settings["featureBrowser"].toBool(true))
        return patterns;
    for (const auto& item : settings["siteRules"].toArray()) {
        const auto pattern = sitePattern(item.toObject()["pattern"].toString());
        if (!pattern.isEmpty())
            patterns.append(pattern);
        if (patterns.size() == 100)
            break;
    }
    return patterns;
}
static QJsonObject matchedContext(QJsonObject result, const QJsonArray& patterns) {
    const auto indexes = result.take("matches").toArray();
    QJsonArray matches;
    for (const auto& value : indexes) {
        const auto index = value.toInt(-1);
        if (index >= 0 && index < patterns.size() && !matches.contains(patterns.at(index)))
            matches.append(patterns.at(index));
    }
    if (!matches.isEmpty())
        result["matches"] = matches;
    return result;
}
// Only the popup's explicit "Open in Kol" action supplies an address. Opening
// the editor never saves a rule or changes the selected browser store.
static bool openSiteEditor(const QString& root, QString address) {
    address = sitePattern(address);
    const auto settings = browserSettings(root);
    if (address.isEmpty() || !settings["featureRules"].toBool(true))
        return false;
    for (const auto& item : settings["siteRules"].toArray()) {
        const auto saved = item.toObject()["pattern"].toString();
        if (sitePattern(saved) == address) {
            address = saved;
            break;
        }
    }
    bool connected = false;
    const QJsonObject params{{"page", "siteRules:" + address}};
    return call(root, {{"action", "show"}, {"params", params}}, connected, 900)["ok"].toBool();
}
QString exportExtension(QString downloads) {
    if (downloads.isEmpty())
        downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const auto version = extensionVersion();
    if (downloads.isEmpty() || !QDir().mkpath(downloads) || version.isEmpty())
        return {};
    QFile resource(":/kol-chrome.zip");
    if (!resource.open(QIODevice::ReadOnly))
        return {};
    const auto bytes = resource.readAll();
    QTemporaryFile zip(downloads + "/.kol-chrome-XXXXXX");
    if (bytes.isEmpty() || !zip.open() || zip.write(bytes) != bytes.size() || !zip.flush())
        return {};
    // Let QTemporaryFile finalize its own handle during rename. On Windows
    // close() alone leaves the native file open, blocking an external rename.
    if (zip.fileName().isEmpty()) // Materialize an unnamed Linux temporary before the first rename.
        return {};
    zip.close();
    for (int i = 0; i < 1000; ++i) {
        const QString suffix = i ? QString(" (%1)").arg(i) : QString{};
        const auto path = downloads + "/kol-chrome-" + version + suffix + ".zip";
        if (QFileInfo::exists(path) || QFileInfo(path).isSymLink())
            continue;
        // Renaming a finished temporary file never overwrites an existing download.
        if (zip.rename(path)) {
            zip.setAutoRemove(false);
            return path;
        }
        if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink())
            break;
    }
    return {};
}
QString installBrowser() {
    const auto root = dataRoot();
    if (!privateDirectory(root))
        return "Cannot access Kol data directory.";
    QString exe = QCoreApplication::applicationFilePath();
#ifdef Q_OS_WIN
    exe = QCoreApplication::applicationDirPath() + "/kol.exe";
#elif defined(Q_OS_MACOS)
    exe = QCoreApplication::applicationDirPath() + "/kol-cli";
#endif
    if (!qEnvironmentVariableIsEmpty("APPIMAGE"))
        exe = qEnvironmentVariable("APPIMAGE");
    if (!QFileInfo(exe).isExecutable())
        return "Install the Kol command before connecting Chrome.";
    const QString name = "app.kol.rules";
    const QJsonObject manifest{{"name", name},
                               {"description", "Kol site rules"},
                               {"type", "stdio"},
                               {"path", QDir::toNativeSeparators(exe)},
                               {"allowed_origins", QJsonArray{origin}}};
#ifdef Q_OS_WIN
    const QStringList dirs{root};
#elif defined(Q_OS_MACOS)
    const QStringList dirs{
        QDir::homePath() + "/Library/Application Support/Google/Chrome/NativeMessagingHosts",
        QDir::homePath() + "/Library/Application Support/Chromium/NativeMessagingHosts"};
#else
    const auto base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const QStringList dirs{base + "/google-chrome/NativeMessagingHosts",
                           base + "/chromium/NativeMessagingHosts"};
#endif
    for (const auto& dir : dirs) {
        const auto file = dir + "/" + name + ".json";
        QSaveFile out(file);
        const auto bytes = QJsonDocument(manifest).toJson();
        if (!QDir().mkpath(dir) || QFileInfo(file).isSymLink() || !out.open(QIODevice::WriteOnly) ||
            out.write(bytes) != bytes.size() || !out.commit())
            return "Cannot register Kol's native browser host.";
#ifdef Q_OS_WIN
        QSettings reg("HKEY_CURRENT_USER\\Software\\Google\\Chrome\\NativeMessagingHosts\\" + name,
                      QSettings::NativeFormat);
        reg.setValue("Default", QDir::toNativeSeparators(file));
        reg.sync();
        if (reg.status() != QSettings::NoError)
            return "Cannot register Kol with Chrome.";
#endif
    }
    return {};
}
// A connected browser answers fresh requests. The active URL stays in Chrome.
// A disconnected host leaves no cached policy.
QJsonObject siteContext(const QString& root) {
    QLocalSocket socket;
    socket.setReadBufferSize(192 * 1024); // Browser response plus 100 configured patterns.
    socket.connectToServer(endpoint(root));
    if (!socket.waitForConnected(50))
        return {};
    QElapsedTimer deadline;
    deadline.start();
    while (!socket.canReadLine()) {
        if (deadline.elapsed() >= 350 || !socket.waitForReadyRead(qMax(1, 350 - int(deadline.elapsed()))))
            return {{"error", true}};
    }
    return QJsonDocument::fromJson(socket.readLine()).object();
}
static bool sendToBrowser(const QJsonObject& message) {
    const auto payload = frame(message);
    const quint32 size = payload.size();
    return fwrite(&size, 4, 1, stdout) == 1 &&
           fwrite(payload.constData(), 1, size, stdout) == size && fflush(stdout) == 0;
}
int browserHost() {
    if (QCoreApplication::arguments().value(1) != origin)
        return 1;
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    const auto root = dataRoot();
    if (!privateDirectory(root))
        return 1;
    const auto path = endpoint(root);
    QLockFile lock(root + "/browser.lock");
    lock.setStaleLockTime(0);
    if (path.isEmpty() || !lock.tryLock())
        return 1;
    QHash<QString, QLocalSocket*> waiting;
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
#ifndef Q_OS_WIN
    if (!QFileInfo(path).isSymLink() && !QFileInfo(path).isFile())
        QLocalServer::removeServer(path);
#endif
    if (!server.listen(path))
        return 1;
    QLocalServer acknowledgements;
    QByteArray connectedVersion;
    acknowledgements.setSocketOptions(QLocalServer::UserAccessOption);
    QObject::connect(&acknowledgements, &QLocalServer::newConnection, &acknowledgements, [&] {
        while (auto* socket = acknowledgements.nextPendingConnection()) {
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            socket->write(connectedVersion + '\n');
            socket->disconnectFromServer();
        }
    });
    QLocalServer additions;
    additions.setSocketOptions(QLocalServer::UserAccessOption);
    const auto addPath = socketPath(root) + ".add";
#ifndef Q_OS_WIN
    if (!QFileInfo(addPath).isSymLink() && !QFileInfo(addPath).isFile())
        QLocalServer::removeServer(addPath);
#endif
    additions.listen(addPath);
    auto forward = [&](QLocalSocket* client, bool adding) {
        const auto prefs = browserSettings(root);
        if (!prefs["featureBrowser"].toBool(true) || !prefs["featureRules"].toBool(true) ||
            waiting.size() >= 8 || (adding && connectedVersion != extensionVersion().toUtf8())) {
            client->deleteLater();
            return;
        }
        const auto id = newId();
        waiting.insert(id, client);
        QObject::connect(client, &QLocalSocket::disconnected, &server, [&, client, id] {
            waiting.remove(id);
            client->deleteLater();
        });
        QTimer::singleShot(adding ? 4000 : 500, client, [client] { client->disconnectFromServer(); });
        auto send = [client, id, adding, &root, &connectedVersion] {
            QJsonObject request{{"id", id}};
            if (adding) {
                if (!client->canReadLine()) return;
                client->disconnect(SIGNAL(readyRead()));
                request["addRule"] = QJsonDocument::fromJson(client->readLine()).object();
            } else if (connectedVersion == extensionVersion().toUtf8()) {
                const auto patterns = desktopPatterns(browserSettings(root));
                if (!patterns.isEmpty()) {
                    client->setProperty("patterns", patterns);
                    request["patterns"] = patterns;
                }
            }
            if (!sendToBrowser(request))
                client->disconnectFromServer();
        };
        if (adding) QObject::connect(client, &QLocalSocket::readyRead, client, send);
        if (!adding || client->canReadLine()) send();
    };
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&] {
        while (auto* client = server.nextPendingConnection()) forward(client, false);
    });
    QObject::connect(&additions, &QLocalServer::newConnection, &server, [&] {
        while (auto* client = additions.nextPendingConnection()) {
            client->setReadBufferSize(32768);
            forward(client, true);
        }
    });
    dictationModels(); // initialize the embedded catalog in the headless host
    auto reader = QThread::create([&] {
        quint32 n;
        while (fread(&n, 4, 1, stdin) == 1 && n > 0 && n <= 65536) {
            QByteArray data(n, Qt::Uninitialized);
            if (fread(data.data(), 1, n, stdin) != n)
                break;
            auto msg = QJsonDocument::fromJson(data).object();
            QMetaObject::invokeMethod(
                &server,
                [&, msg] {
                    if (msg["op"] == "version") {
                        const auto v=msg["version"].toString().left(32);
                        connectedVersion = v.toUtf8();
                        if (!acknowledgements.isListening()) {
                            const auto ack = socketPath(root) + ".ack";
#ifndef Q_OS_WIN
                            if (!QFileInfo(ack).isSymLink() && !QFileInfo(ack).isFile())
                                QLocalServer::removeServer(ack);
#endif
                            acknowledgements.listen(ack);
                        }
                        QSaveFile marker(root+"/browser-version");
                        if(marker.open(QIODevice::WriteOnly) && marker.write(v.toUtf8())==v.toUtf8().size()) marker.commit();
                        sendToBrowser({{"compatible", v == extensionVersion()}});
                        return;
                    }
                    if (msg["op"] == "openSite") {
                        const auto opened = connectedVersion == extensionVersion().toUtf8() &&
                                            openSiteEditor(root, msg["pattern"].toString());
                        sendToBrowser({{"siteOpened", opened}});
                        return;
                    }
                    if (msg["op"] == "catalog") {
                        const auto settings = browserSettings(root);
                        const auto theme = subset(settings, {"theme", "colorsLinked", "accentColor",
                                                             "foregroundColor", "backgroundColor"});
                        QJsonObject catalog{{"writing", diskModels()}, {"theme", theme}};
                        if (connectedVersion == extensionVersion().toUtf8())
                            catalog["patterns"] = desktopPatterns(settings);
                        sendToBrowser(catalog);
                        return;
                    }
                    if (auto* client = waiting.take(msg["id"].toString())) {
                        client->write(frame(matchedContext(msg["context"].toObject(),
                                                           client->property("patterns").toJsonArray())));
                        client->disconnectFromServer();
                    }
                },
                Qt::QueuedConnection);
        }
    });
    QObject::connect(reader, &QThread::finished, qApp, &QCoreApplication::quit);
    reader->start();
    const int code = QCoreApplication::exec();
    reader->wait();
    delete reader;
    return code;
}
} // namespace kol
