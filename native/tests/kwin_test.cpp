#include "platform/screen_grab.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusUnixFileDescriptor>
#include <QDBusVirtualObject>
#include <QtTest>
#include <unistd.h>

using namespace kol;

// Exercise the same Unix descriptor and metadata transport as the compositor,
// without requesting access to a desktop or reading any real pixels.
class ScreenService final : public QDBusVirtualObject {
  public:
    QString method, target;
    bool native = false;
    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& msg, const QDBusConnection& bus) override {
        if (msg.interface() != "org.kde.KWin.ScreenShot2" || msg.arguments().size() != 3)
            return false;
        method = msg.member();
        target = msg.arguments()[0].toString();
        native = qdbus_cast<QVariantMap>(msg.arguments()[1]).value("native-resolution").toBool();
        if (target == "denied")
            return bus.send(msg.createErrorReply("org.kde.KWin.Error.NotAuthorized", "denied"));
        const auto fd = msg.arguments()[2].value<QDBusUnixFileDescriptor>();
        const QRgb pixels[] = {qRgb(1, 2, 3), qRgb(30, 50, 70)};
        if (!fd.isValid() || ::write(fd.fileDescriptor(), pixels, sizeof pixels) != sizeof pixels)
            return false;
        QVariantMap info{{"type", "raw"},
                         {"width", 2u},
                         {"height", 1u},
                         {"stride", 8u},
                         {"format", uint(QImage::Format_RGB32)}};
        return bus.send(msg.createReply(QVariant(info)));
    }
};
class KWinTest final : public QObject {
    Q_OBJECT
  private slots:
    void transport() {
        QVERIFY(qEnvironmentVariableIsSet("KOL_TEST_DBUS"));
        ScreenService service;
        auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "kol-test-compositor");
        QVERIFY(bus.registerService("org.kde.KWin"));
        QVERIFY(bus.registerVirtualObject("/org/kde/KWin/ScreenShot2", &service));
        auto* screen = QGuiApplication::primaryScreen();
        for (const auto& id : {QByteArray{}, QByteArray("app"), QByteArray("denied")}) {
            QObject owner;
            QImage frame;
            QString failure;
            int calls = 0;
            grabKWin(&owner, screen, id, [&](QImage image, QString error) {
                frame = image;
                failure = error;
                ++calls;
            });
            QTRY_COMPARE_WITH_TIMEOUT(calls, 1, 7000);
            QCOMPARE(service.method, id.isEmpty() ? "CaptureScreen" : "CaptureWindow");
            QCOMPARE(service.target, id.isEmpty() ? screen->name() : QString::fromUtf8(id));
            QVERIFY(service.native);
            if (id == "denied") {
                QVERIFY(frame.isNull());
                QVERIFY(failure.contains("denied"));
            } else {
                QVERIFY2(failure.isEmpty(), qPrintable(failure));
                QCOMPARE(frame.pixelColor(1, 0), QColor(30, 50, 70));
            }
        }
    }
};
QTEST_MAIN(KWinTest)
#include "kwin_test.moc"
