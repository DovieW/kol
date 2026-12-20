#include "ipc/channel.h"
#include <QTemporaryDir>
#include <QtTest>

using namespace kol;
class ChannelTest final : public QObject {
    Q_OBJECT
  private slots:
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
