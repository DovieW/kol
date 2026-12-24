# Kol organization settings

Run one small Linux container to give everyone the same work gateway and suggested dictation and cleanup models. Change a few values in `.env` to roll out a new domain or model. People keep their own profiles, rules, shortcuts and model choices.

## Start with Docker Compose

On a Linux host with Docker Compose, download the service archive from the Kol release.

```sh
curl -fLO https://github.com/DovieW/kol/releases/download/v4.2.22/kol-config-4.2.22.tar.gz
tar -xzf kol-config-4.2.22.tar.gz
cd kol-config-4.2.22
cp .env.example .env
```

If you already have the Kol source, use its `service` directory and copy `.env.example` there. Edit `.env` before starting the service.

```dotenv
KOL_ORG_NAME=Example Company
KOL_GATEWAY_URL=https://gateway.example.org/v1
KOL_SPEECH_MODEL=team-voice,team-fast
KOL_CLEANUP_MODEL=team-text
KOL_CONFIG_PORT=8787
```

The first alias in each comma-separated list is the suggested model. Use names your OpenAI-compatible gateway accepts. The dictation list needs at least one alias. An empty cleanup list leaves an existing cleanup recommendation in place and supplies no cleanup model on first setup. Each list accepts up to 64 unique aliases. `KOL_CONFIG_PORT` stays on the host.

By default the service distributes only the name, gateway and model lists. Anyone who can reach the endpoint can read those defaults. The optional [managed work key](#managed-work-key) requires an authenticated proxy. Audio and text always go directly from Kol to the configured gateway.

```sh
docker compose up -d --build --wait
docker compose ps
curl -fsS http://127.0.0.1:8787/v1/config
```

The build runs the Go tests in Docker. The final image contains one static binary running as a non-root user with a read-only filesystem. Compose binds the service to the host's loopback interface. Use your existing HTTPS reverse proxy on that host to forward `https://config.example.org/v1/config` to `http://127.0.0.1:8787/v1/config`. For a proxy running inside Docker, attach it to the same network and forward to `http://kol-config:8080/v1/config`. Health checks use `GET /healthz`. Limit access to your work network if these defaults are internal.

Use a stable configuration domain you control. Kol trusts that service to choose the gateway receiving the work key and dictation. Only use HTTPS for remote clients. Supply the final URL directly, since Kol rejects redirects, credentials in URLs, query strings, fragments and non-JSON responses. HTTP on loopback is available for local tests.

## Managed work key

**Use Kol and the organization service at version 4.2.8 or later.** Leave both optional variables empty to continue using locally supplied keys.

1. Protect the HTTPS route with a reverse proxy that verifies the device or user on every request, for example through your organization's authenticated VPN. Kol cannot follow browser login redirects. Keep the container port private.
2. Generate a separate random proxy token locally with `openssl rand -hex 32`. Set `KOL_CONFIG_TOKEN` to that value and `KOL_GATEWAY_KEY` to a model-restricted LiteLLM virtual key in the service's private `.env`. Use `chmod 600 .env`. Keep the LiteLLM admin key out of Kol. Docker administrators can read the container environment.
3. **Only after authorizing the caller**, have the proxy overwrite the upstream `Authorization` header with `Bearer <KOL_CONFIG_TOKEN>`. Preserve the client's `X-Kol-Managed-Key` header. Disable caching and credential or body logging. Injecting the token for every visitor on a public route would expose the key.
4. Run `docker compose up -d --build --wait`. A plain GET still returns defaults only. A request with `X-Kol-Managed-Key: 1` gets HTTP 403 without valid authorization. With authorization it includes the key. Never print this response to a log.
5. From an authorized device, preview with `kol setup --config-url https://config.example.org --organization staff --import none --json`. Check for `"managedKey":true`. The preview does not write a key. To enroll an installed client run

```sh
kol setup --config-url https://config.example.org --organization staff --import none --apply --restart
```

For Windows with a matching build, use `-ConfigUrl 'https://config.example.org' -Org staff -Cleanup On` on the installer. Omit `-PromptKey` and `-Key`. The organization alias enables [LiteLLM customer budgets](../docs/litellm.md) using each person's system username. For enrollment through Settings, enable **LiteLLM budgets → Organization member** separately. Kol never stores budget amounts in this service.

A successful sync replaces the work key in the system wallet, including a previously entered key for that organization. Personal providers are separate. Anyone authorized to download the key can copy it. Client-supplied usernames are for accounting and can be changed. For strict per-person enforcement, verify identity at the gateway.

To rotate, change `KOL_GATEWAY_KEY`, rerun `docker compose up -d --wait` and allow clients to refresh before retiring the old key. Use **Check now** for an immediate update. Failed checks preserve the previous settings and key. Pausing sync stops updates. Removing access to the service or clearing the two variables leaves previously distributed keys on devices. Revoke old keys at the gateway.

## Connect a computer

For defaults alone, use Kol 4.2.7 or later. Under **Settings → AI providers → Connect an organization**, enter `https://config.example.org`, confirm the domain and save the work provider’s API key if your organization does not supply it. Choose **Use defaults** to follow the suggestions globally, or select a specific model in Dictation or Cleanup. Connecting through the UI keeps your current providers selected until you choose.

For a Windows rollout, replace the example URL and run this as the person using Kol.

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -ConfigUrl 'https://config.example.org' -PromptKey -Cleanup On -Org 'staff'
```

This runs the normal Windows setup, including the one-time Kolboo import and disabling Kolboo at sign-in. Add `-Import None -KeepKolboo` to skip both. `-ConfigUrl` supplies the gateway and model aliases. Omit `-Cleanup On` to keep the cleanup switch as it is. Omit `-Org` for classic LiteLLM customer IDs or use `-NoIdentity` for a gateway without customer tracking. The alias in `-Org` is a LiteLLM budget setting, separate from the display name in `.env`.

On an installed desktop, preview without writing any settings, then supply the gateway key on standard input to apply. The second example uses Bash.

```sh
kol setup --config-url https://config.example.org --import none --no-identity --json
read -rsp 'Work gateway key: ' work_key
printf '%s\n' "$work_key" | kol setup --config-url https://config.example.org --import none --no-identity --key-stdin --apply --restart
unset work_key
```

The CLI selects the suggested models in Global settings on first enrollment. Without a cleanup suggestion it switches cleanup off on first enrollment. A later run with the same URL reuses the work key unless you supply a replacement. The work key is separate from any personal key, even for the same gateway. Keep a gateway key valid at the new gateway when moving domains, or replace it on the clients. Only one organization can be connected at a time.

## Change defaults

Edit `.env`, then run

```sh
docker compose up -d --wait
curl -fsS http://127.0.0.1:8787/v1/config
```

Compose recreates the service with the new environment. Use `docker compose logs kol-config` if startup fails. Restore the previous values in `.env` and repeat the command to roll back.

Kol checks shortly after startup and every 15 minutes when idle. It defers changes during recordings and processing. If a check fails, Kol keeps the last saved settings and tries again in five minutes. **Check now** and **Sync organization settings** on the work provider let a user refresh or pause. Pausing keeps the local copy. With Kol running, these commands report the current session's status and request an immediate refresh.

```sh
kol organization status --json
kol organization refresh --json
```

The work provider follows the service’s name, gateway, offered models and optional managed key. Global model selections that still follow a suggestion move to its next value. Choosing an alternative keeps that model even if it later becomes the default. **Use defaults** resumes following both suggestions. Explicit profiles, app rules, site rules and personal providers remain intact. Keep old aliases available on your gateway if people still rely on them. Files, YouTube and the terminal workbench have separate provider settings.

To disconnect, switch any remaining references to a different provider and remove the work provider in AI providers. Delete its key first if you want to clear the local wallet entry. To stop the service, run `docker compose down`.

## Optional work dictation statistics

The desktop stats page reads local history. To also record aggregate usage
in SQLite, set `KOL_STATS_DB=/data/stats.sqlite3` and a separate
`KOL_STATS_TOKEN` (32–256 URL-safe characters) in the private service
environment. Compose persists the database in the kol-stats volume.
With the database path unset the endpoint is disabled.

Route `POST /v1/stats` through the authenticated reverse proxy. Authorize
and rate-limit the caller first, then overwrite Authorization with the
stats bearer token on that route only. Keep request bodies out of logs.
The stats token must never authorize the configuration endpoint.

Each user can enable sharing in Dictation stats while organization sync is
active. New completed work dictations with retained text send a word count
and duration over HTTPS. The service increments a UTC day in
`daily_stats(day_utc, dictations, words, audio_ms)`. There is no dashboard
or read API. No history is backfilled. Reports are best effort and client
supplied, so use gateway accounting for billing. Daily totals persist until
an administrator removes them. Turning sharing off stops new reports.

### Error reports

Use the same database and dedicated stats token described above. Expose
only POST /v1/diagnostics via the trusted proxy, replace Authorization
with the stats bearer token, limit bodies to 4096 bytes and disable
request logging. Clients send up to 20 errors per request. The service
accepts timestamps, known event and reason codes, version, OS, optional delivery
context and an optional batch-level `reporter` (ASCII account ID, 1–128
characters matching `[A-Za-z0-9_.@+-]+`). This is the current sender's
organization username or custom ID, including for manually resent events.
It is client supplied. Never use it for authentication or billing.
Older clients and clients without a supported identity leave it blank.
Restrict database access to support administrators. The slash-separated fields identify the Kol shortcut,
stop action, delivery mode, focus setting, retry, last stage and focus check.
`clipboard` means Kol prepared text, `dispatch` means Windows accepted Ctrl+V,
`enter` indicates an Enter attempt and `entered` indicates Windows accepted
the keystroke. Delivery to the target editor is unconfirmed by these events.
It prunes rows older than 30 days and keeps the latest 10,000 on write.
A manual submission can repeat previously reported errors. Inspect locally
with SQLite, for example

```sql
SELECT datetime(occurred / 1000, 'unixepoch'), NULLIF(reporter, ''), version, platform, event, reason, context
FROM errors ORDER BY rowid DESC LIMIT 50;
```
