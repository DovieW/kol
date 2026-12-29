#include "core/settings.h"
#include "platform/shortcuts.h"
#include "platform/portal.h"
#include "platform/wayland_paste.h"
#include <QDBusVirtualObject>
#include <QDBusConnection>
#include <QDBusMetaType>
#include <QtTest>

using namespace kol;
using Entries = QList<QPair<QString, QVariantMap>>;
class FakePortal : public QDBusVirtualObject {
  public:
    QString introspect(const QString&) const override { return {}; }
    const QString session = QString(desktopPath) + "/session/1_1/test";
    const QString interface = "org.freedesktop.portal.GlobalShortcuts";
    Entries bindings;
    bool allow = false;
    QStringList events;
    bool handleMessage(const QDBusMessage& msg, const QDBusConnection& bus) override {
        if (msg.interface() != interface && msg.interface() != "org.freedesktop.portal.RemoteDesktop" &&
            msg.interface() != "org.freedesktop.portal.Clipboard")
            return false;
        events << msg.member();
        auto args = msg.arguments();
        if (msg.member() == "RequestClipboard" || msg.member() == "SetSelection" ||
            msg.member() == "NotifyKeyboardKeycode") {
            bus.send(msg.createReply());
            return true;
        }
        const auto options = qdbus_cast<QVariantMap>(args.last());
        const auto path = QString(desktopPath) + "/request/" + msg.service().mid(1).replace('.', '_') +
                          "/" + options["handle_token"].toString();
        QVariantMap result;
        if (msg.member() == "CreateSession")
            result.insert("session_handle", session);
        else if (msg.member() == "SelectDevices") {
            if (options["types"].toUInt() != 1)
                return false;
        } else if (msg.member() == "Start") {
            result["devices"] = uint(1);
            result["clipboard_enabled"] = allow;
        } else if (msg.member() == "BindShortcuts") {
            bindings = qdbus_cast<Entries>(args[1]);
            result["shortcuts"] = QVariant::fromValue(Entries{{"send", {{"trigger_description", "F4"}}}});
        } else
            return false;
        bus.send(msg.createReply(QVariant::fromValue(QDBusObjectPath(path))));
        auto response = QDBusMessage::createSignal(path, "org.freedesktop.portal.Request", "Response");
        response << uint(0) << result;
        bus.send(response);
        return true;
    }
};
class PortalTest final : public QObject {
    Q_OBJECT
  private slots:
    void clipboardPermission() {
        if (!qEnvironmentVariableIsSet("KOL_TEST_DBUS"))
            QSKIP("Requires an isolated session bus.");
        FakePortal fake;
        auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "fake-clipboard");
        QVERIFY(bus.registerVirtualObject(desktopPath, &fake, QDBusConnection::SubPath));
        QVERIFY(bus.registerService(desktopService));
        WaylandPaste keyboard;
        QSignalSpy offered(&keyboard, &WaylandPaste::offered);
        QSignalSpy changed(&keyboard, &WaylandPaste::changed);
        keyboard.grant();
        QTRY_VERIFY(!keyboard.status()["pending"].toBool());
        QCOMPARE(fake.events,
                 QStringList({"CreateSession", "SelectDevices", "RequestClipboard", "Start"}));
        QVERIFY(!keyboard.ready());
        keyboard.offer("test");
        QCOMPARE(offered.takeFirst().first().toBool(), false);
        QVERIFY(!keyboard.enter());
        QVERIFY(!fake.events.contains("SetSelection"));
        fake.allow = true;
        keyboard.grant();
        QTRY_VERIFY(keyboard.ready());
        QVERIFY(QMetaObject::invokeMethod(
            &keyboard, "owner", Qt::DirectConnection,
            Q_ARG(QDBusObjectPath, QDBusObjectPath(fake.session)),
            Q_ARG(QVariantMap, (QVariantMap{{"mime_types", QStringList{"text/uri-list"}},
                                            {"session_is_owner", false}}))));
        keyboard.offer("never replace a list of files");
        QCOMPARE(offered.takeFirst().first().toBool(), false);
        QVERIFY(!fake.events.contains("SelectionRead"));
        QVERIFY(!fake.events.contains("SetSelection"));
        QVERIFY(QMetaObject::invokeMethod(&keyboard, "owner", Qt::DirectConnection,
                                          Q_ARG(QDBusObjectPath, QDBusObjectPath(fake.session)),
                                          Q_ARG(QVariantMap, QVariantMap{})));
        QVERIFY(!keyboard.shortcut(false));
        keyboard.offer("test");
        QTRY_COMPARE(offered.count(), 1);
        QCOMPARE(offered.takeFirst().first().toBool(), true);
        QVERIFY(keyboard.shortcut(false));
        QVERIFY(keyboard.enter());
        QTRY_COMPARE(fake.events.count("NotifyKeyboardKeycode"), 6);
        keyboard.restore();
        QTRY_COMPARE(fake.events.count("SetSelection"), 2);
        QVERIFY(!keyboard.shortcut(true));
        keyboard.offer("retained");
        QTRY_COMPARE(offered.count(), 1);
        QVERIFY(offered.takeFirst().first().toBool());
        QVERIFY(keyboard.shortcut(false));
        keyboard.keep();
        QVERIFY(!keyboard.restore());
        QVERIFY(!keyboard.shortcut(false));
        QTRY_COMPARE(fake.events.count("SetSelection"), 3);
        const auto count = changed.count();
        auto end = QDBusMessage::createSignal(fake.session, "org.freedesktop.portal.Session", "Closed");
        end << QVariantMap{};
        QVERIFY(bus.send(end));
        QTRY_VERIFY(changed.count() > count);
        QVERIFY(!keyboard.ready());
        keyboard.offer("after revoke");
        QCOMPARE(offered.takeFirst().first().toBool(), false);
        QCOMPARE(fake.events.count("SetSelection"), 3);
        bus.unregisterService(desktopService);
    }
    void isolatedPortal() {
        if (!qEnvironmentVariableIsSet("KOL_TEST_DBUS"))
            QSKIP("Requires an isolated session bus.");
        FakePortal fake;
        auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "fake");
        QVERIFY(bus.registerVirtualObject(desktopPath, &fake, QDBusConnection::SubPath));
        QVERIFY(bus.registerService(desktopService));
        Shortcuts keys;
        QSignalSpy activated(&keys, &Shortcuts::pressed);
        QSignalSpy updates(&keys, &Shortcuts::changed);
        keys.update(defaults());
        QTRY_VERIFY_WITH_TIMEOUT(!updates.isEmpty(), 2500);
        QCOMPARE(fake.bindings.size(), 2);
        QCOMPARE(keys.status()["assigned"].toObject().size(), 1);
        auto press = QDBusMessage::createSignal(desktopPath, fake.interface, "Activated");
        press << QDBusObjectPath(fake.session) << QString("toggle") << qulonglong(1) << QVariantMap{};
        QVERIFY(bus.send(press));
        QTRY_COMPARE(activated.count(), 1);
        auto change = QDBusMessage::createSignal(desktopPath, fake.interface, "ShortcutsChanged");
        change << QDBusObjectPath(fake.session)
               << QVariant::fromValue(Entries{{"toggle", {{"trigger_description", "F3"}}},
                                              {"send", {{"trigger_description", "F4"}}}});
        QVERIFY(bus.send(change));
        QTRY_COMPARE(keys.status()["assigned"].toObject()["toggle"].toString(), "F3");
        auto close = QDBusMessage::createSignal(fake.session, "org.freedesktop.portal.Session", "Closed");
        close << QVariantMap{};
        QVERIFY(bus.send(close));
        QTRY_VERIFY(keys.status()["assigned"].toObject().isEmpty());
        bus.unregisterService(desktopService);
    }
};
QTEST_GUILESS_MAIN(PortalTest)
#include "portal_test.moc"
