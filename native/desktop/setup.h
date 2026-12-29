#pragma once
#include <QJsonObject>
#include <QStringList>
namespace kol {
inline constexpr char setupHelp[] = R"(kol setup [options] [--apply] [--json]
Preview by default. Applying requires an idle Kol. Use --restart to quit
safely, apply, then launch the installed desktop and verify its response.

  --gateway URL       Use this direct provider instead of importing providers
  --diagnostics MODE  Organization error reports (auto preserves opt-out, on enables, off disables)
  --optional-config   Continue local setup if downloading organization settings fails
  --config-url URL    Follow a trusted organization's gateway and default models
                      Preview checks for a managed key without saving it. Replaces --gateway
  --key-stdin         Read a gateway key on apply. Omit for a managed key
  --name LABEL        Display name for the gateway
  --speech MODEL      Speech model alias (default gpt-transcribe)
  --text MODEL        Cleanup model alias. Omit to disable cleanup with a gateway
  --cleanup MODE      keep, on or off
  --organization NAME LiteLLM organization alias (default classic customer)
  --customer-id ID    Override the system username
  --no-identity       Omit LiteLLM identity headers
  --network-proxy MODE  auto (import), keep, direct, system or HTTP/SOCKS5 URL
  --proxy-bypass LIST   Comma-separated exceptions for a manual network proxy
  --import MODE       auto (once), all, settings, history or none
  --from DIR          Kolboo data folder (default this user's local folder)
  --no-audio          Skip recording files
  --providers MODE    auto, import, keep or gateway. Provider keys stay in Kolboo
  --disable-kolboo    Force-stop Kolboo and disable its Windows login entry
                      after a verified restart. Requires --restart when applying
  --wait-seconds N    Confirm exit after force-stop (1-3600 seconds, 0 uses 5)
  --startup-method MODE  keep, native or gitbash (Windows)
  --start-at-login MODE  keep, on or off (Windows)
  --restart           Start a fresh desktop after applying settings
  --update-on-startup MODE  keep, on or off (requires automatic updates)
  --show-at-login MODE   keep, on or off for login and setup restart (Windows)
  --cli MODE             keep, on or off. Organization policy takes priority.
  --close-to-tray MODE   keep, on or off
  --show              Open the window once with --restart
  --stop              Quit an idle Kol for an upgrade, used alone
)";
QJsonObject runSetup(const QString& root, const QString& desktop, const QStringList& args);
} // namespace kol
