# Set up Kol on Windows

Run the command once in **Windows PowerShell 5.1 or PowerShell 7** as the
person who will use Kol. Rerun it to update, restart and check startup settings.
For an IT rollout use the [managed deployment guide](managed-deployment.md).
The deployment agent can run the native installer directly.

| Option | Result |
|---|---|
| `-InstallScope Auto` | Default. A fresh installation uses Program Files. An existing per-user copy keeps its scope unless a machine copy also exists. |
| `-InstallScope Machine` | Use Program Files. The installer must be signed and requires elevation. Configuration stays in the signed-in user's account. |
| `-InstallScope User` | Use a per-user folder without elevation. Endpoint controls may block execution. |
| `-PublisherThumbprint` | Require the approved signing certificate. An HKLM policy pin takes precedence. The signed release script includes the expected signer for fresh installations. |
| `-Cli On` or `-Cli Off` | Set general command line access when permitted. It starts off. |

Use the manual installer to choose scope interactively. An existing installation
may retain its previous scope. Verify the source and signer before executing a
downloaded script. The download-and-run examples below execute code from the
release site without independently authenticating the script. For managed
installations, distribute the approved, signed package through IT.

## Use a shared configuration service

For a team that changes gateways or models, run the [Linux Compose service](../service/README.md).
Give staff its HTTPS URL. The service can choose where each computer sends
its work key and dictation. Only connect a domain you trust.

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -ConfigUrl 'https://config.example.org' -PromptKey -Org staff -Cleanup On
```

With [managed work keys](../service/README.md#managed-work-key), omit `-PromptKey` and `-Key`.

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -ConfigUrl 'https://config.example.org' -Org staff -Cleanup On
```

Use `-Org staff` for LiteLLM customer budgets, replacing `staff` with your alias.
Managed keys require Kol and the service at version 4.2.8 or later and an authenticated proxy.

Use `-ConfigUrl` in place of `-Gateway`, `-Name`, `-Speech` and `-TextModel`.
First enrollment selects the work models globally and skips provider import.
Profiles, rules and other providers stay intact. Later runs can omit
`-PromptKey` to reuse the work key. `-Org` is optional and chooses a
LiteLLM organization for billing. Omit `-Cleanup On` for speech only.
The normal Kolboo migration and startup options below still apply.

If the download fails or access is denied, the Windows installer
finishes local setup and shows a yellow warning (`setup.configWarning` in
JSON output). Existing providers stay in place. Kol 4.3.0 remembers the work request and retries on launch and every five
minutes while idle. Fresh installs wait for enrollment. With `-ConfigUrl`,
setup skips Kolboo providers and keys even if the service is unavailable.
Other eligible imports and the normal Kolboo shutdown still run. A supplied
key stays in a separate credential store entry until enrollment completes.
Canceling removes the pending key and preserves the active one. If you ask
for cleanup before a model is available, Kol waits for that model too.
**AI providers** shows the pending request and lets you retry.
A user can cancel an optional request. A device-required connection stays active.
You can rerun the command to supply a missing key. Direct CLI setup remains
strict unless you pass `--optional-config`.

After enrollment, Kol checks at startup and every 15 minutes when idle. It keeps
the last working configuration offline. In **Settings → AI providers** you can
check now or restore suggested models. Feature policy requires continuous
sync. Choosing a different model in Dictation or Cleanup keeps your preference
across updates.

## Force a manual restart

Append `-Force` to the manual setup command to stop the installed Kol desktop, window,
CLI and transcription workers in your Windows session without waiting for active work.
**Unsaved dictations, meetings and edits can be lost.** This also restarts Kol when the
version is already current. For upgrades, setup verifies the package before stopping Kol.
Automatic updates reject this switch and continue to wait for idle time.

With diagnostics enabled, managed setup sends coded installation and startup failures
to the organization's HTTPS diagnostics endpoint. Reports can include the configured
account ID, stage, time and version. They exclude exception text, command lines, paths,
audio, transcripts and keys. Use `-Diagnostics Off` with `-ConfigUrl` to opt out.

## Automatic updates on Windows

Program Files installations delegate updates to the deployment system.
See [machine updates](managed-deployment.md#machine-updates). The following
schedule applies to per-user installations with built-in updates enabled.

If you have Kol 4.1.0 or earlier, run the [update command](#update-an-existing-installation)
once. Since 4.2.0, **Settings → Appearance → Startup and updates** is on by
default. Kol checks 15 seconds after launch even when the window is open.
Only an idle tray session can install an update. If Kol is busy or visible,
it retries in 15 minutes. After an idle check, the next check is due in
24 hours or on restart. Turn off **Check for updates at startup** to use
the previous schedule, starting with an idle check after five minutes.

Kol uses the bundled PowerShell helper and the system network settings to
read the release checksums from GitHub or your stable mirror. It only downloads
a newer Windows installer and verifies its SHA-256 before asking the same
tray process to quit. If you open the window or start dictating during the
download, Kol defers installation. When an update succeeds, Kol returns to
the tray without running migration or changing your gateway or startup preferences.

In 4.3.0, use `-UpdateChannel Stable` or `-UpdateChannel Preview` to set
the ongoing channel. `-Preview` chooses a download for this invocation.
See [release management](release-management.md) to stage updates, inspect
the installed build, restore a verified previous version or resume updates.

When IT manages updates or blocks PowerShell, use the signed installer
through the organization's software deployment system.

## Choose how Windows launches Kol

`-Startup On` enables sign-in and `-Startup Off` disables it. Without a flag,
fresh installs enable sign-in and upgrades keep the saved preference. Choose
the launch method separately. Native is the default on a fresh install.
Setup remembers your choice for restarts, even with sign-in disabled.

Fresh installs open the main window after setup and at login. Use
`-ShowWindow First` to open it only on initial setup, or `-ShowWindow Tray`
for background startup. Required onboarding and a previously open window
still appear. `-ShowWindow Always` restores visible startup. Background
updates stay in the tray. Opening Kol manually still shows the window.

Closing the window keeps Kol running by default. Use `-CloseToTray Off`
to make X quit Kol. These preferences are also in Appearance.

To choose interactively before launch, run

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -Startup On -StartupMethod Prompt
```

For a workstation that needs Git Bash, install Git for Windows first and run

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -Startup On -StartupMethod GitBash
```

To switch back to direct launch, run

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -Startup On -StartupMethod Native
```

These flags also work with the gateway command. Change the saved choice in
**Settings → Appearance → Launch and update method**. Setup, sign-in,
automatic update checks and the restart after installation use that
choice. The updated bootstrap also uses the selected method for the first
CLI version check, schema check and setup commands. Older pinned scripts
through 4.2.8 invoke the CLI directly from PowerShell. Omit `-StartupMethod` on later runs to keep your choice.

If you upgrade automatically from 4.2.2, that version starts the update
through PowerShell directly. Once 4.2.4 is running, future checks use your
saved launch method.

With `GitBash`, Git for Windows starts a login shell without a terminal
window. That shell launches Kol or the installed PowerShell update helper.
The installer inherits the helper’s environment. With `Native`, Kol and
Windows PowerShell start directly. If the selected launcher is missing or
a policy blocks the helper, Kol defers the check and shows a message under
**Automatic updates**. Restore the required program or ask your administrator
about the policy.

**Start Kol at login** and **Automatic updates** are independent. For
example, `-Startup Off -StartupMethod GitBash` leaves sign-in off. If automatic
updates are enabled, they still run through Git Bash while Kol is in the tray.

If setup finds a manual Kol tray shortcut in your Windows Startup folder,
Prompt offers to back it up and replace it with one managed entry. For
unattended migration, add `-MigrateStartupShortcut` to confirm. Backups go to
`%LOCALAPPDATA%\Kol\Startup Backup`. Without confirmation setup leaves the
shortcut alone and refuses to create a duplicate when you specify `-Startup On`.
Disabling sign-in and uninstalling only remove Kol's own Run entry.

## Update an existing installation

To keep the current providers, network proxy and startup preferences and skip
all Kolboo actions, finish active work and run

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -Import None -Providers Keep -NetworkProxy Keep -KeepKolboo
```

If Kol is already current, the script skips the download of the installer
and still restarts Kol. A previously open window reopens.

### Switch gateways during an upgrade

Replace the example URL and model aliases. This also works on the current version.

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -Gateway 'https://gateway.example/v1' -Speech 'team-voice' -Text 'team-cleanup' -Cleanup On -PromptKey -Name 'Work' -Import None -NetworkProxy Keep -KeepKolboo
```

A different base URL adds and selects a provider. The same URL updates the
existing provider, even if you change its display name. Supplying a new key
replaces that gateway's key. Other providers and keys remain available.
This also redirects existing provider overrides in profiles, cleanup presets,
app rules and site rules. To add a provider without switching, use
**Settings → AI providers** instead. Omitting `-Text` turns cleanup off.

## Roll out your AI gateway

Replace the URL, model aliases and virtual key in this example.
Use a restricted LiteLLM **virtual key** with access only to the models people
need. Never distribute your gateway's management key.

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -Gateway 'https://gateway.example/v1' -Speech 'team-voice' -Text 'team-cleanup' -Cleanup On -Key 'YOUR_VIRTUAL_KEY'
```

- **Classic customer budgets** use the Windows username. For organization
  members, add `-Org 'staff'` using the exact organization alias. See
  [LiteLLM budgets](litellm.md) for enforcement and accounting caveats.
- **Speech only** needs just `-Gateway`, `-Speech` and a key. Omitting the
  text model switches cleanup off. With a text model, omit `-Cleanup On`
  to preserve the current cleanup choice.
- **Key handling** — Anyone with the command can use the key. The command
  may persist in chat, [PowerShell history](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_history)
  or management logs. Use `-PromptKey` in place of `-Key '…'` to enter it
  privately. Both paths pass the key to Kol on standard input. Kol checks
  the saved key in Windows Credential Manager. Omit the key on subsequent
  runs with the same gateway URL, or supply a new one to rotate it.
- **Distribution** — Review [install.ps1](../install.ps1) before running it.
  The latest release URL retrieves the current stable setup script.
  Each run checks for the latest stable Kol release.

## Choose a build

By default, setup downloads the latest stable Windows installer. It verifies
the installer against the release's `SHA256SUMS` before stopping Kol and
refuses a downgrade. Machine installs verify Authenticode. For an existing
signed install the helper also checks the matching publisher. Pin the first
install to the certificate approved by Security. Downloads receive no gateway key.

Use `-ReleaseUrl 'https://downloads.example.org/kol/releases'` for a trusted
stable mirror. The bootstrap script URL and `-ConfigUrl` remain independent.
The mirror must serve `latest/download/SHA256SUMS` and
`download/vX.Y.Z/kol-X.Y.Z-windows-x64.exe` beneath that URL without
interactive authentication. Anyone controlling both files can distribute
software to users. Use HTTPS without credentials, a query or a fragment.

Successful setup saves the URL in `%LOCALAPPDATA%\Kol\release-url.txt` for
reruns and tray updates in 4.2.9 and later. To switch back, pass
`-ReleaseUrl 'https://github.com/DovieW/kol/releases'`. An explicit
`-Installer` selects the current package independently. Preview builds still
come from public GitHub Actions and cannot be combined with `-ReleaseUrl`.

Setup keeps the two most recently downloaded installer versions in
`%LOCALAPPDATA%\Kol\InstallerCache`. Preview ZIPs have a separate two-version limit.
A rerun still checks the release metadata and verifies the local copy against
the expected SHA-256 before using it. If verification fails, setup downloads
a fresh copy. You can delete this cache without changing settings.

To pin a package, add
`-Installer 'C:\Deploy\kol-<version>-windows-x64.exe' -Sha256 '…'`
using the original filename and its trusted 64-digit SHA-256. An HTTPS
installer URL also works. A pin reinstalls even at the same version.

For development builds, `-Preview` picks the latest successful push to
`master` from Kol's CI
workflow. It retrieves the public Windows archive through
[nightly.link](https://nightly.link/), verifies it against the SHA-256
[digest from GitHub](https://docs.github.com/en/rest/actions/artifacts),
then checks the installed build revision. Use `-InstallScope User` on an
isolated development machine for unsigned CI packages. A configured policy
pin still applies. Machine setup requires an approved, signed release.

## What changes

1. Setup finds the installation for the selected scope, checks for an update and
   installs only if needed. Finish any active work in Kol before updating.
2. Kol checks for Kolboo under `%APPDATA%\com.kolboo.app`.
   Setup immediately force-stops Kolboo for the current user in this Windows
   session, even during recording. **Unsaved recordings may be lost.**
   Use `-KeepKolboo` to leave Kolboo running and preserve its sign-in entry.
3. On the first migration Kol copies compatible preferences, shortcuts,
   spelling hints, transcripts, corrections and recordings. These preferences
   include language, theme, paste or copy mode, paste protection, ready sound,
   overlay position, detailed status and cleanup. Kol honors
   existing Kol history retention settings and leaves the originals in
   Kolboo. It remembers completed imports, so another run skips them and
   preserves later preference edits.
4. With `-Gateway`, Kol skips Kolboo's providers and keys. It sets the given
   models for dictation and cleanup and updates existing provider overrides
   in profiles, app rules and site rules. Other Kol providers and keys stay
   available. Files, YouTube and the terminal workbench have separate provider
   settings. A shared key and a username are useful for tracking usage.
   Enforce access and budget limits at your gateway.
5. Kol restarts and confirms that the new process loaded its settings.
   Rerunning setup starts Kol even if the installed version is current.
   Once Kol responds, setup removes Kolboo's per-user sign-in entry.
   It leaves the app installed so you can recover its original data.

Setup makes no paid test requests. To check the actual alias, key and
budget, try one short dictation and [verify accounting](litellm.md#verify-accounting).
If a step fails, correct the reported problem and rerun the command.

## Other rollout choices

To migrate without configuring a team gateway, use the shorter command.

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1')))
```

This imports compatible provider definitions and model selections. Existing
Kol keys stay in place. For a fresh installation, finish provider setup in
the window. To move old wallet keys, use the explicit key choices under
[Import from Kolboo](../README.md#moving-from-kolboo).

| Option | Behavior |
| --- | --- |
| `-Import Auto` | Import each available category once. This is the default. |
| `-Import All`, `Settings`, `History`, `None` | Reapply a selection, or skip migration. Reapplying settings may overwrite edits. A history import skips duplicate entries. |
| `-From 'D:\Kolboo backup'` | Choose the source folder, including `settings.json` or `history.json`. Use an explicit import mode to revisit a completed category. |
| `-NoAudio` | Skip audio for this run. |
| `-Providers Keep` or `Import` | Keep Kol's providers or request a provider import. Omit this flag with `-Gateway` or `-ConfigUrl`. |
| `-ReleaseUrl URL` | Remember the HTTPS base URL for stable downloads and tray updates. |
| `-ConfigUrl URL` | Follow a trusted organization's work gateway and suggested models. Requires Kol 4.2.7 or later for defaults or 4.2.9 for managed keys. |
| `-KeepKolboo` | Leave the running Kolboo process and its login entry alone. Shortcuts may conflict. |
| `-WaitSeconds 0` | Use the default five seconds to confirm exit after force-stop. Values 1–3600 set the timeout in seconds. Termination starts immediately. |
| `-ShowWindow Always`, `First`, `Tray`, `Keep` | Show on setup and login, only on first install, start in the tray, or keep the saved choice (default). |
| `-CloseToTray On`, `Off`, `Keep` | Keep Kol running after closing the window (on by default). |
| `-Sharing Auto`, `On`, `Off` | With `-ConfigUrl`, enable account health and aggregate work stats for new managed enrollments while preserving existing choices, or explicitly set the choice. Requires 4.3.0 for On or Off. |
| `-UpdateChannel Stable`, `Preview` | Save the preferred update channel on 4.3.0 and later. An organization channel takes precedence. |
| `-UpdateOnStartup On`, `Off`, `Keep` | Check shortly after launch when automatic updates are enabled (on by default). |
| `-Startup On`, `Off`, `Keep` | Change or preserve Kol's own start-at-login setting. The default enables login on new installs and preserves it on upgrades. |
| `-Name 'Team gateway'` | Change the gateway's display name. |
| `-Speech 'alias'`, `-TextModel 'alias'` | Use your gateway's model IDs. Speech defaults to `gpt-transcribe`. `-Text` is shorthand for `-TextModel`. |
| `-Cleanup Keep`, `On`, `Off` | Preserve or set cleanup. Enabling gateway cleanup requires a text model. |
| `-CustomerId 'ID'` | Supply a stable customer or member ID instead of the username. |
| `-NoIdentity` | Use a compatible gateway without sending LiteLLM customer headers or a diagnostic account ID. |
| `-Json` | Return the version, build revision, install and restart results, migration counts and flags. No transcript text or keys are included. |

### Network proxy

The AI gateway and a network proxy are independent. `-NetworkProxy Auto`
imports Kolboo's proxy when migrating preferences. Use `Keep` to leave
Kol's network settings alone, `System` for Windows settings or `Direct` to
turn the proxy off. For a manual proxy, append these options to the command.

```powershell
-NetworkProxy 'http://proxy.example:8080' -ProxyBypass 'localhost,127.0.0.1,.internal.example,10.0.0.0/8'
```

Manual HTTP and SOCKS5 proxies accept hostnames, IP addresses and CIDR
ranges in the bypass list. If Kolboo uses proxy credentials, configure the
Windows proxy and choose `-NetworkProxy System`. Kol leaves certificate
verification on and uses system trust. It does not import private proxy
passwords or custom trust certificates. The proxy applies to Kol's native
network connections after it starts. PowerShell uses its own network
settings to download the script and installer.

### Inspect a plan locally

The installed CLI previews changes by default. This command reads the
current user's data without importing, contacting a provider or closing
either app.

```powershell
& "$env:LOCALAPPDATA\Programs\Kol\kol.exe" setup --gateway 'https://gateway.example/v1' --speech team-voice --disable-kolboo --json
```

Use `kol.exe setup --help` for all native flags. Only `--apply` writes setup
changes. `--restart` asks an idle instance to quit and verifies the replacement.
`--key-stdin` reads one printable ASCII key on standard input.

### Error reports

Successful HTTPS setup with `-ConfigUrl` enables automatic error reporting
to the organization's configuration service. The default `-Diagnostics Auto`
preserves an earlier opt-out. Add `-Diagnostics Off` (or `-NoDiagnostics`) to
disable error reports or `-Diagnostics On` to explicitly re-enable them.
The separate `-Sharing Off` switch disables health and aggregate usage reports.
Settings → Data & privacy offers a switch and a one-time send action.
Both types of report include the current organization account ID by default
(Windows username or custom LiteLLM ID). `-NoIdentity` omits it. Unavailable
or unsupported IDs are omitted. The service accepts 1–128 letters or digits
(ASCII) and `_ . @ + -`. Older servers may receive anonymous reports.
Reports exclude transcripts, audio, clipboard contents and API keys. Reports contain event and reason codes,
times, the version and revision at the time of the error, OS and delivery context (Kol shortcut, action, focus
mode, retry, stage and focus check). Older pinned scripts do not enroll
users in reporting. Use the current script for this release.
