#pragma once
#include <QDBusObjectPath>
#include <QDBusMessage>
#include <QVariantMap>
#include <functional>

namespace kol {
inline constexpr auto desktopService = "org.freedesktop.portal.Desktop";
inline constexpr auto desktopPath = "/org/freedesktop/portal/desktop";
class Portal final : public QObject {
    Q_OBJECT
  public:
    using Handler = std::function<void(bool, QVariantMap)>;
    explicit Portal(const QString& interface);
    ~Portal() override;
    void open(Handler handler);
    void request(const QString& method, QVariantList args, QVariantMap options, Handler handler);
    void close();
    bool accepts(const QDBusObjectPath& path) const;
    const QDBusObjectPath& path() const { return path_; }
  signals:
    void closed();
  private slots:
    void response(uint code, const QVariantMap& data, const QDBusMessage& message);
    void expired(const QDBusMessage& message);

  private:
    void finish(bool ok, const QVariantMap& data);
    QString interface_, requestPath_;
    QDBusObjectPath path_;
    Handler handler_;
};
} // namespace kol
