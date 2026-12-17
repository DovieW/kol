#pragma once
#include "audio/capture.h"
#include "core/dictation.h"
#include "core/history.h"
#include "core/settings.h"
#include "desktop/overlay.h"
#include "desktop/runtime.h"
#include "desktop/workbench.h"
#include "ipc/channel.h"
#include "platform/insertion.h"
#include "platform/shortcuts.h"
#include <QMenu>
#include <QSystemTrayIcon>
#include <memory>
#ifdef KOL_KDE_TRAY
class KStatusNotifierItem;
#endif

namespace kol {
class Desktop final : public QObject {
    Q_OBJECT
  public:
    explicit Desktop(const QString& root);
    ~Desktop() override;
    QString start(bool trayOnly);

  private:
    void wire();
    void setupTray();
    void show(const QString& page = {}, const QString& activation = {});
    void notify(const QString& message);
    void publish();
    void quit();
    QString action(const QString& command);
    QString configure(const QJsonObject& patch);
    QJsonObject status() const;
    QJsonObject snapshot() const;
    void handle(QLocalSocket* socket, int id, const QString& command, const QJsonObject& params,
                bool window);
    Settings settings_;
    History history_;
    Events events_;
    Provider provider_;
    Capture audio_;
    Dictation dictation_;
    Insertion input_;
    Shortcuts keys_;
    Server server_;
    Workbench workbench_;
    QProcess ui_;
    std::unique_ptr<QMenu> menu_;
#ifdef KOL_KDE_TRAY
    std::unique_ptr<KStatusNotifierItem> kdeTray_;
#endif
    QSystemTrayIcon tray_;
    Overlay overlay_;
    QElapsedTimer clock_;
    QString root_, page_, notice_;
    QString lastApp_, lastPasteFailure_;
    QAction* toggle_ = nullptr;
    QAction* send_ = nullptr;
    QAction* cancel_ = nullptr;
    bool quitting_ = false;
    bool walletBusy_ = false;
    bool testingProvider_ = false;
    bool importing_ = false;
};
} // namespace kol
