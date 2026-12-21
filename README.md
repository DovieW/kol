<p align="center">
  <img src="packaging/kol.svg" alt="" width="100">
</p>

<h1 align="center">Kol</h1>

[![CI](https://github.com/DovieW/kol/actions/workflows/ci.yml/badge.svg)](https://github.com/DovieW/kol/actions/workflows/ci.yml)
[![MIT License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Press F3, speak, press F3 again.** Kol records on demand, transcribes with
your chosen speech model, then pastes at the current cursor by default. No
Kol account, cloud library, telemetry or always-on microphone. You will need
a provider key and network access to transcribe. Your provider may charge you.

This is the next version of Transcribe CLI. Use the native app or keep your
terminal workflow. Both file interfaces use the same resumable job engine,
and local SQLite library. The desktop File and YouTube forms each start
with your terminal defaults, then save their choices independently.
Dictation has its own preferences and history.

For optional live transcription in Browser Mods or from an audio pipe, see
[Kol Meetings setup and protocol](docs/meetings-v1.md).

## Quick start

The Linux build targets x86-64 Ubuntu/Kubuntu 26.04. Choose **one** package
from a trusted build and verify its checksum. The DEB installs the desktop
entry and all three executables. The AppImage bundles Qt but relies on modern
system media and desktop libraries; it isn't a build for older distributions.

```sh
sudo apt install ./kol-4.0.0-linux-x86_64.deb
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
   only in paste mode for a toggled recording. Focus checks are optional.
   Some apps cannot accept automatic paste. Copy from your saved transcript
   if needed. F4 never starts a recording.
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
kol recording retry ID        # retry the paused stage (may incur charges)
kol recording copy ID         # copy a paused paste instead of retrying it
kol recording use-original ID # after cleanup failure
kol recording omit-image ID   # continue without the screenshot
kol recording skip ID         # skip a paused dictation and unblock later ones
kol history list              # newest 50, optionally filtered by a search term
kol history list SEARCH --offset 50 --limit 50  # older matches, limit 1–100
kol history show ID           # prints private content
kol history retry ID          # resume with original settings
kol history retry ID --current # use current dictation settings
kol diagnostics               # bounded, content-free events
kol schema                    # versioned native operations and dictation models
kol workbench --help          # file engine options
```

Native operations support a JSON envelope with `--json`; file commands
preserve the original terminal output. `kol settings` shows **file** settings.

### Your workspace

The main window lists transcripts next to the selected item. Search in place
with Ctrl/Cmd+F. The arrows next to search change pages. The list updates
automatically, including when another app adds or edits a shared transcript.
Kol keeps unsaved edits in place. The source filter appears only when
multiple sources have items.
**Settings → Features** hides Files, YouTube, Meetings & shared, Cleanup and
App rules independently without deleting saved data. These are desktop settings;
they don't restrict the terminal. Use **New** to transcribe a file or a YouTube
link. The mic menu is always available. Enable the optional Dictate button in
**Appearance**. Settings save automatically. Creating a rule or provider and
editing a transcript still require a deliberate action. Close the window to
leave shortcuts running. To quit the tray app too, use **Quit Kol** in its
menu, or Ctrl+Q on Linux while the window is open.

In **Dictation → Microphone**, choose **Automatic** or pin a device. Expand
**Names & priority** to give mics local nicknames, reorder backups or exclude
devices. With fallback enabled, Kol tries a pinned input first, then saved
priorities, then the system default and remaining enabled inputs. On loss of
input the same recording continues if a backup opens; speech during the
switch may be lost. With fallback disabled, Kol only tries the pinned input
or system default. Changing a preference affects the next recording.

**Record while processing** is on by default. Once you stop, press F3
again even while earlier messages are processing. Up to five dictations can be
pending (including the one recording). Paste runs in recording order, at the
cursor when each is ready. If the first item fails, later results wait until
you choose **Retry** or **Skip** on the pill or in Kol. Retrying a provider call
may cost money. A failed paste retries only delivery. If only Enter failed,
retry sends just Enter. Kol pauses paste while its own window has focus.
Use **Minimize Kol**, focus the destination and click **Retry** on the pill.
For a paused paste you can also choose **Copy instead** and paste manually.
**Use original** skips a failed cleanup. Turn off **Record while
processing** to wait for each dictation to finish before starting another.
Use `kol recording status --json` to see `capacity`, `canStart` and `jobs`
in delivery order. Each job reports its ID, stage, issue and image status.
The pending paste queue is discarded on exit and never replayed on startup.

### History and spelling

In the dictation editor, search, play back, copy, edit, retry, start another transcription,
export or delete a dictation. Text and audio are retained locally by default
with no time limit. Set each independently in Settings. Expired text and
recordings disappear from the window and history commands, even when the tray
app is closed. Disabling retention limits recovery. Each recording uses the
input and settings selected at start. Recovery never submits interrupted
recordings automatically. A provider may already have processed a request.
**Retry with** uses current settings, reuses matching speech chunks and asks
before uploading audio. **Model…** lets you choose a non-live model for a new
copy without changing the default. Both Retry
and Transcribe again can incur charges. Click a notice to open the saved
dictation without resending it, or click × to dismiss it immediately.

Select text to add a spelling hint, or use **Clean up again** to send the chosen
text version with your cleanup instructions and matching vocabulary, without
uploading audio. Review and save the edit or cancel. Exact replacements under
**Dictation → Names & spelling** are local, case-sensitive whole phrases applied after dictation and
optional cleanup. Longest match wins, without cascading. Retention settings
show recorded audio size and preview affected completed items before pruning.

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
Fresh profiles use GitHub Dark with a green accent (`#48BC78`) and Studio Bars
for both states, with Sunset for recording and Aurora for loading. Updates
preserve your appearance, including old defaults. To switch to the new look,
choose **Restore theme and overlay styles**. Kol uses native wheel and touchpad scrolling and adjusts small Wayland touchpad steps automatically.
If the pill appears underneath the cursor, move away and back to reveal
the controls. They fade in quickly, and the entire pill fades out together
when dictation ends. Reduce Motion skips both fades. You can
finish with the green Stop square or discard with the red trash can.
In **Appearance → Style overlay**, choose shape, position, size, timer and
hover controls. For each state, choose **App accent**, one of eight
colors or six gradients, or **Mix colors…** to combine two or three colors
with a picker or hex values. Compare all eleven styles
for recording and loading independently. **Visual sensitivity** changes how
strongly the display responds to sound. **Smoothness** sets how quickly all
recording styles follow changes in volume. At 0% the display responds directly.
The 50% default follows speech with a soft falloff. Increase it toward 100%
for gentler movement. Both settings affect only the visual.
**Use last recording** previews up to 12 seconds of local volume levels from
a saved dictation without playing or sending audio. Changes save automatically. **Show status words**
adds labels like “Pasting…” while **Show dictated words** displays up to two lines
of your speech. Both start off. Reduce motion keeps the indicators still.

**AI providers → Test provider** sends a synthetic “Hello” through the displayed
model and account. Provider charges may apply. The test uses no microphone,
personal vocabulary, cleanup, clipboard or history. The bundled sample was
generated with FFmpeg's Flite filter and the SLT voice.

### Screenshot context

**Settings → Cleanup → Screenshot context** is **off** by default. Off overrides
all app rules. With it on, keep **Default capture → Off** to opt in individual
apps under **App rules**, or pick a default and override it per app. Only
dictations using cleanup can include a screenshot. Browser rules cannot enable
capture. A site rule that switches on cleanup or changes the locally selected
cleanup account or model gets text only. Enabling screenshot context sends
one image alongside the text; check the provider and what’s on screen first.

- **Active window** targets the window active at recording start. Kol does
  not substitute the whole screen if this fails.
- **Full display** captures the display active at recording start, including anything
  visible on it. It may include the pill.
- **Select while recording** and **Select after recording** freeze and dim
  the display active at start or stop respectively. Drag over what you want to send. Only the
  selection is used, without the pill. Press Esc, right-click or use the
  crossed-out image control on the pill to skip the image, not the audio.

Kol keeps the image in memory, not in the clipboard or history. The cleanup
provider's own policies apply. If automatic capture fails or isn't ready,
choose **Retry** or continue without the image. A late automatic image won't
be sent until you choose. A completed manual selection confirms that crop.
Reprocessing a saved dictation does not recapture the screen.

Use an image-capable cleanup model. Managed accounts require Desktop Mods
to report support for that model. Kol won't switch sources. On Plasma
Wayland use the installed launcher; other Wayland compositors may not offer
capture. On macOS allow Screen Recording. On X11, window capture needs a
compositor. Unsupported capture always offers a text-only path.

### Live dictation and rewrite

Auto reasoning sends the first effort listed for the selected model.

Choose GPT Live Transcribe or GPT Realtime Whisper for microphone dictation.
Audio streams to OpenAI during recording. Stopping commits a turn; only the
final transcript goes to optional cleanup and only the final result is pasted.
Turning off **Show dictated words** leaves audio streaming unchanged.
Cancel stops local work, not charges for audio already sent. A disconnected
session does not upload again. For retained audio select GPT Transcribe
and re-transcribe. Desktop Mods requires a compatible helper and permission
for the installed app. It issues a short-lived session credential; the permanent
key stays in Mods. Local keys work independently.

OpenAI cleanup defaults to GPT-6 Luna, Standard, and the lowest supported
reasoning effort. Fast costs extra. Ultrafast is offered for 6.2 Sol and
6.2 Astra, not 6.3 Astra. Service tiers apply to text only. Example:
`kol compare a.txt b.txt --rewrite-model gpt-6.2-astra --service-tier ultrafast --effort low`.
Groq cleanup uses its own models and no OpenAI options.

**Settings → AI providers → Model catalog**: Update now retrieves the public
models.dev index. Check on launch is optional (once per day). Import JSON
reads a local models.dev snapshot or an array like [writing.json](src/writing.json).
No file is uploaded. The catalog extends the bundled GPT-6 rewrite families
and effort choices. Service tiers aren't in models.dev; use the bundled
choices or a trusted JSON file. No endpoints, keys or code are loaded.
Restart running terminal jobs' UI to pick up new choices. Existing Jobs retain
their settings. Desktop Mods only allows its verified IDs and tiers. New
speech protocols still require a Kol update.

### After dictation

Choose **Paste at cursor**, **Copy to clipboard** or **Save to history only** under **Settings →
Shortcuts**. F3 and F4 both stop a toggled recording. Copy and save modes
never send Enter. History-only mode requires text retention. In copy mode,
paste each queued result before choosing **Copy next**. The **Paste last
text** shortcut is available in paste mode.
**Check focus before pasting** is off by default. Turn it on to stop delivery
if the app or supported browser context changes before paste or Enter. It may
not distinguish panes in one terminal. Clipboard history can retain text.

Kol selects the platform integration. On Plasma Wayland, an available ydotool
user socket and Klipper can handle paste (Ctrl+Shift+V in terminals, Ctrl+V
elsewhere); otherwise Kol uses desktop permissions. Old saved delivery modes
are respected. A sent keystroke does not prove a particular app accepted it.
Use F3 instead of F4 when you want to review before submitting.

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

Auto-enter is opt-in for toggled dictation. It requires confirmed insertion
and a matching destination. Even with focus checks off, switching destinations
can suppress automatic Enter. F4 explicitly requests send in paste mode.
With focus checks off, F4 does not require the editor to expose its text.
With checks on, switching tabs or navigating can pause delivery.
Unsaved rule edits stay in the extension while the popup is open. Save
before closing the popup to use them on the next dictation.
Without the helper, Chrome uses desktop settings and app rules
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

The **New** menu has separate File and YouTube forms. These and the terminal workbench handle local audio/video,
YouTube and playlists. They support OpenAI, Groq, Fireworks AI, Microsoft MAI
and available English YouTube captions. Create named alternative runs, pause
or resume, compare results, edit text and export TXT or JSON. File model choices
do not switch your global dictation model. Drop a file in the source field, or
review a YouTube link to select a playlist range. Ranges use original playlist
positions, including unavailable entries. The desktop Compare view opens with
a local word diff ([-removed-] and {+added+}). Opt into OpenAI analysis to send
both texts after confirmation.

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

In the viewer, **Ctrl-E** opens a run’s TXT file in your editor. **Ctrl-Y**
copies the saved text, including edits, or the comparison you’re reading.
Terminal comparisons send both texts to OpenAI after confirmation.
Reopen a pending or finished result from **Compare** during the same session.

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
the File and YouTube forms. Grant both if using both interfaces. Trust
only verified installations. Updated Desktop Mods retains approval for Kol
updates in place; moving installations or upgrading from build-specific
grants may require renewing access once. An AppImage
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

Use `--no-prompt` to clear a saved prompt. Changing provider, access method
or prompt task clears inherited instructions. A paused run, resume or restart
exits with status 130. Use `--help` to inspect options without starting a job.

`transcribe compare` accepts completed runs or TXT files. Use `./name.txt`
to disambiguate a file from a run. Both texts go to OpenAI using the selected
access method. The default model is `gpt-6-luna`. Override it with
`--rewrite-model` or change access with `--access local` or `--access mods`.

## Data and privacy

There is no Kol server. The native library on Linux is in
`${XDG_STATE_HOME:-~/.local/state}/kol` (other systems use the app's local
data directory). Use `KOL_HOME` for an isolated native profile. Keep it
private. Local WAVs, settings, the spelling list, and SQLite databases are
not encrypted by Kol. Protect them with your OS account and disk encryption.
Clipboard managers and target applications may retain pasted text. Choose
**Save to history only** when this is a concern. Never share
private history output as diagnostic logs.

New terminal and file workbench installations use:

- Configuration: `${XDG_CONFIG_HOME:-~/.config}/transcribe/config.json`
- Desktop defaults: `file.json` and `youtube.json` in that configuration directory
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
Online comparisons use OpenAI. Optional subtitle cleanup sends text to the
selected cleanup provider. Review each provider's data policies before
processing sensitive recordings.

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
