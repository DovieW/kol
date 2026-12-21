#include "desktop/runtime.h"
#include "ipc/browser.h"
#include "ipc/channel.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace kol;
class ChannelTest final : public QObject {
    Q_OBJECT
  private slots:
    void startupDiagnostics() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        Events log(root.path());
        using Code = Events::Code;
        log.append(Code::CaptureStart);
        log.append({{Code::FirstWrite, 41}, {Code::InputRate, 48000}, {Code::InputReused, 0}});
        const auto events = log.diagnostics()["events"].toArray();
        QCOMPARE(events.size(), 4);
        QCOMPARE(events[0].toObject()["event"].toString(), "CaptureStart");
        QCOMPARE(events[1].toObject()["metric"].toInt(), 41);
        QCOMPARE(events[2].toObject()["metric"].toInt(), 48000);
        QCOMPARE(events[3].toObject()["event"].toString(), "InputReused");
        QCOMPARE(events[3].toObject()["timestamp"], events[1].toObject()["timestamp"]);
    }
    void extensionDownload() {
        QTemporaryDir downloads;
        QVERIFY(downloads.isValid());
        const auto first = exportExtension(downloads.path());
        QVERIFY2(first.endsWith(".zip"), qPrintable(first));
        QVERIFY(QFileInfo(first).isFile());
        const auto second = exportExtension(downloads.path());
        QVERIFY(!second.isEmpty() && first != second);
        QProcess unzip;
        unzip.start(KOL_CMAKE, {"-E", "tar", "tf", first});
        QVERIFY(unzip.waitForFinished());
        QCOMPARE(unzip.exitCode(), 0);
        const auto entries =
            QString::fromUtf8(unzip.readAllStandardOutput()).remove('\r').split('\n', Qt::SkipEmptyParts);
        QCOMPARE(entries, QStringList({"manifest.json", "popup.html", "popup.js", "rules.js", "store.js",
                                       "style.css", "worker.js"}));
        QCOMPARE(QDir(downloads.path()).entryList(QDir::Files).size(), 2);
    }
    void disconnectAndShutdown() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QLocalSocket window;
        int closed = 0;
        {
            Server server;
            QVERIFY(server.listen(root.path()));
            connect(&server, &Server::windowClosed, this, [&closed] { ++closed; });
            for (int i = 0; i < 2; ++i) {
                window.connectToServer(socketPath(root.path()));
                QTRY_COMPARE(window.state(), QLocalSocket::ConnectedState);
                const auto attach =
                    frame({{"action", "window.attach"}, {"ticket", server.windowTicket()}});
                QCOMPARE(window.write(attach), attach.size());
                QTRY_VERIFY(window.canReadLine());
                QVERIFY(QJsonDocument::fromJson(window.readLine()).object()["ok"].toBool());
                QVERIFY(server.hasWindow());
                if (!i) {
                    window.disconnectFromServer();
                    QTRY_COMPARE(closed, 1);
                    QVERIFY(!server.hasWindow());
                }
            }
            // Quit with the second window still attached, as happens on Ctrl+Q.
        }
        QTRY_COMPARE(window.state(), QLocalSocket::UnconnectedState);
        QCOMPARE(closed, 1);
    }
};
QTEST_GUILESS_MAIN(ChannelTest)
#include "channel_test.moc"
