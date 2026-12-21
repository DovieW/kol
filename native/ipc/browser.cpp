#include "browser.h"
#include "channel.h"
#include "core/settings.h"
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
QString exportExtension(QString downloads) {
    if (downloads.isEmpty())
        downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (downloads.isEmpty() || !QDir().mkpath(downloads) || extensionVersion().isEmpty())
        return {};
    QFile resource(":/kol-extension.zip");
    if (!resource.open(QIODevice::ReadOnly))
        return {};
    const auto bytes = resource.readAll();
    QTemporaryFile zip(downloads + "/.kol-extension-XXXXXX");
    if (bytes.isEmpty() || !zip.open() || zip.write(bytes) != bytes.size() || !zip.flush())
        return {};
    // Let QTemporaryFile finalize its own handle during rename. On Windows
    // close() alone leaves the native file open, blocking an external rename.
    if (zip.fileName().isEmpty()) // Materialize an unnamed Linux temporary before the first rename.
        return {};
    zip.close();
    for (int i = 0; i < 1000; ++i) {
        const QString suffix = i ? QString(" (%1)").arg(i) : QString{};
        const auto path = downloads + "/Kol-" + extensionVersion() + suffix + ".zip";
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
// A connected browser answers fresh requests. No URL, tab title, page contents,
// transcript or credentials cross this socket. A disconnected host leaves no cached policy.
QJsonObject siteContext(const QString& root) {
    QLocalSocket socket;
    socket.setReadBufferSize(65537);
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
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&] {
        while (auto* client = server.nextPendingConnection()) {
            if (waiting.size() >= 8) {
                client->deleteLater();
                continue;
            }
            const auto id = newId();
            waiting.insert(id, client);
            QObject::connect(client, &QLocalSocket::disconnected, &server, [&, client, id] {
                waiting.remove(id);
                client->deleteLater();
            });
            QTimer::singleShot(500, client, [client] { client->disconnectFromServer(); });
            auto msg = frame({{"id", id}});
            quint32 length = msg.size();
            if (fwrite(&length, 4, 1, stdout) != 1 ||
                fwrite(msg.constData(), 1, length, stdout) != length || fflush(stdout))
                client->disconnectFromServer();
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
                        QSaveFile marker(root+"/browser-version");
                        if(marker.open(QIODevice::WriteOnly) && marker.write(v.toUtf8())==v.toUtf8().size()) marker.commit();
                        const auto payload=frame({{"compatible",v==extensionVersion()}});
                        quint32 size=payload.size();
                        if(fwrite(&size,4,1,stdout)==1 && fwrite(payload.constData(),1,size,stdout)==size) fflush(stdout);
                        return;
                    }
                    if (msg["op"] == "catalog") {
                        const auto payload = frame({{"writing", diskModels()}});
                        quint32 length = payload.size();
                        if (fwrite(&length, 4, 1, stdout) == 1 &&
                            fwrite(payload.constData(), 1, length, stdout) == length)
                            fflush(stdout);
                        return;
                    }
                    if (auto* client = waiting.take(msg["id"].toString())) {
                        client->write(frame(msg["context"].toObject()));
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
