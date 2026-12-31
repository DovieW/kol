#pragma once
#include <QJsonObject>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>
#include <functional>
#include <utility>

namespace kol {
class DesktopInput : public QObject {
    Q_OBJECT
  public:
    // Persisted in events.log. Append new reasons without renumbering existing ones.
    enum class Failure {
        Unknown = -1, NoFailure, KolFocused, AccessRevoked, InvalidRequest, DestinationChanged,
        ClipboardBusy, ClipboardProtected, ClipboardUnsupported, ClipboardTooLarge,
        ClipboardRead, ClipboardWrite, ClipboardChanged, ModifiersHeld, InputBlocked,
        EnterUnconfirmed, ClipboardRestore, ClipboardUnread
    };
    Q_ENUM(Failure)
    QString deliveryId;
    bool checkClipboardAvailability = true;
    bool waitForClipboardRead = false;
    bool keepTranscriptOnClipboard = true;
    // Recheck after waiting for shortcut release or clipboard access. The
    // library lives in a different process from the tray on Windows.
    std::function<bool()> kolFocused;
    std::function<bool()> keyboardGrabbed;
    virtual Failure failure() const { return Failure::Unknown; }
    virtual void mark() = 0;
    virtual void markFocused() { mark(); }
    virtual QString application() const { return {}; }
    virtual QStringList applicationIds() const { return {application()}; }
    virtual QByteArray windowId() const { return {}; }
    virtual std::function<bool()> spacingCheck() const { return {}; }
    virtual std::function<bool()> focusCheck() const {
        return [this] { return sameTarget(); };
    }
    virtual bool sameTarget() const = 0;
    virtual void paste(const QString& text, bool verify) = 0;
    virtual bool pasteFocused(const QString&) { return false; }
    virtual bool enter() = 0;
    virtual void cancel() = 0;
    virtual bool simplePaste(const QString&, bool, bool) { return false; }
    virtual void simpleMode(bool) {}
    virtual void grant() {}
    virtual void enable(bool, bool) {}
    virtual void revoke() {}
    virtual QJsonObject status() const = 0;
  signals:
    void milestone(const QString& name);
    void deferredRestored(const QString& id, double elapsedMs);
    void pasted(bool accepted, const QString& warning);
    void changed();
};
std::unique_ptr<DesktopInput> platformInput();
#ifdef Q_OS_WIN
bool kolForeground(qint64 libraryPid, bool reportedActive);
#endif
class Insertion final : public QObject {
    Q_OBJECT
  public:
    explicit Insertion(std::unique_ptr<DesktopInput> input = platformInput());
    void mark(bool maySend = true);
    void setShortcutGrabCheck(std::function<bool()> check) { input_->keyboardGrabbed = std::move(check); }
    DesktopInput::Failure failure() const { return failure_; }
    QString application() const { return input_->application(); }
    QStringList applicationIds() const { return input_->applicationIds(); }
    QByteArray windowId() const { return input_->windowId(); }
    std::function<bool()> focusCheck() const { return input_->focusCheck(); }
    bool busy() const { return token_ != 0; }
    bool retryEnter();
    std::function<bool()> contextValid;
    void mode(const QString& value, bool protectFocus = false, bool requireClipboardRead = false,
              bool keepTranscriptOnClipboard = true, bool checkClipboardAvailability = true) {
        input_->checkClipboardAvailability = checkClipboardAvailability;
        input_->keepTranscriptOnClipboard = keepTranscriptOnClipboard;
        requireClipboardRead_ = requireClipboardRead;
        protectFocus_ = protectFocus;
        pasteMode = value;
        input_->simpleMode(value == "simple");
    }
    QString pasteMode;
    void deliver(quint64 token, const QString& text, bool send, bool automaticEnter,
                 std::function<bool()> kolFocused, std::function<bool()> destination, int spacingSeconds = 0,
                 const QString& id = {});
    void paste(quint64 token, const QString& text, bool send, bool automaticEnter = false);
    void cancel();
    void grant() { input_->grant(); }
    void enable(bool active, bool revoked = false);
    void revoke();
    QJsonObject status() const {
        auto result = input_->status();
        if (contextMismatch_) result["targetCheck"] = "context";
        return result;
    }
  signals:
    void deferredRestored(const QString& id, double elapsedMs);
    void milestone(quint64 token, const QString& name);
    void finished(quint64 token, const QString& warning, bool enterOnly = false);
    void automaticEnterSkipped();
    void changed();

  private:
    std::unique_ptr<DesktopInput> input_;
    DesktopInput::Failure failure_ = DesktopInput::Failure::Unknown;
    quint64 token_ = 0;
    QElapsedTimer lastPaste_;
    std::function<bool()> previousField_, pendingField_;
    QString fallbackText_;
    bool contextMismatch_ = false;
    bool contextMismatch() {
        return contextMismatch_ = contextValid && !contextValid();
    }
    bool tryPasteOnly(quint64 token, const QString& text);
    bool send_ = false;
    bool protectFocus_ = false;
    bool requireClipboardRead_ = false;
    bool checkTarget_ = true;
    bool revoked_ = false;
};
} // namespace kol
