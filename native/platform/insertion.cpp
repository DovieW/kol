#include "insertion.h"
#include <utility>
namespace kol {
Insertion::Insertion(std::unique_ptr<DesktopInput> input) : input_(std::move(input)) {
    connect(input_.get(), &DesktopInput::changed, this, &Insertion::changed);
    connect(input_.get(), &DesktopInput::pasted, this, [this](bool accepted, const QString& warning) {
        const auto token = std::exchange(token_, 0);
        if (!token)
            return;
        QString notice = warning;
        if (send_ && notice.isEmpty() &&
            (!accepted || (contextValid && !contextValid()) || !input_->sameTarget() || !input_->enter()))
            notice = "Enter was not sent. Check the destination before sending.";
        emit finished(token, notice);
    });
}
void Insertion::mark() {
    cancel();
    contextValid = {};
    input_->mark();
}
void Insertion::cancel() {
    token_ = 0;
    input_->cancel();
}
void Insertion::paste(quint64 token, const QString& text, bool send) {
    if (token && !token_ && !text.trimmed().isEmpty() &&
        (pasteMode == "simple" || pasteMode == "copy")) {
        token_ = token;
        const bool copyOnly = pasteMode == "copy" || (contextValid && !contextValid());
        send_ = send && !copyOnly;
        if (input_->simplePaste(text, copyOnly))
            return;
        token_ = 0;
    }
    if (!token || token_ || text.trimmed().isEmpty() || (contextValid && !contextValid()) ||
        !input_->sameTarget()) {
        emit finished(token, "No paste. Focus changed or the destination could not be verified.");
        return;
    }
    token_ = token;
    send_ = send;
    input_->paste(text, send);
}
} // namespace kol
