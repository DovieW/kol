#include "insertion.h"
#include <QClipboard>
#include <QGuiApplication>
#include <utility>
namespace kol {
using Failure = DesktopInput::Failure;
Insertion::Insertion(std::unique_ptr<DesktopInput> input) : input_(std::move(input)) {
    connect(input_.get(), &DesktopInput::changed, this, &Insertion::changed);
    connect(input_.get(), &DesktopInput::pasted, this, [this](bool accepted, const QString& warning) {
        const auto token = std::exchange(token_, 0);
        if (!token)
            return;
        QString notice = warning;
        const bool enterOnly =
            send_ && notice.isEmpty() &&
            (!accepted ||
             (checkTarget_ && ((contextValid && !contextValid()) || !input_->sameTarget())) ||
             !input_->enter());
        if (enterOnly)
            notice = "Enter was not sent. Check the destination before sending.";
        failure_ = enterOnly ? Failure::EnterUnconfirmed : input_->failure();
        emit finished(token, notice, enterOnly);
    });
}
void Insertion::mark(bool maySend) {
    cancel();
    contextValid = {};
    input_->kolFocused = {};
    if (protectFocus_ || maySend)
        input_->mark();
    else
        input_->markFocused();
}
void Insertion::deliver(quint64 token, const QString& text, bool send, bool automaticEnter,
                        std::function<bool()> kolFocused, std::function<bool()> destination) {
    if (kolFocused && kolFocused()) {
        failure_ = Failure::KolFocused;
        emit finished(token, "Kol has focus. Paste paused.");
        return;
    }
    mark(send || automaticEnter);
    input_->kolFocused = std::move(kolFocused);
    contextValid = std::move(destination);
    if (automaticEnter && !protectFocus_ && (!contextValid || !contextValid())) {
        automaticEnter = send = false;
        emit automaticEnterSkipped();
    }
    paste(token, text, send, automaticEnter);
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
    if (revoked_ || token_ || pasteMode == "copy" || (checkTarget_ && contextValid && !contextValid()))
        return false;
    input_->mark();
    return input_->enter();
}
void Insertion::cancel() {
    token_ = 0;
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
    // Keep both manual and automatic submit on their existing guarded paths.
    if (token && !token_ && !text.trimmed().isEmpty() && !protectFocus_ && !send && !automaticEnter) {
        token_ = token;
        send_ = false;
        if (input_->pasteFocused(text))
            return;
        token_ = 0;
    }
    // Mark the current destination when delivery starts. Only request a text
    // readback for protected delivery or an automatic site/app rule. A user
    // pressing Stop and Send need not have an editor that exposes its text.
    const bool confirm = protectFocus_ || automaticEnter;
    if (!token || token_ || text.trimmed().isEmpty() || (confirm && contextValid && !contextValid()) ||
        !input_->sameTarget()) {
        failure_ = !token || token_ || text.trimmed().isEmpty() ? Failure::InvalidRequest
                                                               : Failure::DestinationChanged;
        emit finished(token, "No paste. Focus changed or the destination could not be verified.");
        return;
    }
    token_ = token;
    checkTarget_ = confirm;
    send_ = send;
    input_->paste(text, send && confirm);
}
} // namespace kol
