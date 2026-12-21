#include "files.h"
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#endif

namespace kol {
bool revealFile(const QString& path) {
    QFileInfo info(path);
    if (!info.isAbsolute() || !info.isFile() || info.isSymLink())
        return false;
#ifdef Q_OS_WIN
    if (QProcess::startDetached("explorer.exe", {"/select,", QDir::toNativeSeparators(path)}))
        return true;
#elif defined(Q_OS_MACOS)
    if (QProcess::startDetached("/usr/bin/open", {"-R", path}))
        return true;
#elif defined(Q_OS_LINUX)
    const auto bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        auto message = QDBusMessage::createMethodCall("org.freedesktop.FileManager1",
            "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1", "ShowItems");
        message << QStringList{QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded)} << QString("");
        auto* pending = new QDBusPendingCallWatcher(bus.asyncCall(message, 3000));
        QObject::connect(pending, &QDBusPendingCallWatcher::finished, pending, [pending, info] {
            if (pending->isError())
                QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
            pending->deleteLater();
        });
        return true;
    }
#endif
    return QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
}
} // namespace kol
