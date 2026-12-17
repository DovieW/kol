<p align="center">
  <img src="packaging/kol.svg" alt="" width="100">
</p>

<h1 align="center">Kol</h1>

[![CI](https://github.com/DovieW/kol/actions/workflows/ci.yml/badge.svg)](https://github.com/DovieW/kol/actions/workflows/ci.yml)
[![MIT License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Press F3, speak, press F3 again.** Kol records on demand, transcribes with
your choice of OpenAI or Groq, then pastes at the original destination. No
Kol account, cloud library, telemetry or always-on microphone. You will need
a provider key and network access to transcribe. Your provider may charge you.

This is the next version of Transcribe CLI. Use the native app or keep your
terminal workflow. Both file interfaces use the same resumable job engine,
settings and local SQLite library. Dictation has its own preferences and history.

For optional live transcription in Browser Mods or from an audio pipe, see
[Kol Meetings setup and protocol](docs/meetings-v1.md).

## Quick start

The Linux build targets x86-64 Ubuntu/Kubuntu 26.04. Choose **one** package
from a trusted build and verify its checksum. The DEB installs the desktop
entry and all three executables. The AppImage bundles Qt but relies on modern
system media and desktop libraries; it isn't a build for older distributions.

```sh
sudo apt install ./kol-3.0.1-linux-x86_64.deb
kol desktop
```

Alternatively mark the AppImage executable and launch it directly. With no
arguments it opens the desktop. Pass `workbench` to open the terminal UI.
For local development, Windows and macOS build instructions, and platform
test status, see [building and testing](docs/development.md). Updates are
manual. The old standalone installer only installs the terminal workbench.

1. Quit any app using the same global shortcuts, including Kolboo. Pick a
   provider and model. The default is OpenAI `gpt-transcribe` with automatic
   language detection. Save a key in your system wallet, reuse an existing
   Transcribe key, or explicitly choose [Desktop Mods](#desktop-mods).
2. Check your microphone. **Test** records up to ten seconds locally, without
   submitting or adding a history item. No microphone stays open when idle.
3. Put your cursor in a text field. **F3** starts and stops a dictation.
   To submit as well, use **F4 instead of the second F3**. Kol sends Enter
   only for a toggled recording. Standard mode verifies insertion at the same target.
   Some apps do not expose enough information to verify a paste. Check the
   target and copy from History if needed. F4 never starts a recording.
4. Hover over the pill and click the red trash can, or run `kol recording cancel`. Outside
   Wayland, holding Esc for 0.6 seconds during a recording works too. Settings
   also offers hold-to-talk, show window, paste last, pill placement, reduced
   motion and optional startup at login.
5. Close the window to leave only the tray app running. Left-click the tray
   icon to open or bring Kol forward. Right-click for the menu, including
   **Quit Kol** to exit. The file engine is started only when needed.

On Wayland, approve the shortcut and keyboard/clipboard prompts on launch.
Kol asks once for paste access. Retry or revoke in **Settings → Shortcuts**. Check the actual assignment shown
there; the desktop can decline or change a requested key. Availability of the
overlay, focus tracking and paste depends on the compositor, portals and target
application. On macOS, grant Microphone and Accessibility permissions. If
automatic paste is unavailable or disabled, use History.

### Commands

```sh
kol                           # terminal workbench (same as transcribe)
kol desktop --tray            # stay in the tray
kol dictate                   # toggle
kol recording status --json   # also: start, stop, send, cancel, test
kol history list
kol history show ID           # prints private content
kol history retry ID          # resume with original settings
kol history retry ID --current # use current dictation settings
kol diagnostics               # bounded, content-free events
kol schema                    # versioned native operations and dictation models
kol workbench --help          # file engine options
```

Native operations support a JSON envelope with `--json`; file commands
preserve the original terminal output. `kol settings` shows **file** settings.

### History and spelling

In **Dictations**, search, play back, copy, edit, retry, start another transcription,
export or delete a dictation. Text and audio are retained locally by default
with no time limit. Set each independently in Settings. Disabling retention
limits recovery. New recordings use the selected input and settings at start;
recovery never submits interrupted recordings automatically. A provider may
already have processed an interrupted request. **Retry with** runs immediately
using current settings. Matching settings reuse completed chunks. Changing
providers or models starts a new version and keeps the original. Both Retry
and Transcribe again can incur charges. The error pill opens the recording
without resending it.

Use spelling hints for names and terminology across compatible models or only
the current model. These are hints, not guaranteed replacements. When cleanup is on, matching terms are also sent with the rewrite
instructions, even for speech models without prompt support. The optional
cleanup prompt is **off** by default. Enabling it sends the transcript to the
chosen cleanup model in a separate request. The raw transcript stays available
when text retention is enabled.

**Settings → AI providers** manages dictation and cleanup access. On first setup
Kol prefers already authorized Desktop Mods keys. Existing choices are preserved.
Add a compatible base URL for each trusted endpoint (HTTPS or loopback HTTP),
plus a transcription and/or chat model ID. Each endpoint has a separate wallet
entry. Granted Desktop Mods v2 accounts appear directly in Dictation and
Cleanup for the tasks they support. Files & YouTube discovers its own grants
and stores its own selections. Legacy v1 imported endpoints are cleanup-only.

**Appearance** lets you preview and choose recording and loading styles separately.
Recording defaults to Waveform and loading defaults to Sine wave.
The pill shows the visual alone until you hover to finish or cancel. You can
finish with the green send icon or discard with the red trash can.
Choose **App accent** to set a shared color for Kol and both visuals.
Choose from eight presets or open **Custom** for a color picker. The pill also
offers three editable gradients and **Follow app accent**. In **Appearance → Style overlay**,
choose a shape, position, size, timer and hover controls. Compare all six styles
for recording and loading independently. Sensitivity changes only the visual.
**Use last recording** previews up to 12 seconds of local volume levels from
a saved dictation without playing or sending audio. Choose **Apply** to save. **Show status words**
adds labels like “Pasting…” while **Show dictated words** displays up to two lines
of your speech. Both start off. Reduce motion keeps the indicators still.

**AI providers → Test provider** sends a synthetic “Hello” through the displayed
model and account. Provider charges may apply. The test uses no microphone,
personal vocabulary, cleanup, clipboard or history. The bundled sample was
generated with FFmpeg's Flite filter and the SLT voice.

### Live dictation and rewrite

Auto reasoning sends the first effort listed for the selected model.

Choose GPT Live Transcribe or GPT Realtime Whisper for microphone dictation.
Audio streams to OpenAI during recording. Stopping commits a turn; only the
final transcript goes to optional cleanup and only the final result is pasted.
Turning off **Show dictated words** leaves audio streaming unchanged.
Cancel stops local work, not charges for audio already sent. A disconnected
session does not upload again. For retained audio select GPT Transcribe
and re-transcribe. Desktop Mods requires a compatible helper and a new
executable grant. It issues a short-lived session credential; the permanent
key stays in Mods. Local keys work independently.

OpenAI cleanup defaults to GPT-6 Luna, Standard, and the lowest supported
reasoning effort. Fast costs extra. Ultrafast is offered for 6.2 Sol and
6.2 Astra, not 6.3 Astra. Service tiers apply to text only. Example:
`kol compare a.txt b.txt --rewrite-model gpt-6.2-astra --service-tier ultrafast --effort low`.
Groq cleanup uses its own models and no OpenAI options.

**Settings → Cleanup → Model catalog**: Update now retrieves the public
models.dev index. Check on launch is optional (once per day). Import JSON
reads a local models.dev snapshot or an array like [writing.json](src/writing.json).
No file is uploaded. The catalog extends the bundled GPT-6 rewrite families
and effort choices. Service tiers aren't in models.dev; use the bundled
choices or a trusted JSON file. No endpoints, keys or code are loaded.
Restart running terminal jobs' UI to pick up new choices. Existing Jobs retain
their settings. Desktop Mods only allows its verified IDs and tiers. New
speech protocols still require a Kol update.

### Plasma paste modes

On KDE Wayland, open **Settings → Shortcuts → Plasma paste mode**.
Standard uses the desktop portal or accessible insertion. Simple uses
KWin to select the active window when you stop dictating. Switch windows
freely while speaking. Kol copies via Klipper and asks the installed
`/usr/bin/ydotool` and its running daemon to press Ctrl+Shift+V in terminals
including Ghostty, or Ctrl+V elsewhere. It leaves the text on the clipboard
for manual paste if the window changes or cannot be confirmed. The window
check cannot distinguish panes inside one terminal. Copy only skips the
shortcut. Both modes can leave the result in clipboard history. In Simple mode,
F4 waits for the paste shortcut to finish, rechecks focus and presses Enter once.
Kol cannot confirm whether the terminal accepted the text. Use F3 to review
before sending. Copy only never sends Enter. Use Standard for automatic
submission by rule or clipboard restoration.

### App and site rules

Dictate once in the destination app. In **Settings → App rules**, choose
**Use last app** or enter its application ID (KDE), window class (X11), or
executable name (Windows/macOS). Matching is exact, ignoring case. On macOS,
enable Accessibility first. Kol needs a desktop that exposes the active app.

To use site rules, install Kol and connect one Chrome or Chromium profile:

1. Click **Connect Chrome / Chromium** in App rules, or run `kol browser install`
   from the installed location. Repeat if you move the executable.
2. Select **Download compatible extension** to extract this build’s bundled
   copy into Downloads (or unzip the matching `kol-extension.zip`). In `chrome://extensions`, enable Developer mode,
   choose **Load unpacked**, and select the folder containing manifest.json.
   Keep the folder in place. Open **Kol · Dictation rules** and check the connection.
3. Open the destination site and use Kol's extension to save a rule. The default
   **Kol · this browser** needs no other extension. **Browser Mods** is optional:
   it needs the signed Browser Mods build with the Kol storage adapter. Switching
   selects a separate local rule list; it does not copy or delete existing rules.
   Edit both lists through Kol. Remove unwanted rules before uninstalling.

Rules override auto-enter, the transcription provider/model, and rewrite
on/off, provider/model and instructions. Rewriting sends a second request.
At dictation start Kol applies defaults, then the app rule, then matching site
rules from broadest to most specific. Inherited fields keep the previous value.
For example, `https://example.com/chat` includes `/chat/room`, not `/chatty`,
other subdomains, schemes or ports. Queries and fragments don't affect matches.
Only regular web tabs are supported. The tabs permission lets Kol match locally;
no page scripts are injected. The helper receives matched overrides and an opaque
target token, not URLs, titles, page contents or credentials.

Auto-enter is opt-in for toggled dictation and requires confirmed insertion.
F4 still explicitly requests send. Kol checks the original target before paste
and send. Switching tabs or navigating can cancel insertion; recover the result
from History. Without the helper, Chrome uses desktop settings and app rules
with automatic Enter suppressed. If the helper reports a rule error, reconnect
or change storage before dictating. File jobs and retries do not use live rules.

### Moving from Kolboo

Use the import panel in setup or Settings. Select only what you want, review
the preview, then confirm. Alternatively preview from the terminal:

```sh
kol import --settings --shortcuts --words --history --audio
```

Pass a Kolboo data directory after `import` if it is not in its standard
location. Quit Kol's tray app before repeating with `--apply`. Only compatible
preferences, shortcuts, spelling hints, completed transcripts, and supported
WAVs can be copied. Select **both** history and audio on the first import if
you want both: already imported entries are skipped. Retention settings apply.
The original stays untouched. No credentials, accounts, managed routing or
organization settings are imported. Existing Transcribe users do not need this
step.

## File transcription

The **Transcribe** tab and terminal workbench handle local audio/video,
YouTube and playlists. They support OpenAI, Groq, Fireworks AI, Microsoft MAI
and available English YouTube captions. Create named alternative runs, pause
or resume, compare results, edit text and export TXT or JSON. File model choices
do not switch your global dictation model.

- `ffmpeg` and `ffprobe` for local media and audio preparation
- `yt-dlp` for YouTube URLs and subtitles
- One provider key for hosted transcription, unless using YouTube subtitles

On Ubuntu or Debian:

```bash
sudo apt install ffmpeg yt-dlp
```

### Terminal-only install (Linux x86-64)

Install the latest standalone binary to `~/.local/bin`:

```bash
curl -fsSL https://raw.githubusercontent.com/DovieW/kol/master/install.sh | bash
```

Make sure `~/.local/bin` is on `PATH`, then inspect the runtime dependencies:

```bash
transcribe doctor
```

The installer verifies the release checksum before replacing the binary. Set
`TRANSCRIBE_INSTALL_DIR` to choose another destination or
`TRANSCRIBE_VERSION=v2.0.1` to install a specific release.

### Build the terminal only

Building requires npm; the pinned development dependencies provide Bun and
TypeScript locally.

```bash
git clone https://github.com/DovieW/kol.git
cd kol
npm ci
npm test
npm run check
npm run build
install -Dm755 dist/transcribe ~/.local/bin/transcribe
```

After compilation, the `transcribe` executable does not require npm, Node.js,
or Bun.

### Terminal navigation

The TUI keeps navigation on the left and shows a details or transcript preview pane
on wide terminals. Narrow terminals use a compact navigation bar and one content
pane. FiraCode Nerd Font Mono (or another Nerd Font) supplies the icons; select
**Settings → Appearance → Icon style** for plain symbols.

Type to filter the focused list. **Ctrl-P** opens the action palette, **F6** and
**Shift-F6** change panes, **F1** opens help, and **Esc** clears a list search or
goes back. Search and selection are remembered when you return. Mouse selection
and scrolling work alongside keyboard navigation. **Ctrl-Q** quits safely.

**New transcription** opens a file picker followed by one setup screen for the
run name, provider, model, language, speaker labels, and advanced options.
**Quick Transcribe** starts a local file with remembered defaults. **Library**
shows all runs with status filtering and an optional source-grouped view.

Runs continue while you browse, copy, export, or start more runs. A playlist
starts at most two runs at once in the graphical or terminal workbench.
Explicit terminal actions can start additional runs. A scripted playlist
processes one item at a time; a pause leaves the rest as drafts. Each run
retains its own chunk concurrency. A rejected 429 can be retried automatically,
but an uncertain submission requires manual review. **Jobs** shows independent progress and pause controls.
**Ctrl-C** pauses all active runs; when idle it quits. Quitting with active runs
asks whether to pause them and waits for current work to settle before closing.
Jobs run inside the app, not as a detached service; interrupted runs can be
resumed manually from Library.

The pickers support **Ctrl-H** for Home, **Ctrl-D** for Downloads, **Ctrl-B** for
the parent folder, and **Tab** completion. Exports select a folder, then a
filename; existing files require confirmation before replacement. Appearance,
last-used folders, and the preferred library view are stored in `ui.json` beside
`config.json`. Provider credentials remain in the system wallet.

## Configure a provider

Open `transcribe` → **Authentication** → choose a provider → **Set API key**.
Type or paste the key into the masked field and press Enter. Keys persist in
KWallet on KDE, the desktop Secret Service on other Linux desktops, Windows
Credential Manager or macOS Keychain.
Microsoft also has a **Set Speech endpoint** action. Saved credentials work
for both the TUI and CLI, including OpenAI comparison and subtitle cleanup.

You can replace a saved key or remove a provider's saved credentials from this
screen. Existing keys are never displayed. Removal leaves environment variables
in effect. Keys are passed to the wallet through private process pipes; they
are not written to settings, run manifests, logs, command arguments, or plaintext
credential files. The system wallet may prompt you to unlock or grant access.

KDE requires KWallet and `python3-dbus`; other Linux desktops require
`libsecret-tools` and an active Secret Service. Without a desktop wallet
(for example, a headless server or WSL without a secret service), use environment
variables. There is no plaintext storage fallback.

Alternatively, export the key for the provider you want to use:

```bash
export GROQ_API_KEY='...'
# or OPENAI_API_KEY / FIREWORKS_API_KEY
```

Keep keys out of Git. For source development, Bun loads the ignored `.env`
file automatically. The standalone binary uses saved wallet credentials and the process
environment; exported variables take precedence.

Use `gpt-transcribe` for OpenAI files or regular dictation. For speaker labels
select `--provider microsoft --model MAI-Transcribe-2 --diarize`. Groq still
offers Whisper Large v3 and Turbo. Old OpenAI file preferences move to GPT
Transcribe; historical output is unchanged.
Incompatible speaker-label and subtitle-cleanup flags are rejected rather
than switching an explicitly selected provider.

Microsoft offers `MAI-Transcribe-2` (default) and `MAI-Transcribe-1.5` through
the Azure Speech enhanced transcription API. Configure its key and endpoint
in Authentication, or export `AZURE_SPEECH_KEY` and
`AZURE_SPEECH_ENDPOINT=https://YOUR-RESOURCE.cognitiveservices.azure.com`.
Use `--provider microsoft --model MAI-Transcribe-2`; speaker labels are
available with `--diarize`. Use `--language auto` for automatic language
detection or a language code such as `en`. MAI does not use the freeform prompt
or continuity context settings. Azure resource region/model access is required.

MAI requires enhanced mode; the CLI always enables it. If Azure returns
`Enhanced mode with model is currently not supported yet`, check the resource
region and use the Speech endpoint from that resource's **Keys and Endpoint**.
Create a separate resource in a [supported LLM Speech region](https://learn.microsoft.com/en-us/azure/ai-services/speech-service/regions#llm-speech)
(for example East US), then update both its key and endpoint in Authentication.
Environment variables override saved credentials, so update or unset any older
`AZURE_SPEECH_KEY` and `AZURE_SPEECH_ENDPOINT` values too.

See [OpenAI file transcription](https://developers.openai.com/api/docs/guides/speech-to-text)
and [Microsoft MAI transcription](https://learn.microsoft.com/en-us/azure/ai-services/speech-service/mai-transcribe).

### Desktop Mods

Optional, local integration. Leave access on **Local** unless you use Desktop
Mods. In Desktop Mods → AI Providers, configure the OpenAI or Groq key once.
Approve the exact installed executable for that provider: `kol` (on Windows
`kol-desktop.exe`) for dictation and `transcribe` for file jobs, including
the graphical Transcribe tab. Grant both if using both interfaces. Trust
only verified builds. Changed binaries require approval again. An AppImage
must be mounted or extracted to select the internal executables; the DEB is
simpler for persistent desktop integration.

Choose **Desktop Mods** in the relevant provider controls and check access.
The [local broker](docs/provider-bridge-v1.md) performs named operations; Kol receives results, never a shared
key. It requires an installed, compatible Desktop Mods build on Linux or
Windows. To use a different installation, set `DESKTOP_MODS_BIN` to its
absolute path. No automatic fallback to a different provider, local credential
or model if that installation is missing or access has been revoked. Existing
runs keep their chosen source. Revoke grants in Desktop Mods; local credentials
are independent.

Use **Check Desktop Mods** or **Refresh Desktop Mods accounts** after changing
permissions. For terminal jobs, use `transcribe providers status`, then pass
`--access mods --provider ACCOUNT_ID --model MODEL_ID`. Caption cleanup can
select a separate `--rewrite-provider ACCOUNT_ID --rewrite-model MODEL_ID`.
Use the IDs from status, not the display names. Live models are dictation-only.
If a legacy endpoint matches several accounts, explicitly reselect one.

```sh
kol providers status --json          # native client
kol workbench providers status       # file client
kol run speech.wav --provider groq --access mods
kol run speech.wav --provider openai --access local
```

## Use

Run without arguments to open the TUI:

```bash
transcribe
```

Or use the CLI directly:

```bash
transcribe run recording.mp4 --name interview --provider openai --model gpt-transcribe
transcribe run 'https://www.youtube.com/watch?v=...' --provider youtube-transcript
transcribe resume RUN_ID
transcribe restart RUN_ID
transcribe compare RUN_A RUN_B
transcribe export RUN_ID --format json --output ./transcript.json
transcribe settings
transcribe doctor
```

Run `transcribe --help` for every job setting.

## Data and privacy

There is no Kol server. The native library on Linux is in
`${XDG_STATE_HOME:-~/.local/state}/kol` (other systems use the app's local
data directory). Use `KOL_HOME` for an isolated native profile. Keep it
private. Local WAVs, settings, the spelling list, and SQLite databases are
not encrypted by Kol. Protect them with your OS account and disk encryption.
Clipboard managers and target applications may retain pasted text. Prefer
History and disable automatic paste when this is a concern. Never share
private history output as diagnostic logs.

New terminal and file workbench installations use:

- Configuration: `${XDG_CONFIG_HOME:-~/.config}/transcribe/config.json`
- Library: `${XDG_STATE_HOME:-~/.local/state}/transcribe`

Override these with `TRANSCRIBE_CONFIG_DIR` and `TRANSCRIBE_STATE_DIR`.
Choose a dedicated private state directory (mode 700 on Unix), not a parent
folder, shared directory, or link.
Settings, the SQLite database, source metadata, work files, and transcripts are
created with private permissions. Existing users of the earlier dotfiles build
continue using its library automatically and have their settings copied to the
new configuration path.

Local media is normalized on your machine, then audio chunks are uploaded to
the provider you select. YouTube mode also sends the URL to `yt-dlp`/YouTube.
Transcript comparison and optional subtitle cleanup use OpenAI. Review the
chosen provider's data policies before processing sensitive recordings.

## Development

For native builds, packaging and the offline test matrix see [development.md](docs/development.md). See [architecture.md](docs/architecture.md) for the process and data boundaries.

```bash
npm ci
npm test
npm run check
npm run build
```

Tests mock network requests; they do not require provider keys or make paid API
calls. See [CONTRIBUTING.md](CONTRIBUTING.md) for the contribution workflow.

## License

[MIT](LICENSE)
