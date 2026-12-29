# Kol organization settings

Run one small Linux container to give everyone the same work gateway and suggested dictation and cleanup models. Change a few values in `.env` to roll out a new domain or model. People keep their own profiles, rules, shortcuts and model choices.

## Start with Docker Compose

On a Linux host with Docker Compose, verify the approved `kol-config-*.tar.gz` against the release checksums. Extract it in an empty directory.

```sh
tar -xzf kol-config-*.tar.gz
cd kol-config-*/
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

A plain request returns the organization name, gateway and model lists. Clients that request [feature policy](#feature-policy) also receive the effective switches. Anyone who can reach the endpoint can read those defaults. The optional [managed work key](#managed-work-key) requires an authenticated proxy. Audio and text always go directly from Kol to the configured gateway.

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

To rotate, change `KOL_GATEWAY_KEY`, rerun `docker compose up -d --wait` and allow clients to refresh before retiring the old key. Use **Check now** for an immediate update. Failed checks preserve the previous settings and key. Clients that receive feature policy keep sync enabled. Older unmanaged clients can pause sync. Removing access to the service or clearing the two variables leaves previously distributed keys on devices. Revoke old keys at the gateway.

## Feature policy

The same service returns managed features through `GET /v1/config`. A new client
sends `X-Kol-Features: 1`. Older clients keep their original response shape
and cannot enforce restrictions. Upgrade the service first, then require the
new client on managed computers. Keep this endpoint and user-specific responses
out of intermediary caches.

| Key | Managed default | Effect |
|---|---|---|
| `featureMeetings` | Off | Meeting recorder and library |
| `featureYouTube` | Off | YouTube jobs, requires separate workbench |
| `featureFiles` | Off | Local file jobs, requires separate workbench |
| `featureMods` | Off | Desktop Mods provider integration |
| `featureCli` | Off | General local command access, including history |
| `featureShared` | Local | Shared workbench records |
| `featureCleanup` | Local | AI cleanup controls |
| `featureRules` | Local | Application and site rules |
| `featureScreenshots` | Local | Availability of screenshot context. Capturing still requires local opt-in. |
| `featureBrowser` | Local | Browser integration. Extension installation is separate. |

Use `KOL_FEATURE_POLICY` in the service's private `.env`. Set `defaults`
for all accounts. A `users` entry overrides individual keys for one
authenticated account. Each value is a JSON Boolean. For example, this
configuration disables Meetings globally and grants Meetings and CLI access
to one account.

```dotenv
KOL_FEATURE_POLICY='{"defaults":{"featureMeetings":false},"users":{"editor":{"featureMeetings":true,"featureCli":true}}}'
```

Use lowercase account identifiers. The service rejects unknown switches,
invalid values and account overrides without managed authorization.
The proxy must authenticate the caller, **strip incoming `X-Kol-User`
and `Authorization`**, set exactly one `X-Kol-User` from the authenticated
identity and supply the configured bearer token upstream. Forward
`X-Kol-Features` and `X-Kol-Managed-Key`. A device-only proxy without a
verified user must omit the user header. It receives global defaults.
Never trust a client-provided account, gateway customer ID or reporting ID
for feature grants.

Recreate the service with `docker compose up -d --wait` after editing the
file. Verify the response for a default and an authorized test account
through the proxy without requesting the managed key. Confirm that a direct
request with no proxy token cannot obtain a user grant. Use test credentials
and avoid logging response bodies. Policy applies after the next successful
idle refresh. The client retains the last accepted policy while offline.
Local flags cannot supersede a managed setting through the supported UI or
CLI. Protect the gateway independently.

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

Kol checks shortly after startup and every 15 minutes when idle. It defers changes during recordings and processing. If a check fails, Kol keeps the last saved settings and tries again in five minutes. **Check now** on the work provider requests a refresh. **Sync organization settings** stays enabled while feature policy applies. A client without policy may pause sync and keep the local copy. With Kol running and `featureCli` enabled, these commands report the current session's status and request an immediate refresh.

```sh
kol organization status --json
kol organization refresh --json
```

The work provider follows the service’s name, gateway, offered models and optional managed key. Global model selections that still follow a suggestion move to its next value. Choosing an alternative keeps that model even if it later becomes the default. **Use defaults** resumes following both suggestions. Explicit profiles, app rules, site rules and personal providers remain intact. Keep old aliases available on your gateway if people still rely on them. Files, YouTube and the terminal workbench have separate provider settings.

On a device with a required configuration URL, the administrator must remove that policy before disconnecting. For a voluntary enrollment, switch remaining references to a different provider and remove the work provider in AI providers. Delete its key first if you want to clear the local wallet entry. To stop the service, run `docker compose down`.

## Managed enrollment and releases

A Windows setup with `-ConfigUrl` can finish while the service is unavailable. Kol saves the enrollment request, keeps any current Kol providers and waits for the work provider on a new installation. Setup skips Kolboo credentials in this mode. The user can retry in **AI providers**. Cancellation is available for voluntary enrollment. Running the same command again also retries. A gateway key supplied during an outage stays in a separate entry in the local credential store until enrollment succeeds. Canceling removes the staged entry. An explicit `-NoIdentity` takes effect immediately even while waiting.

Forward `GET /v1/updates` on the same HTTPS origin to port 8787. This separate endpoint keeps the five-field configuration compatible with older clients. Clients obtain their own installers from the release source. The service only supplies policy.

```dotenv
KOL_UPDATE_MINIMUM=4.3.0
KOL_UPDATE_RECOMMENDED=4.3.0
KOL_UPDATE_CHANNEL=stable
KOL_UPDATE_ROLLOUT=25
KOL_UPDATE_PAUSED=false
```

Use plain three-part versions. Leave versions empty to remove targets. Leave the channel empty to keep each user's choice, or choose `stable` or `preview`. A percentage from 0 to 100 selects a stable group of installations. Change it gradually and inspect **Releases** between steps. A minimum prompts the user to update and prioritizes idle updates. People can continue dictating. Use the [release guide](../docs/release-management.md) for rollout and rollback behavior. Recreate the service after editing `.env`.

## Optional dashboard

Set a database path and a separate random bearer token of 32–256 URL-safe characters in the private `.env`. Use a tool such as `openssl rand -hex 32` to generate the token. Compose persists SQLite in the `kol-stats` volume. Back up the database before upgrading. Keep the volume when stopping the stack. Leaving `KOL_STATS_DB` empty disables reports and the dashboard.

```dotenv
KOL_STATS_DB=/data/stats.sqlite3
KOL_STATS_TOKEN=replace-with-a-dedicated-random-token
KOL_ADMIN_PORT=8788
```

After `docker compose up -d --build --wait`, expose only the following POST routes through the authenticated HTTPS proxy to the client port (8787). Authorize and rate-limit each caller first, overwrite `Authorization` with `Bearer <KOL_STATS_TOKEN>` on these routes and disable body and token logging. Keep the stats and configuration tokens separate. The desktop never needs the proxy tokens.

| Client route | Maximum body | Contents |
| --- | ---: | --- |
| `POST /v1/health` | 32 KiB | Installation health and work usage snapshots |
| `POST /v1/diagnostics` | 8 KiB | Up to 20 coded errors per batch |
| `POST /v1/stats` | 256 bytes | Legacy work dictation totals |

### Connect from an administrator's computer

The read-only dashboard and JSON endpoints run on a second listener. Compose publishes it only on the Docker host's loopback interface. Keep the Compose network private to trusted containers and exclude port 8081 from the reverse proxy. Anyone with local access to the port can read the dashboard. Control access with host accounts and SSH.

```sh
ssh -N -L 127.0.0.1:8788:127.0.0.1:8788 admin@config.example.org
```

Visit [localhost:8788](http://127.0.0.1:8788) while the tunnel is open. For scripts, use the same tunnel.

```sh
curl -fsS 'http://127.0.0.1:8788/api/overview?days=30'
curl -fsS 'http://127.0.0.1:8788/api/people?days=7&q=alex'
curl -fsS 'http://127.0.0.1:8788/api/releases?days=90'
curl -fsS 'http://127.0.0.1:8788/api/errors?days=7'
```

**Overview** shows work usage, time saved at 50 WPM, reliability and timing trends in UTC. **People** shows accounts, installations and last contact. **Releases** shows installed versions, update results and policy. **Errors** shows recent events. The statistics are client supplied. Use the gateway's accounting for billing.

### What is sent

Kol enables health and aggregate sharing for new managed setups over HTTPS. A setup rerun preserves prior choices. Use `-Sharing Off` during rollout to opt out, or change sharing in **Dictation stats**. Diagnostic reporting has its own switch. Turning sharing off stops future reports. The service retains data it already received.

Health includes a random installation ID, optional account and organization IDs, OS, version, revision, rollout cohort, channel and status codes for updates, enrollment, credentials, microphone and shortcuts. `-NoIdentity` omits account attribution. Reports exclude hostnames, audio, screenshots, transcripts, keys and the names of apps, sites and microphones. The client sends work counts, durations and latency buckets in daily snapshots. A newer sequence replaces the earlier snapshot, so resending it cannot double the totals. Older clients can still submit legacy daily totals. The server prunes usage snapshots older than a year on write. Inventory and legacy totals persist until removed by an administrator.

### LiteLLM budgets

To show gateway spend in **People**, set `KOL_LITELLM_ADMIN_URL` to the HTTPS base URL of the LiteLLM proxy and `KOL_LITELLM_ADMIN_KEY` to a separate server-side credential with read access to customer information. Never distribute this credential to clients. The server uses [customer member information](https://docs.litellm.ai/docs/proxy/customer_management/track-customer-spend) for organization members and [customer information](https://docs.litellm.ai/docs/proxy/cost_tracking) for classic IDs. It caches lookups for five minutes. The budget belongs to the gateway's billing period, independent of the dashboard date range. Missing configuration, missing identity, mismatched accounts and failed lookups show unavailable. Kol never estimates spend from word counts.

### Error reports

Errors include the version and revision that recorded each event. Older events can have unknown versions. When a user sends a batch manually, the service labels it separately and keeps repeated events. Older clients can still submit a batch-level version. The optional reporter is the submitting user's organization account. Treat it as a label only.

Delivery context can include the shortcut, stop action, mode, focus setting, retry, last stage and focus check. `clipboard` means Kol prepared text, `dispatch` means Windows accepted Ctrl+V, `enter` marks an Enter attempt and `entered` means Windows accepted the keystroke. The destination can still miss a keystroke. The service prunes errors older than 30 days and keeps at most 10,000 on write. Restrict database access to support administrators.
