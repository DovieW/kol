#include <atspi/atspi.h>
#include "focus.h"
#include <QCoreApplication>

namespace kol {
namespace {
constexpr auto eventName = "object:state-changed:focused";
void drop(AtspiAccessible*& object) {
    if (object)
        g_object_unref(object);
    object = nullptr;
}
} // namespace
struct Focus::Impl {
    AtspiEventListener* listener = nullptr;
    AtspiAccessible* current = nullptr;
    AtspiAccessible* saved = nullptr;
    quint64 serial = 0;
    quint64 marked = 0;
    int caret = -1;
    static void changed(AtspiEvent* event, gpointer data) {
        auto* state = static_cast<Impl*>(data);
        if (event->detail1 && state->current != event->source) {
            drop(state->current);
            state->current = static_cast<AtspiAccessible*>(g_object_ref(event->source));
            ++state->serial;
        } else if (!event->detail1 && state->current == event->source) {
            drop(state->current);
            ++state->serial;
        }
        g_boxed_free(atspi_event_get_type(), event);
    }
    ~Impl() {
        if (listener) {
            atspi_event_listener_deregister(listener, eventName, nullptr);
            g_object_unref(listener);
        }
        drop(current);
        drop(saved);
    }
};
Focus::Focus() : p_(std::make_unique<Impl>()) {
}
Focus::~Focus() = default;
quint64 Focus::serial() const {
    return p_->serial;
}
void Focus::listen() {
    if (p_->listener || atspi_init() == 2)
        return;
    atspi_set_timeout(120, 250);
    p_->listener = atspi_event_listener_new(Impl::changed, p_.get(), nullptr);
    if (!atspi_event_listener_register(p_->listener, eventName, nullptr)) {
        g_object_unref(p_->listener);
        p_->listener = nullptr;
    }
}
void Focus::mark() {
    drop(p_->saved);
    p_->marked = p_->serial;
    p_->caret = -1;
    if (p_->current)
        p_->saved = static_cast<AtspiAccessible*>(g_object_ref(p_->current));
}
bool Focus::unchanged() const {
    return p_->marked == p_->serial && p_->current == p_->saved;
}
bool Focus::sameEditor() const {
    return p_->saved && p_->current == p_->saved && !password();
}
bool Focus::valid() const {
    if (!unchanged() || !p_->saved)
        return false;
    auto* states = atspi_accessible_get_state_set(p_->saved);
    if (!states)
        return false;
    bool focused = atspi_state_set_contains(states, ATSPI_STATE_FOCUSED) &&
                   !atspi_state_set_contains(states, ATSPI_STATE_DEFUNCT);
    g_object_unref(states);
    return focused &&
           atspi_accessible_get_process_id(p_->saved, nullptr) != QCoreApplication::applicationPid();
}
AtspiRole role(AtspiAccessible* target) {
    return target ? atspi_accessible_get_role(target, nullptr) : ATSPI_ROLE_INVALID;
}
bool Focus::password() const {
    return role(p_->saved) == ATSPI_ROLE_PASSWORD_TEXT ||
           (p_->current != p_->saved && role(p_->current) == ATSPI_ROLE_PASSWORD_TEXT);
}
bool Focus::terminal() const {
    return role(p_->saved) == ATSPI_ROLE_TERMINAL;
}
void Focus::prepare() {
    p_->caret = -1;
    if (!valid() || password())
        return;
    if (auto* text = atspi_accessible_get_text_iface(p_->saved)) {
        if (atspi_text_get_n_selections(text, nullptr) == 0)
            p_->caret = atspi_text_get_caret_offset(text, nullptr);
        g_object_unref(text);
    }
}
bool Focus::confirmed(const QString& value) const {
    if (p_->caret < 0 || !valid() || password())
        return false;
    auto* text = atspi_accessible_get_text_iface(p_->saved);
    if (!text)
        return false;
    const auto after = atspi_text_get_caret_offset(text, nullptr);
    bool match = false;
    // Read back only the range occupied by this paste, never surrounding text.
    if (after - p_->caret == value.toUcs4().size()) {
        auto* added = atspi_text_get_text(text, p_->caret, after, nullptr);
        match = added && QString::fromUtf8(added) == value;
        g_free(added);
    }
    g_object_unref(text);
    return match && unchanged();
}
bool Focus::direct(const QString& value) {
    if (p_->caret < 0 || !valid() || password() || terminal())
        return false;
    auto* field = atspi_accessible_get_editable_text_iface(p_->saved);
    if (!field)
        return false;
    const auto encoded = value.toUtf8();
    const bool accepted =
        atspi_editable_text_insert_text(field, p_->caret, encoded.constData(), encoded.size(), nullptr);
    g_object_unref(field);
    return accepted;
}
} // namespace kol
