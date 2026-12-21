#pragma once
#include <QJsonObject>
#include <QString>
#include <QProcess>

namespace kol {
QString sibling(const QString& name);
QString loginItem(bool enable);
void stripCredentials(QProcess& child);
class Events {
    Q_GADGET
  public:
    explicit Events(const QString& root);
    enum class Code {
        Launch,
        Exit,
        WindowStarted,
        WindowFailed,
        Shortcuts,
        CaptureStart,
        FirstAudio,
        Stopped,
        Upload,
        Cleanup,
        Inserting,
        Completed,
        Cancelled,
        Problem,
        Recovered,
        CaptureDispatched,
        DevicesReady,
        InputOpened,
        FirstBuffer,
        FirstWrite,
        InputRate,
        InputReused
    };
    Q_ENUM(Code)
    void append(Code code, qint64 metric = -1);
    QJsonObject diagnostics() const;

  private:
    QString path_, session_;
};
} // namespace kol
