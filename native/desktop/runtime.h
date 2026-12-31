#pragma once
#include <QJsonObject>
#include <QProcess>
#include <QString>
#include <functional>
#include <initializer_list>
#include <utility>

namespace kol {
QString sibling(const QString& name);
QString workbenchPath();
bool launchDesktop(const QString& program, const QStringList& arguments, qint64* pid = nullptr,
                   const QString& bash = {}, const QString& launchId = {});
QString gitBashPath();
inline constexpr auto missingGit = "Install Git for Windows or select Native in Appearance.";
QString loginItem(bool enable, const QString& method, bool showWindow);
void stripCredentials(QProcess& child);
#ifdef Q_OS_WIN
// The detached helper must be able to finish after the tray has shut down.
void launchUpdateCheck(const QString& method, const QString& script, QObject* owner,
                       std::function<void(QString)> report, const QString& option = {});
QString migrateGitLogin();
#endif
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
        InputReused,
        TranscriptionFailed,
        TranscriptionAutoRetry,
        TranscriptionManualRetry,
        WindowRequested,
        WindowProcess,
        WindowAttached,
        WindowQml,
        WindowSnapshot,
        WindowFrame,
        WindowResponsive,
        WindowInput,
        WindowPrepared,
        WindowReactivated,
        PasteRefused,
        PasteBlocked,
        EnterUnconfirmed,
        PasteRetry,
        CopyInstead,
        PasteSent,
        Copied,
        CopyFailed,
        ClipboardRestoreFailed,
        ClipboardRequested,
        ClipboardReaderUnknown,
        ClipboardReplaced,
        ScreenshotFailed,
        CleanupFailed,
        ShortcutFailed,
        CaptureFailed,
        StartupFailed,
        UnexpectedExit,
        WindowCrashed,
        WindowShortcut,
        WindowForegroundAtFrame,
        ClipboardBusyRetries
    };
    Q_ENUM(Code)
    void beginSession(const QString& provider);
    void sessionReady();
    void endSession();
    void append(Code code, qint64 metric = -1) { append({{code, metric}}); }
    void append(std::initializer_list<std::pair<Code, qint64>> metrics, const QString& context = {});
    QJsonObject diagnostics(bool errorsOnly = false) const;
    std::function<void(const QJsonObject&)> onError;

  private:
    QString path_, session_, marker_, provider_;
};
} // namespace kol
