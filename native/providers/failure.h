#pragma once
#include <QObject>

namespace kol {
Q_NAMESPACE
// Stored as numeric diagnostic codes. Append new reasons at the end.
enum class ProviderFailure {
    None,
    NoSpeech,
    ConnectionFailed,
    RateLimited,
    AccessDenied,
    Rejected,
    Unavailable,
    Unconfirmed,
    Live,
    Other,
    PreflightFailed,
    BridgeInterrupted,
    ConnectionLost,
    ServerError,
    InvalidResponse,
    BudgetExceeded,
    BudgetIdentity,
    MissingKey,
    WalletError
};
Q_ENUM_NS(ProviderFailure)
inline bool unconfirmed(ProviderFailure failure) {
    return failure == ProviderFailure::Unconfirmed || failure == ProviderFailure::BridgeInterrupted ||
           failure == ProviderFailure::ConnectionLost || failure == ProviderFailure::ServerError ||
           failure == ProviderFailure::InvalidResponse;
}
} // namespace kol
