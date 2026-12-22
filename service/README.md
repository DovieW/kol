# Kol organization settings

Run one small Linux container to give everyone the same work gateway and suggested dictation and cleanup models. Change a few values in `.env` to roll out a new domain or model. People keep their own profiles, rules, shortcuts and model choices.

## Start with Docker Compose

On a Linux host with Docker Compose, download the service archive from the Kol release.

```sh
curl -fLO https://github.com/DovieW/kol/releases/download/v4.2.5/kol-config-4.2.5.tar.gz
tar -xzf kol-config-4.2.5.tar.gz
cd kol-config-4.2.5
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

**Keep this file free of secrets.** Anyone who can reach the endpoint can read the organization name, gateway and model lists. The service has no database, user accounts or API keys. It serves a single JSON document from memory. Audio, text and the work key go directly from Kol to the configured gateway when using that provider.

```sh
docker compose up -d --build --wait
docker compose ps
curl -fsS http://127.0.0.1:8787/v1/config
```

The build runs the Go tests in Docker. The final image contains one static binary running as a non-root user with a read-only filesystem. Compose binds the service to the host's loopback interface. Use your existing HTTPS reverse proxy on that host to forward `https://config.example.org/v1/config` to `http://127.0.0.1:8787/v1/config`. For a proxy running inside Docker, attach it to the same network and forward to `http://kol-config:8080/v1/config`. Health checks use `GET /healthz`. Limit access to your work network if these defaults are internal.

Use a stable configuration domain you control. Kol trusts that service to choose the gateway receiving the work key and dictation. Only use HTTPS for remote clients. Supply the final URL directly, since Kol rejects redirects, credentials in URLs, query strings, fragments and non-JSON responses. HTTP on loopback is available for local tests.

## Connect a computer

Use Kol 4.2.5 or later. Under **Settings → AI providers → Connect an organization**, enter `https://config.example.org`, confirm the domain and save the work provider's API key. Choose **Use defaults** to follow the suggestions globally, or select a specific model in Dictation or Cleanup. Connecting through the UI keeps your current providers selected until you choose.

For a Windows rollout, replace the example URL and run this as the person using Kol.

```powershell
& ([scriptblock]::Create((irm -UseBasicParsing https://raw.githubusercontent.com/DovieW/kol/v4.2.5/install.ps1))) -ConfigUrl 'https://config.example.org' -PromptKey -Cleanup On -Org 'staff'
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

Only the work provider's name, gateway and offered models follow the service. Global model selections that still follow a suggestion move to its next value. Choosing an alternative keeps that model even if it later becomes the default. **Use defaults** resumes following both suggestions. Explicit profiles, app rules, site rules and personal providers remain intact. Keep old aliases available on your gateway if people still rely on them. Files, YouTube and the terminal workbench have separate provider settings.

To disconnect, switch any remaining references to a different provider and remove the work provider in AI providers. Delete its key first if you want to clear the local wallet entry. To stop the service, run `docker compose down`.
