#pragma once
#include "portal.h"
#include <QMap>
#include <QTimer>

namespace kol {
class WaylandPaste final : public QObject {
    Q_OBJECT
  public:
    WaylandPaste();
    ~WaylandPaste() override;
    void grant();
    void restorePermission();
    void revoke();
    void suspend();
    void offer(const QString& text);
    void keep();
    bool needsRestore() const { return waiting_ || (requested_ && ours_); }
    bool restore();
    bool shortcut(bool terminal);
    bool enter();
    bool ready() const { return ready_; }
    QJsonObject status() const;
  signals:
    void changed();
    void offered(bool success);
  private slots:
    void owner(QDBusObjectPath path, QVariantMap options);
    void transfer(QDBusObjectPath path, QString mime, uint serial);

  private:
    void start(const QString& token);
    void denied();
    void readNext();
    bool send(int code, bool pressed);
    QDBusMessage message(const QString& method) const;
    Portal session_{"RemoteDesktop"};
    QStringList formats_, pending_;
    QMap<QString, QByteArray> backup_, current_;
    QByteArray payload_;
    bool ready_ = false, busy_ = false, ours_ = false, waiting_ = false;
    bool requested_ = false;
    QString error_;
    quint64 sessionEpoch_ = 0;
    quint64 epoch_ = 0;
    QTimer deadline_;
};
} // namespace kol
