#include "insertion.h"
#include <QClipboard>
#include <QGuiApplication>
#include <utility>
namespace kol {
using Failure = DesktopInput::Failure;
Insertion::Insertion(std::unique_ptr<DesktopInput> input) : input_(std::move(input)) {
    connect(input_.get(), &DesktopInput::deferredRestored, this, &Insertion::deferredRestored);
    connect(input_.get(), &DesktopInput::milestone, this, [this](const QString& name) {
        if (name == "dispatch")
            fallbackText_.clear();
        if (token_ || name == "enter" || name == "entered" || name == "clipboardKept")
            emit milestone(token_, name);
    });
    connect(input_.get(), &DesktopInput::changed, this, &Insertion::changed);
    connect(input_.get(), &DesktopInput::pasted, this, [this](bool accepted, const QString& warning) {
        const auto token = std::exchange(token_, 0);
        if (!token)
            return;
        // A destination check can fail after preparing the clipboard. Only
        // downgrade a send before dispatch. Never replay a sent shortcut.
        const auto fallback = std::exchange(fallbackText_, QString{});
        if (!fallback.isEmpty() && !accepted && input_->failure() == Failure::DestinationChanged &&
            tryPasteOnly(token, fallback))
            return;
        emit milestone(token, "settled");
        previousField_ = accepted && warning.isEmpty() && !send_ ? std::move(pendingField_)
                                                                  : std::function<bool()>{};
        if (previousField_)
            lastPaste_.start();
        QString notice = warning;
        bool enterOnly = send_ && notice.isEmpty();
        failure_ = input_->failure();
        if (enterOnly && failure_ == Failure::ClipboardUnread) {
            emit finished(token, input_->status()["clipboardRead"] == "changed"
                ? "Clipboard changed. Enter skipped."
                : "Paste unconfirmed. Enter skipped. Text left on clipboard.", true);
            return;
        }
        if (enterOnly) {
            if (!accepted)
                failure_ = Failure::EnterUnconfirmed;
            else if (checkTarget_ && (contextMismatch() || !input_->sameTarget()))
                failure_ = Failure::DestinationChanged;
            else if (input_->enter())
                enterOnly = false;
            else
                failure_ = input_->failure();
            if (enterOnly)
                notice = "Enter was not sent. Check the destination before sending.";
        }
        emit finished(token, notice, enterOnly);
    });
}
void Insertion::mark(bool maySend) {
    cancel();
    contextValid = {};
    contextMismatch_ = false;
    input_->deliveryId.clear();
    input_->kolFocused = {};
    if (protectFocus_ || maySend)
        input_->mark();
    else
        input_->markFocused();
}
void Insertion::deliver(quint64 token, const QString& text, bool send, bool automaticEnter,
                        std::function<bool()> kolFocused, std::function<bool()> destination, int spacingSeconds,
                        const QString& id) {
    if (kolFocused && kolFocused()) {
        failure_ = Failure::KolFocused;
        emit finished(token, "Kol has focus. Paste paused.");
        return;
    }
    mark(send || automaticEnter);
    input_->deliveryId = id;
    input_->kolFocused = std::move(kolFocused);
    contextValid = std::move(destination);
    if (automaticEnter && !protectFocus_ && (!contextValid || !contextValid())) {
        automaticEnter = send = false;
        contextMismatch_ = true;
        emit automaticEnterSkipped();
    }
    const bool track = spacingSeconds > 0 && pasteMode != "copy" && !text.isEmpty() &&
                       !(protectFocus_ && contextValid && !contextValid());
    const bool prepend = track && previousField_ && lastPaste_.elapsed() < spacingSeconds * 1000LL &&
                         !text.front().isSpace() && !QStringLiteral(".,!?:;)]}…").contains(text.front()) &&
                         previousField_();
    previousField_ = {};
    if (track && !send && !text.back().isSpace())
        pendingField_ = input_->spacingCheck();
    paste(token, prepend ? " " + text : text, send, automaticEnter);
}
void Insertion::enable(bool active, bool revoked) {
    revoked_ = revoked;
    // Explicit copy mode needs local clipboard access only. It must never
    // restore a keyboard session just because the helper is available.
    input_->enable(active && (!revoked || pasteMode == "copy"), !revoked && pasteMode != "copy");
}
void Insertion::revoke() {
    revoked_ = true;
    const auto pending = token_;
    cancel();
    input_->revoke();
    if (pending) {
        failure_ = Failure::AccessRevoked;
        emit finished(pending, "Paste access revoked. Check the destination before retrying.");
    }
}
bool Insertion::retryEnter() {
    if (revoked_ || token_ || pasteMode == "copy") {
        failure_ = Failure::AccessRevoked;
        return false;
    }
    if (checkTarget_ && (contextMismatch() || !input_->sameTarget())) {
        failure_ = Failure::DestinationChanged;
        return false;
    }
    previousField_ = {};
    if (!checkTarget_)
        input_->mark();
    const bool sent = input_->enter();
    failure_ = input_->failure();
    return sent;
}
bool Insertion::tryPasteOnly(quint64 token, const QString& text) {
    if (input_->status()["targetCheck"] == "password")
        return false;
    token_ = token;
    send_ = false;
    if (!input_->pasteFocused(text)) {
        token_ = 0;
        return false;
    }
    emit automaticEnterSkipped();
    return true;
}
void Insertion::cancel() {
    fallbackText_.clear();
    token_ = 0;
    pendingField_ = {};
    input_->cancel();
}
void Insertion::paste(quint64 token, const QString& text, bool send, bool automaticEnter) {
    failure_ = Failure::Unknown;
    if (revoked_ && pasteMode != "copy") {
        failure_ = Failure::AccessRevoked;
        emit finished(token, "Paste access revoked. Allow access or copy the transcript manually.");
        return;
    }
    if (token && !token_ && !text.trimmed().isEmpty() &&
        (pasteMode == "simple" || pasteMode == "copy")) {
        token_ = token;
        checkTarget_ = protectFocus_;
        const bool copyOnly = pasteMode == "copy" || (checkTarget_ && contextValid && !contextValid());
        if (copyOnly)
            pendingField_ = {};
        send_ = send && !copyOnly;
        if (input_->simplePaste(text, copyOnly, checkTarget_))
            return;
        token_ = 0;
        if (pasteMode == "copy") {
            auto* clipboard = QGuiApplication::clipboard();
            clipboard->setText(text);
            const bool copied = clipboard->text() == text;
            if (!copied)
                failure_ = Failure::ClipboardWrite;
            emit finished(token, copied ? QString{} : "Unable to copy the dictation.");
            return;
        }
    }
    // A platform may support ordinary paste without an accessible editor.
    // A send still needs its own destination check below.
    if (token && !token_ && !text.trimmed().isEmpty() && !protectFocus_ && !send && !automaticEnter) {
        token_ = token;
        send_ = false;
        if (input_->pasteFocused(text))
            return;
        token_ = 0;
    }
    // Guard the destination independently of optional editor text readback.
    const bool confirm = protectFocus_ || automaticEnter;
    const bool mayDowngrade = send && !protectFocus_ && pasteMode == "standard";
    if (!token || token_ || text.trimmed().isEmpty() || (confirm && contextMismatch()) ||
        !input_->sameTarget()) {
        if (mayDowngrade && token && !token_ && !text.trimmed().isEmpty() && tryPasteOnly(token, text))
            return;
        failure_ = !token || token_ || text.trimmed().isEmpty() ? Failure::InvalidRequest
                                                               : Failure::DestinationChanged;
        emit finished(token, "No paste. Focus changed or the destination could not be verified.");
        return;
    }
    token_ = token;
    checkTarget_ = confirm;
    send_ = send;
    if (mayDowngrade)
        fallbackText_ = text;
    input_->waitForClipboardRead = send && requireClipboardRead_ && !protectFocus_;
    input_->paste(text, send && protectFocus_);
}
} // namespace kol
