#include "platform/plasma_clipboard.h"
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
    void missingKlipper() {
        QVERIFY(qEnvironmentVariableIsSet("KOL_TEST_DBUS"));
        auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "broken-klipper");
        // Plasma still owns the service name, but /klipper disappeared.
        QVERIFY(bus.registerService("org.kde.klipper"));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString text = "Dictation · שלום\n";
        const auto copy = dir.filePath("copy");
        const auto paste = dir.filePath("paste");
        auto script = [&](const QString& path, QByteArray command) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("#!/bin/sh\ncd \"$(dirname \"$0\")\"\n" + command + "\n");
            QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        };
        using Job = PlasmaClipboard;
        QList<Job::Result> results;
        auto report = [&](Job::Result result) { results.append(result); };
        auto check = [&](Job::Result expected) {
            results.clear();
            (new Job(this, text, true, report, copy, paste))->start();
            QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 2500);
            QCOMPARE(results.first(), expected);
        };
        script(copy, "test \"$#\" -eq 2 || exit 1; cat >payload");
        script(paste, "cat payload");
        check(Job::Ready);
        script(paste, "cat payload; printf x");
        check(Job::Changed);
        script(paste, "exit 1");
        check(Job::ReadFailed);
        script(copy, "exit 1");
        check(Job::WriteFailed);
        results.clear();
        auto* job = new Job(this, text, true, report, copy, paste);
        job->start();
        job->cancel();
        QTest::qWait(150);
        QVERIFY(results.isEmpty());
        if (qEnvironmentVariableIsSet("KOL_TEST_PRIVATE_CLIPBOARD")) {
            (new Job(this, text, true, report))->start();
            QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 3000);
            QCOMPARE(results.first(), Job::Ready);
        }
        class Klipper final : public QDBusVirtualObject {
          public:
            QString content;
            bool timeout = false, loseRead = false;
            QString introspect(const QString&) const override { return {}; }
            bool handleMessage(const QDBusMessage& msg, const QDBusConnection& bus) override {
                if (msg.member() == "setClipboardContents") {
                    content = msg.arguments().first().toString();
                    if (timeout) return bus.send(msg.createErrorReply(QDBusError::NoReply, "timeout"));
                    return bus.send(msg.createReply());
                }
                if (loseRead) return bus.send(msg.createErrorReply(QDBusError::UnknownObject, "gone"));
                return bus.send(msg.createReply(QVariant(content)));
            }
        } klipper;
        QVERIFY(bus.registerVirtualObject("/klipper", &klipper));
        script(copy, "touch replayed; exit 1");
        script(paste, "cat payload");
        check(Job::Ready);
        QCOMPARE(klipper.content, text);
        klipper.loseRead = true;
        check(Job::Ready);
        klipper.timeout = true;
        check(Job::WriteFailed);
        QVERIFY(!QFile::exists(dir.filePath("replayed")));
        bus.unregisterObject("/klipper");
        QVERIFY(bus.unregisterService("org.kde.klipper"));
    }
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
