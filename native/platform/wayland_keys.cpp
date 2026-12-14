#include "shortcuts.h"
#include "portal.h"
#include <QDBusConnection>
#include <QDBusMetaType>
#include <QGuiApplication>

using PortalEntry = QPair<QString, QVariantMap>;
using PortalEntries = QList<PortalEntry>;
namespace kol {
std::unique_ptr<ShortcutBackend> xShortcuts();
namespace {
constexpr auto interfaceName = "org.freedesktop.portal.GlobalShortcuts";
class WaylandKeys final : public ShortcutBackend {
    Q_OBJECT
  public:
    WaylandKeys() {
        qDBusRegisterMetaType<PortalEntry>();
        qDBusRegisterMetaType<PortalEntries>();
        auto bus = QDBusConnection::sessionBus();
        bus.connect(desktopService, desktopPath, interfaceName, "Activated", this,
                    SLOT(activated(QDBusObjectPath, QString, qulonglong, QVariantMap)));
        bus.connect(desktopService, desktopPath, interfaceName, "Deactivated", this,
                    SLOT(deactivated(QDBusObjectPath, QString, qulonglong, QVariantMap)));
        bus.connect(desktopService, desktopPath, interfaceName, "ShortcutsChanged", this,
                    SLOT(shortcutsChanged(QDBusObjectPath, PortalEntries)));
        connect(&session_, &Portal::closed, this, [this] {
            emit lost();
            emit assignment({}, "Shortcut access ended. Reconnect in Settings.");
        });
    }
    QString name() const override { return "Wayland portal"; }
    void bind(const Bindings& keys) override {
        session_.close();
        wanted_ = keys;
        if (keys.isEmpty()) {
            emit assignment({}, {});
            return;
        }
        session_.open([this](bool ok, QVariantMap) {
            if (!ok) {
                emit assignment({}, "No global shortcut portal. Bind kol dictate in desktop settings.");
                return;
            }
            PortalEntries entries;
            for (auto it = wanted_.begin(); it != wanted_.end(); ++it)
                entries.append({it.key(),
                                {{"description", shortcutLabel(it.key())},
                                 {"preferred_trigger", portalTrigger(it.value())}}});
            session_.request("BindShortcuts", {QVariant::fromValue(entries), QString("")}, {},
                             [this](bool bound, QVariantMap result) {
                                 if (!bound) {
                                     session_.close();
                                     emit assignment(
                                         {},
                                         "Shortcut permission was not granted. Reconnect to try again.");
                                     return;
                                 }
                                 show(qdbus_cast<PortalEntries>(result.value("shortcuts")));
                             });
        });
    }
    void configure() override {
        if (session_.path().path().isEmpty()) {
            bind(wanted_);
            return;
        }
        auto msg = QDBusMessage::createMethodCall(desktopService, desktopPath, interfaceName,
                                                  "ConfigureShortcuts");
        msg << session_.path() << QString("") << QVariantMap{};
        QDBusConnection::sessionBus().send(msg);
    }
  private slots:
    void activated(QDBusObjectPath path, QString id, qulonglong, QVariantMap) {
        if (session_.accepts(path))
            emit key(id, true);
    }
    void deactivated(QDBusObjectPath path, QString id, qulonglong, QVariantMap) {
        if (session_.accepts(path))
            emit key(id, false);
    }
    void shortcutsChanged(QDBusObjectPath path, PortalEntries entries) {
        if (session_.accepts(path))
            show(entries);
    }

  private:
    void show(const PortalEntries& entries) {
        QJsonObject actual;
        for (const auto& [id, info] : entries) {
            const auto value = info.value("trigger_description").toString().trimmed();
            if (wanted_.contains(id) && !value.isEmpty())
                actual[id] = value;
        }
        emit assignment(actual, actual.size() < wanted_.size()
                                    ? "Some shortcuts are unassigned. Check system shortcuts."
                                    : QString{});
    }
    Portal session_{"GlobalShortcuts"};
    Bindings wanted_;
};
} // namespace
std::unique_ptr<ShortcutBackend> platformShortcuts() {
    if (QGuiApplication::platformName() == "xcb")
        return xShortcuts();
    return std::make_unique<WaylandKeys>();
}
} // namespace kol
#include "wayland_keys.moc"
