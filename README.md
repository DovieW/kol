<p align="center">
  <img src="packaging/kol.svg" alt="" width="100">
</p>

<h1 align="center">Kol</h1>

[![CI](https://github.com/DovieW/kol/actions/workflows/ci.yml/badge.svg)](https://github.com/DovieW/kol/actions/workflows/ci.yml)
[![MIT License](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Press F3, speak when the microphone is ready, then press F3 again.**
Kol transcribes speech and pastes at your cursor by default. Use **New → Quick
transcribe** for the same workflow without a floating overlay. When enabled, **New → Meeting**
opens a full-window recorder with notes and optional live captions.

Kol needs no account of its own. History stays on this computer. Transcription
sends audio to your chosen provider, which may charge for requests. You can
record a meeting with transcription off and keep it entirely local.

[Microphone startup](#microphone-startup) · [Meetings](#meetings) ·
[Recording overlay](#recording-overlay) · [Profiles](#profiles) ·
[Moving from Kolboo](#moving-from-kolboo) · [File transcription](#file-transcription)

## Quick start

For deployment and approval, see the [cybersecurity assessment](docs/cybersecurity-assessment.md)
and [managed deployment guide](docs/managed-deployment.md).

Choose your platform from the [release downloads](https://github.com/DovieW/kol/releases).
Verify the file against `SHA256SUMS` before installing.

- **Windows x64** — Quit Kol from the tray before upgrading. Choose all users (Program Files)
  or the current user in the installer. Open Kol from Start. Allow microphone access for desktop apps.
  See [PowerShell examples](#windows-powershell), the [Windows setup guide](docs/windows-setup.md)
  and [LiteLLM customer budgets](docs/litellm.md).
- **Mac with Apple silicon and macOS 14.4 or later** — Open the DMG, drag Kol to Applications and start
  it there. Allow Microphone and Accessibility access for dictation and paste.
  Use the Globe/Fn key if your keyboard assigns media controls to F3 and F4.
- **Linux x86-64** — Use the DEB or AppImage below.

Verify the signature of the specific build before deployment. Development
packages can be unsigned on Windows or ad hoc signed on macOS. Managed
deployment requires an approved publisher and a notarized Mac build.

### Windows PowerShell

Run as the person who will use Kol. New installs default to Program Files
and require a signed installer and elevation. Use `-InstallScope User` for a
per-user copy. Existing per-user installations keep their scope by default.
To install or update with a gateway,
replace the URL and model aliases, then enter your virtual key when prompted.
Setup force-stops Kolboo, imports compatible data once and disables Kolboo at sign-in.
**Finish recording first.** Unsaved recordings may be lost. Use `-KeepKolboo` to leave Kolboo running.

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -Gateway 'https://gateway.example/v1' -Speech 'team-voice' -Text 'team-cleanup' -Cleanup On -PromptKey
```

To update and restart Kol without changing providers, importing data or touching Kolboo, run

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -Import None -Providers Keep -NetworkProxy Keep -KeepKolboo
```

Both commands fetch the setup script from the latest stable release. The script checks for the latest stable app.
Kol 4.2.0 and later can also [update while idle in the tray](docs/windows-setup.md#automatic-updates-on-windows).
Choose Native or Git Bash under **Settings → Appearance → Launch and update method**.
See [Windows setup](docs/windows-setup.md) for unattended deployment and
[LiteLLM budgets](docs/litellm.md#reuse-one-setup-across-computers) for per-user tracking.

### Organization settings

Run the [small Linux service with Docker Compose](service/README.md) to update
your team's gateway and suggested models from a single `.env` file. Connect
under **Settings → AI providers** or enroll during Windows setup.

```powershell
& ([scriptblock]::Create([Net.WebClient]::new().DownloadString('https://github.com/DovieW/kol/releases/latest/download/install.ps1'))) -ConfigUrl 'https://config.example.org' -PromptKey
```

With [managed work keys](service/README.md#managed-work-key), omit `-PromptKey` and `-Key`.
Use `-Org staff` for LiteLLM customer budgets, replacing `staff` with your alias.
Managed keys require Kol and the service at version 4.2.8 or later and an authenticated proxy.

Kol follows these defaults when idle. People can choose other models, keep
personal profiles and pause updates. Only trust a settings service that
can choose the destination for your work key and dictation.

If enrollment is temporarily unavailable, Windows setup finishes and Kol
retries in the background. Existing Kol providers stay available. New
managed setups enable account health and aggregate work usage by default.
Use `-Sharing Off` to opt out or change the switch in Dictation stats.
Read about the [tunnel-only dashboard](service/README.md#optional-dashboard)
and [staged Windows and macOS updates](docs/release-management.md).

### Linux

The Linux build targets x86-64 Ubuntu/Kubuntu 26.04. The DEB installs the desktop
entry and all three executables. The AppImage bundles Qt but relies on modern
system media and desktop libraries.

```sh
sudo apt install ./kol-4.3.0-linux-x86_64.deb
kol desktop
```

Alternatively mark the AppImage executable and launch it directly. With no
arguments it opens the desktop. The `workbench` command requires CLI access and the separate terminal component.
For local development, Windows and macOS build instructions, and platform
test status, see [building and testing](docs/development.md). The old
standalone installer only installs the terminal workbench.

1. Quit any app using the same global shortcuts, including Kolboo. Pick a
   provider and model. The default is OpenAI `gpt-transcribe` with automatic
   language detection. Save a key in your system wallet, reuse an existing
   Transcribe key, or explicitly choose [Desktop Mods](#desktop-mods).
2. Check your microphone. **Test** records up to ten seconds locally, without
   submitting or adding a history item. Kol releases the microphone when idle
   unless you choose to [keep it warm](#microphone-startup).
3. Put your cursor in a text field. **F3** starts and stops a dictation.
   To submit as well, use **F4 instead of the second F3**. Kol sends Enter
   only in paste mode for a toggled recording. Focus checks are optional.
   If the app misses the paste, the latest dictation stays on the clipboard
   by default. Check the field before pasting manually.
4. To cancel a dictation, click **×** on the overlay, click **Cancel** in
   Kol or run `kol recording cancel`. Escape starts unassigned. You can
   [add it as a recording shortcut](#recording-shortcuts).
5. Close the window to leave only the tray app running. Left-click the tray
   icon to open or bring Kol forward. Right-click for the menu, including
   **Quit Kol** to exit. The file engine is started only when needed.

On Wayland, approve the shortcut and keyboard/clipboard prompts on launch.
Kol asks once for paste access. Retry or revoke in **Settings → Shortcuts**. Check the actual assignment shown
there; the desktop can decline or change a requested key. Availability of the
overlay, focus tracking and paste depends on the compositor, portals and target
application.

On macOS, recording needs Microphone access. Automatic paste also needs
Accessibility. Choose **Settings → Shortcuts → Check access** to check this
copy of Kol. If an update leaves Kol enabled in System Settings but the check
still fails, remove the old Accessibility entry and add `/Applications/Kol.app`
again. You can also choose **Copy only** and paste manually.

### Commands

General CLI access is off by default. Enable it in **Settings → Features**
when permitted by your organization. Setup and version checks remain available.
See the [agent and CLI guide](docs/agent.md) for settings, history,
meetings, files, organization status, reliability and release controls.

```sh
kol desktop --tray            # stay in the tray
kol dictate                   # toggle
kol recording quick           # start without the overlay
kol recording cool            # release a warm microphone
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
kol workbench --help          # requires the optional standalone workbench
```

Native operations support a JSON envelope with `--json`; file commands
preserve the original terminal output. `kol settings` shows **file** settings.

### Your workspace

New installations expose Rules and Cleanup settings. AI cleanup starts off.
Meetings and general CLI access start off. The file, YouTube and shared
transcript views require the separately installed workbench. Organization
policy can hide or enable features. See [feature policy](service/README.md#feature-policy).

Use **New** to start a dictation without the overlay, record a meeting,
transcribe a file or enter a YouTube link. Files and YouTube share the
Transcribe CLI job engine and library. Each form starts with your terminal
defaults and remembers its own choices. Dictation and meeting recordings
have their own libraries.

Search with Ctrl/Cmd+F. Scroll down for older items. Use the filter beside
search to combine sources, dates, times, recording length, size, word count,
provider, model, status, audio availability, app and profile. Results update
when other apps change shared transcripts. Unsaved edits stay in place.
Use the folder icon on a saved recording to show it in Explorer, Finder or
your file manager, or open it in the default player.

**Settings → Features** lets you hide Files, YouTube, Meetings, Shared
transcripts, Cleanup and Rules independently. Saved items and terminal
features stay available. To locate an option, type into **Find a setting**
and select a result to jump to the highlighted control. Settings save
automatically. You can enable the Dictate button in **Appearance**.

### Dictation stats

Open the chart icon in Kol. All tabs follow the date range and filters.

* **Saved** estimates typing time at your chosen speed (initially 50 words
  per minute) and subtracts speaking time. Change WPM to recalculate the
  chart immediately. Both sides exclude entries without a known duration.
  This estimate excludes editing and processing time.
* **Tokens** includes counts returned through Desktop Mods or a direct
  connection. **Cost** uses reported charges when available. For OpenAI
  GPT-Transcribe recordings without a reported price, Kol estimates one
  pass at [the list price](https://developers.openai.com/api/docs/models/gpt-transcribe)
  of $0.0045 per audio minute. Discounts and extra attempts can change the bill.
* **Reliability** counts new dictations even when no transcript was
  saved. Compare first-pass success with automatic and manual recovery,
  see which stages failed and check how delivery ended. An input event
  reaching the operating system does not guarantee text reached the editor.
  The tab excludes canceled jobs, test samples and imports.
* **Latency** shows the sample count, median and 95th percentile for each
  observed stage. Start with **Stop to paste dispatch** for the wait after
  speaking. Paste dispatch measures when Kol finishes sending input.
  The destination may render later. Text verification appears only when
  Kol can confirm the inserted text. Delivery can include a settling delay,
  clipboard handling and Enter. When clipboard restoration is enabled,
  Windows can finish it later.
* Durations overlap. Provider times include network travel and local callback
  delays. Speech and cleanup count each request, including retries and
  chunks. The total wait counts each dictation once. Manual recovery ends
  the sample. With fewer than 20 observations P95 is the slowest sample.
  Red highlights stages with at least 20 observations where P95 reaches
  one second and at least twice the median.

Timings use a monotonic clock on Linux, Windows and macOS. New recordings
with saved text keep timing data locally until that text expires or is
deleted. Older history and imports have no latency samples. Reliability uses
separate, content-free outcomes starting in 4.3.0. With work sharing on,
Kol sends aggregate counts, durations and timing buckets to the organization.
Individual stage traces stay on the device.

### Microphone startup

On Ubuntu 26.04 with Qt 6.10.2, Kol prefers the local PulseAudio socket
when available to avoid a native PipeWire device discovery crash at login.
This also works with PipeWire's PulseAudio service. An explicit
`QT_AUDIO_BACKEND` setting takes precedence.

The **Starting mic…** indicator stays visible until audio reaches the
recording. This measures the first saved samples, which may include silence.
The microphone menu shows usage by physical input, including automatic
selections. In **Settings → Dictation → Microphone → Names & priority**,
rename inputs, order backups or exclude a device. With fallback enabled,
Kol tries the pinned mic, saved priorities, the system default, then other
enabled inputs. If a mic drops out, recording continues in the same file
when a backup opens. Speech during the switch can be lost.

The recording overlay appears on the first audio buffer. If the microphone
takes longer than 250 ms to start, Kol shows a spinner until it is ready.
On macOS, Kol uses the microphone’s native format when its sample rate
differs from 16 kHz and converts the audio locally.

**Settings → Dictation → Microphone → Minimum dictation length** silently
discards dictations stopped before 750 ms by default. Choose 0–5000 ms
(0 disables the cutoff). Kol buffers the opening audio in memory and
delays live transcription until the cutoff. Pre-roll does not count toward
the minimum. Meetings, microphone tests and imported audio are unaffected.

Expand **Microphone startup** for slow devices.

- Choose **Run benchmark** under **Microphone startup benchmark**. Kol compares
  your settings with all startup options off. It shows the median time to
  fresh audio over three trials for a first dictation and a repeat start.
  It reports stream reuse, sample rates and pre-roll separately. If every
  option is already off, Kol explains why the configurations match.
- **Compare formats** runs three trials each at 16 kHz and the microphone’s
  preferred format when both are available. Neither comparison saves or sends
  audio, adds a history entry or changes your settings.
- **Keep microphone warm** keeps the device open for 15 or 30 seconds, or 1, 2, 5, 10 or 30 minutes
  after a dictation. Cancelling a recording that started warm keeps the
  remaining time on the original timer. Cancelling a cold start releases
  the mic. Click **Mic warm** to release it early. By default Kol
  discards incoming audio while warm. **Include the last half second** keeps
  up to 500 ms in memory for the start of your next dictation.
- The optional ready sound, warm microphone and pre-roll all start off.

### Recording shortcuts

In **Settings → Shortcuts**, choose **Start, then stop and send**, click
**Add shortcut** and press a key combination. Press it once to start and
again to stop, paste and press Enter. Copy and history modes skip Enter.

For per-app behavior, add **Start, then stop using rules** on another key.
Leave **Settings → Dictation → Auto-enter → Send by default** off to send
only where **Rules → Auto-enter** is On. Turn the default on to send
everywhere except rules set to Off. A matching site overrides its app.
The usual F3 and F4 assignments stay in place.

Choose **Stop and reverse rule** under **While recording** to flip the
current Enter decision once. If the rule would send, Kol only pastes.
Otherwise, it pastes and sends. This respects the current overlay choice
and leaves its timer unchanged. **Start, then reverse rule** pairs both
actions on one key. Copy and history modes still skip Enter.

Hover over the recording overlay to see Cancel, Stop and ↵. Click ↵ to
toggle Enter for the current paste. Blue means on. Gray means off.
If **Enter not sent** appears, check the pasted text and focus the original
input. **Retry** sends only Enter. Choose **Skip** if already submitted.
Starting another recording temporarily hides the delivery prompt. Waiting
dictations keep their order.
**Remember Enter changes** sets how long rule shortcuts reuse a change in
that app or site. Clicking back to the rule clears the timer immediately,
even if you cancel. Each stop renews a temporary change. Choose **This
recording only** to avoid carrying a change forward. A decision stays
fixed during a recording unless you change it.

On Windows, **Settings → Dictation → Dictation spacing** adds a space
between successive pastes in the same input by default. The one-minute
window restarts after each successful paste. You can change the window
or turn spacing off. Kol uses focus events and Enter detection, so editors
that share focus across fields can give imperfect results. The extra
space only affects paste delivery. Saved transcripts stay unchanged.

Each key has one row. To use your existing F3 key, leave **While idle** on
**Start dictation** and change **While recording** to **Stop and send**.
Choose **No action** to clear just one state or use the trash button to
remove the whole row. You can assign up to eight keys to each action.
**Hold (ms)** sets the minimum press duration for both actions in that row.
Use 0 for an immediate press or enter up to 60,000 milliseconds. Releasing
early skips the action. **Hold to dictate** starts after the delay and
stops when you release the key. **Paste last text** waits for key release.

To make holding Escape cancel a recording, choose **Cancel dictation**,
click **Add shortcut**, press **Esc** and set **Hold (ms)** to **600**.
Bare Escape is available only during recording. On Wayland, use a combination
such as **Ctrl+Esc**. Removing the row disables the shortcut.

**Open Kol** applies in both states. **Quick transcribe**
uses the same stop actions, provider, rules, cleanup and delivery preferences.
Use the keyboard icon beside **Add shortcut** or an existing key to choose
a shortcut with the mouse. Windows offers F1–F24, numpad keys and individual
left and right modifiers. A single modifier can trigger even as part of
a combination. Unmodified typing keys take over that key in every app.
For everyday use, choose a function key or combine a modifier with a letter, number, arrow or
navigation key. Kol shows the system assignment once the shortcut is active.
The import preview flags unsupported shortcuts and keeps the other choices.

**Record while processing** is on by default. Once you stop, press F3
again even while earlier messages are processing. Up to five dictations can be
pending (including the one recording). Paste runs in recording order, at the
cursor when each is ready. Kol retries a failed connection, provider check or
rate rejection once after a short delay. If the first item still needs help,
later results wait until you choose **Retry** or **Skip** on the pill or in Kol.

**Settings → Dictation → Retry unanswered dictations** is on by default.
When a provider doesn't confirm the result for a recording of 60 seconds or
less, Kol can resend it once to the same provider and model. Both attempts may
be billed. Turning this off also cancels a pending resend. Kol doesn't
automatically repeat live audio, cleanup, empty speech results or access
failures. `kol diagnostics --json` keeps the failure category and retry events
even when the recording succeeds. These events exclude audio and text.

To try parallel requests, enable **Settings → Dictation → Race transcription
requests** or **Settings → Cleanup → Race cleanup requests**. Both start off.
Kol sends each non-live audio chunk twice to the same model when racing
transcription. This replaces automatic retry. Cleanup can run its own pair
using the winning transcript or a live transcript and any attached screenshot.
Each stage takes the first successful, nonempty result and tries to cancel the
other request. Kol delivers once. Both requests may be billed, and the usage
totals only include winners. Compare similar models and recording lengths in
**Stats → Latency** to see whether parallel requests reduce your P95 wait.

On Windows, ordinary dictation with focus protection off sends Ctrl+V once
to the focused destination, including terminals without accessible text fields.
Turn on focus protection to require a matching field. Automatic Enter checks the original destination by default.

If a missing key pauses dictation, **AI providers** opens setup. Retry uses
the original provider. To switch before the first audio chunk succeeds, choose
a non-live model in **Settings → Dictation**, then select **Use** beside the
new provider name in the pause banner. Confirm the upload to resume delivery.
Changing the default alone leaves pending recordings with their original provider.

A failed paste retries only delivery. If only Enter failed,
retry sends just Enter. Kol pauses paste while its own window has focus.
Use **Minimize Kol**, focus the destination and click **Retry** on the pill.
For a paused paste you can also choose **Copy instead** and paste manually.
**Use original** skips a failed cleanup. Turn off **Record while
processing** to wait for each dictation to finish before starting another.
Use `kol recording status --json` to see `capacity`, `canStart` and `jobs`
in delivery order. Each job reports its ID, stage, issue and image status.
`windowOpen` shows whether the main window has initialized and is still
connected to the tray, even when minimized.
The pending paste queue is discarded on exit and never replayed on startup.

### History and spelling

Canceling a dictation while recording saves an **Audio only** entry by default.
Choose **Transcribe** later to add text to the same entry and keep its original audio and timestamp.
Turn off **Save canceled recordings** under **Settings → Data & privacy** to
discard future cancellations. Turning off **Save audio** also disables this
feature. Live models may already have streamed audio before cancellation.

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

### LiteLLM budgets

In **Settings → AI providers**, add your gateway as an OpenAI-compatible
provider or open an existing one. Choose **LiteLLM budgets → Set up**.
Use **Customer** for an existing customer ID, or **Organization member**
for a separate allowance per person in a LiteLLM customer organization.
**System username** shows the ID Kol will send. **Custom ID** lets you use
one stable ID across different logins. Sharing is off by default.

Set the limits in LiteLLM and give Kol a virtual key. The
[rollout guide](docs/litellm.md) covers automatic enrollment, a reusable
settings file and how to check that the gateway is counting spend.

### Recording overlay
Open **Settings → Appearance → Style overlay**. **Default** is the editable
base overlay, previously called Personal. It starts with a Graphite capsule
and Ribbon animation, green when recording and coral when loading.
To save a variation, choose **New overlay preset**. To delete a custom preset,
select it, reopen the preset menu and choose **Delete overlay preset**.
Older presets remain usable by profiles and rules that reference them.

![Recording and loading styles, preview and motion controls](assets/recording-overlay.png)

- Choose **Recording** or **Loading** to edit that part of the preset.
  Select a card to browse 31 styles. **Copy once** copies the style and
  motion without changing any links.
  Recording follows the microphone by default. For spinning Fireflies
  while speaking, choose **Loading loop** for recording motion.
- **Link settings** shows both values for every setting. New presets share
  all compatible settings except animation style, animation color,
  motion source, speed and border color. Uncheck a row to edit the two values independently. Both
  keep their current value. To link rows again, check them, choose which
  tab’s values to keep, review the changes and select **Apply**. You can
  also select a group or the whole list. Each preset remembers its links.
  For example, uncheck **Shape** to give Loading its own outline while
  keeping the position, width and height in sync. The reset arrow restores
  a default without changing the link.
  [See the checklist with Animation speed unlinked](assets/overlay-links.png).
- **Recording time** shows elapsed time after 15 seconds. Use the gear
  beside the switch to set a delay from 0 to 3,600 seconds. Zero shows
  the timer immediately. The linked Loading switch shows the final length
  as soon as recording ends. Only Recording uses the delay.
- **Smoothness** defaults to 35% for distinct syllables and a soft falloff.
  At 0% the motion tracks the input directly. **Animation speed** ranges from
  25% to 500% and defaults to 155% for recording and 250% for loading. When motion sources are linked, microphone levels map
  to simulated levels during Loading and a loop maps to a loop. Smoothness
  also applies to simulated levels. Neither setting affects recorded sound.
- Choose one of eight positions or Off and one of 18 shapes. Unlink
  **Overlay size** to set width and height separately. A percentage above
  the preview indicates when the editor has scaled it to fit.
  **Pop out** shows the actual size on the desktop when idle.
- Try quiet or normal speech, office noise, or bus and plane noise.
  These simulations use a bundled speech sample. **Use last recording**
  instead previews up to 12 seconds of local levels without playback or upload.
- Choose **Background → Transparent** to remove the fill and shadow while
  keeping the border. Adjust **Background opacity** to restore the fill.
  **Mix colors** edits the current selection and leaves presets intact.
  Name a two- or three-color gradient and choose **Save copy** to reuse it
  from **My gradients** in other pickers. Applied colors survive deletion
  of their saved copy.
- Both tabs group settings under **Layout**, **Animation**,
  **Background & border**, or **Indicators & controls**. Use the gear
  beside **Show status words** to select stages
  such as uploading and pasting. The microphone
  startup indicator and required actions always appear when the overlay is on.
  Turn off **Show status words** for a silent spinner without a startup label.
  **Show dictated words** places available live text above the meter.
  Scroll over the text in either direction to review it. Return to the end
  to follow new words again.
  **Motion preference** defaults to **Always animate**. **Reduced** retains audio feedback
  and stops decorative motion. **Follow system** uses the desktop preference.
- In Appearance, linked colors tint text and surfaces using the app accent. Unlink colors for separate foreground and background
  choices, including gradients. Scrolling uses your wheel or trackpad input
  automatically.

**AI providers → Test provider** sends a synthetic “Hello” through the displayed
model and account. Provider charges may apply. The test uses no microphone,
personal vocabulary, cleanup, clipboard or history. The bundled sample was
generated with FFmpeg's Flite filter and the SLT voice.

### Screenshot context

**Settings → Cleanup → Allow screenshot context** is **off** by default. This
switch applies to every app and site. To opt in individual destinations, turn
it on, leave **Profile screenshot → Off**, and choose a screenshot mode under
**Rules → Apps** or **Rules → Sites** in Kol. Cleanup sends the image with
your text to the selected cleanup provider, which can be a cloud service.
The browser popup alone cannot enable image capture.

- **Active window** targets the window active at recording start. Kol does
  not substitute the whole screen if this fails.
- **Full display** captures the display active at recording start, including anything
  visible on it. It may include the pill.
- **Select while recording** and **Select after recording** freeze and dim
  the display active at start or stop respectively. Drag over what you want to send. Only the
  selection is used, without the pill. Press Esc, right-click or use the
  crossed-out image control on the pill to skip the image, not the audio.

Kol keeps the image in memory and leaves it out of the clipboard and history.
The cleanup provider's own policies apply. If automatic capture fails or isn't ready,
choose **Retry** or continue without the image. A late automatic image won't
be sent until you choose. A completed manual selection confirms that crop.
Reprocessing a saved dictation does not recapture the screen.

If you change destinations while recording, Kol drops the original image.
A new capture requires an explicit **Screenshot** choice on the destination
rule. For a browser tab, set this on the matching desktop site rule. Inherited
settings alone don't trigger a new capture. Skipping the first image skips
the replacement too. If the new capture fails or focus changes during capture,
cleanup continues with text alone.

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

**Keep transcript on clipboard** is on by default. After automatic paste,
the latest delivered text stays available for **Ctrl+V** or **⌘V**. A new
copy or dictation replaces it. This also applies when saved text is off.
Clipboard history, managers and OS sync may retain earlier text. Kol leaves
those system settings alone. History-only dictation leaves the clipboard
unchanged. When Kol itself has focus, automatic delivery is skipped by default.

Turn the setting off to restore the previous clipboard after automatic
paste when supported. Explicit copies still replace the clipboard. Plasma's
Klipper integration always keeps the text. Without a clipboard portal,
Wayland can restrict clipboard access for background applications.

For manual recovery, choose **Copy last text** in Kol’s tray menu or run
`kol recording copy-last`. Both copy the last saved transcript without
typing into the active app. This requires saved text.

**Check focus before pasting** is off by default. Turn it on to stop delivery
if the app or supported browser context changes before paste or Enter. It may
not distinguish panes in one terminal. Clipboard history can retain text.

Kol selects the platform integration. On Plasma Wayland, an available ydotool
user socket and Klipper can handle paste (Ctrl+Shift+V in terminals, Ctrl+V
elsewhere). If Klipper disappears, Kol uses `wl-copy` and `wl-paste` from
`wl-clipboard` to write and verify the text before sending the shortcut.
Install `wl-clipboard` for this fallback. Old saved delivery modes
are respected. A sent keystroke does not prove a particular app accepted it.
Use F3 instead of F4 when you want to review before submitting.

On Windows, ordinary paste sends Ctrl+V once. Kol gives a slow destination
up to 1.8 seconds to read the text before offering the next queued result.
With clipboard retention off, Kol restores the previous item after a
confirmed read. An unknown or missing read leaves the text available for
manual paste. A newer copy takes precedence. With focus checks off, an
unsupported item such as a virtual file is replaced by the transcript.
Protected items still pause paste. With focus checks off, if Windows
cannot verify a send destination before Ctrl+V, Kol tries ordinary paste
at the current cursor and skips Enter. Once Ctrl+V is dispatched, Kol
never sends it a second time automatically.

On Windows, **Settings → Shortcuts → Check clipboard availability before
pasting** is on by default. After writing the transcript, Kol checks whether
the clipboard can be opened. If it stays busy, Kol retries at least twice
over a window of about half a second. If it remains locked, Kol skips both
Ctrl+V and Enter. Kol never repeats Ctrl+V automatically.

By default, Windows auto-send waits 220 ms after Ctrl+V before attempting
Enter. Kol still checks the destination, but a slow app may receive Enter
before it finishes pasting. To require a clipboard read, turn on
**Settings → Shortcuts → Wait for paste before pressing Enter**. Kol then
skips Enter if it cannot confirm a read within 1.5 seconds. Some apps paste
without a detectable read. **Check focus before pasting** uses stricter text
verification instead when enabled.

When the overlay opens under your pointer, move off the pill and back
to show hover controls. Recovery actions remain visible.

### Error reports

PowerShell setup with `-ConfigUrl` enables automatic error reports after
successful HTTPS enrollment. Use `-Diagnostics Off` (or `-NoDiagnostics`) or turn off **Send errors
automatically** under **Settings → Data & privacy**. Reinstalling preserves
that choice in the default `-Diagnostics Auto` mode. Use `-Diagnostics On` to re-enable sharing. With sync active, Kol sends new local error events across
the app to the enrolled organization. Automatic and manual reports include
the current work provider’s account ID (system username or custom ID) when
configured and supported. Use `-NoIdentity` to omit the ID from both gateway
requests and reports. Reports include timestamp, event
and reason codes, OS and the version and revision that recorded each error.
Manual submissions can include an error already sent automatically. Delivery failures can also
include the registered Kol stop shortcut, action, focus mode, retry state,
last delivery stage and Windows focus check. Unrecognized bindings appear
as `custom`. Audio, dictated text, clipboard contents and keys are excluded. Network infrastructure can see the
source IP. Delivery is best effort. To share up to 20 recent errors
once, select **Send recent errors**. **Export** saves a fuller local log.

### Profiles

Choose **Global settings → New settings profile** in the toolbar.
Choose its parent, then edit the settings you want to override. Use the
**Edit settings profile** menu item to change the parent or restore inheritance for individual settings.
A profile can choose the microphone, fallbacks, input format, ready sound,
language, speech model, spelling, replacements, recording queue, delivery,
cleanup and overlay.
Shortcuts, wallet access, permission switches, retention, warm microphone
and app appearance stay global.

In **Settings → Cleanup**, choose or create a reusable cleanup profile.
It holds the provider, model, instructions, reasoning, service tier and
screenshot choice. Editing a named cleanup profile or overlay preset changes
it everywhere it is used. Create a copy first to experiment. The global
screenshot switch always takes precedence.

### App and site rules

Dictate once in the destination app. In **Settings → Rules**, choose
**Use last app** or enter its application ID (KDE), window class (X11), or
executable path (Windows) or bundle ID (macOS). Process names are supported
as a fallback. Matching ignores case. On macOS, enable Accessibility first.
Kol needs a desktop that exposes the active app.

Kol starts with global settings, applies the toolbar profile and its parents,
then layers on the app’s profile and individual app overrides. Each chain
runs from parent to child. For example, use one Work profile for two apps,
then assign a different overlay to your editor and turn cleanup off in chat.
The last matched setup is shown in Rules.

**Inherit** follows the earlier settings. **Paste at cursor** pins paste for
this app or site even if you later change the default to copy or history only. It
still needs system permission and respects focus checks. To stop pasting
everywhere, clear any pinned paste choices as well.

To use site rules, install Kol and connect one Chrome or Chromium profile.

1. Choose **Settings → Rules → Sites → Download extension ZIP**. Kol registers
   the local helper for your user account and reveals `kol-chrome-<version>.zip`.
2. Open `chrome://extensions`, turn on **Developer mode** and drag the ZIP
   onto the page. If Chrome requires a folder, extract it and choose **Load
   unpacked**. Select the folder containing `manifest.json` and keep it in
   place. The desktop dialog confirms when Chrome connects.
3. Add, edit or remove full site rules under **Settings → Rules → Sites**.
   The desktop editor offers the same settings as **Apps**, including
   profiles, overlay, microphone, language, delivery, automatic Enter,
   transcription, cleanup and screenshot mode.
4. In Chrome, choose **Kol → Open in Kol** to open the full editor for the
   displayed address. The popup also has quick overrides for transcription,
   automatic Enter and cleanup. Older rules saved in Chrome or Browser Mods
   stay in their original store and remain editable in the popup.

If you already installed the extension or moved Kol, choose **Connect
browser** and open the extension. You can also register the helper by
running `kol browser install` from the installed location.

Kol applies app rules, then the selected browser store's quick overrides,
then desktop site rules. Within each store, a more specific path overrides
only the settings it supplies. For example, `https://example.com/chat` covers
`/chat/room` and excludes `/chatty`, other subdomains, schemes and ports.
Queries and fragments don't affect matches. Only regular web tabs are supported.
Chrome checks saved addresses locally and returns matching indexes, quick
overrides and an opaque target token. The current page URL stays in Chrome
during dictation. **Open in Kol** passes the displayed site or path to Kol.

**When you switch apps or tabs while dictating**, the microphone, recording
overlay and delivery settings come from where you started. At stop, Kol uses
the destination’s cleanup instructions and replacements. File transcription
can use the destination's file model and language before the first upload.
An existing live transcript is reused without sending the audio again.
If you move from a file model to a live-only model, Kol finishes with the
original file model. There is no extra confirmation step.

Auto-enter is opt-in for toggled dictation. **Allow Enter after switching apps**
is on by default. When a rule or the overlay requests Enter, Kol can send it
to the newly focused destination unless focus protection blocks delivery.
Turn this setting off to suppress automatic Enter after switching destinations.
F4 explicitly requests send in paste mode.
By default, F4, overlay Enter and rule-based Enter skip text readback.
Windows waits for a clipboard read, but an editor can still read the text and ignore it.
With checks on, switching tabs or navigating can pause delivery.
Unsaved rule edits stay in the extension while the popup is open. Save
before closing the popup to use them on the next dictation.
Without the helper, Chrome uses desktop settings and app rules
with automatic Enter suppressed. If the helper reports a rule error, reconnect
or change storage before dictating. File jobs and retries do not use live rules.

### Moving from Kolboo

On Windows, [managed setup](docs/windows-setup.md) can copy compatible data
and disable Kolboo at sign-in. For interactive choices, including which
provider keys to transfer, follow the steps below.

Close Kolboo. Open **Import from Kolboo → Choose items** during first setup
or in **Settings → Data & privacy**. Select your Kolboo folder if needed.

1. Choose transcripts and corrections, recordings, settings, shortcuts and
   spelling hints separately. Set **History type → Dictations only** to skip
   meetings. To import just text, deselect recordings. Kol keeps text and
   audio without a count or age limit by default. Existing retention settings
   still apply.
2. Review **Providers and keys**. Kol can add compatible custom providers
   and missing models. For each provider, skip it, keep the current key,
   import a missing key, explicitly replace one or enter a new key.
   The default for eligible providers is to fill missing keys. Wallet
   transfers require confirmation and the original local Kolboo folder.
   A settings backup alone cannot supply wallet keys.
3. **Move to Kol** is the desktop default for recordings. Kol copies the
   transcripts, verifies the recording files and removes the transferred
   audio from Kolboo. Its history index stays intact. Choose **Copy to Kol**
   to leave the audio there too. Common PCM and floating-point WAVs,
   including 48 and 64 kHz sources, are converted for playback as needed.
4. Click **Preview**, review the counts and approve **Import**. The preview
   distinguishes missing audio, damaged or unsupported files and retention
   exclusions. Text can still come across if Kolboo already removed a WAV.
   The preview explains skipped or conflicting shortcuts. Stop leaves
   completed batches in place. Repeat from the same folder to pick up
   missing items without duplicating existing ones. Repeating an import from
   Kol 3 also labels matching entries **From Kolboo** for filtering. Files
   you already copied stay independent, even if you move new recordings.

Use **Moved recordings → Return to Kolboo** to put the original recordings
back. Text stays in both histories. Kol leaves conflicting files untouched.
**Return recordings before deleting them or enabling an expiry that would
remove them from Kol.** Moved originals follow Kol’s audio retention.

The terminal previews by default and copies unless you explicitly request
a move. Quit the tray app before applying a terminal import. Use the desktop
for per-provider and wallet choices.

```sh
kol import --settings --shortcuts --words --history --audio
kol import --history --audio --dictations --move --json
kol import --history --audio --dictations --move --apply --confirm PREVIEW_TOKEN
kol import --restore
kol import --restore --apply
```

## Meetings

With everyone’s permission, select **New → Meeting**. Name the meeting and
pick a microphone. **Include computer audio** is optional and starts off.
Headphones help prevent echoes. **Live transcription** streams speech on
live models. Other models receive short audio segments while you record.
Turn transcription off for local audio and notes only.

![Meeting view with example captions, editable notes and microphone controls](assets/meeting.png)

The recorder fills the Kol window and keeps the controls in view. Pause
to leave a draft. Resume adds another take. Finish keeps the meeting in the
library. Notes and title changes save automatically. The camera saves a
screenshot locally with the meeting. Meeting audio, notes, captions and
pictures stay until you delete the meeting, independently of dictation
retention.

- Live captions follow the speaker until you scroll back. Saved meetings
  open at the beginning. Scroll in either direction or jump to the first or
  last caption with the arrows. Select a timestamp to play from that point.
- Closing the window during capture minimizes it. Use the floating controls
  to mute either source, take a screenshot, return to Kol, collapse the bar
  or hide it. Drag the handle to move it. Change the default position or
  disable the bar in **Settings → Features → Meeting controls**.
- For computer audio, Windows uses the default playback endpoint, macOS 13+
  uses ScreenCaptureKit with system recording permission, and Linux needs
  `parec` from `pulseaudio-utils`. Check both meters after switching devices.
- If a connection drops, Kol continues recording locally, reconnects, and
  sends unfinished segments to the chosen provider. Lost responses may
  incur another charge. After a persistent failure, check the account
  or connection and retry missing audio from the meeting. Reopening Kol
  recovers interrupted drafts without starting another upload.

For live transcription in Browser Mods or an audio pipe, see the separate
[meeting integration protocol](docs/meetings-v1.md).

## File transcription

With the optional workbench installed and the features enabled, the **New** menu has separate File and YouTube forms. These and the terminal workbench handle local audio/video,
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

The standalone `transcribe` executable embeds a Bun runtime. It runs without a separate npm, Node.js or Bun installation.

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

Personal use requires no Kol server. The optional organization service
provides configuration, update policy and reporting. See the
[assessment](docs/cybersecurity-assessment.md) for the data flows.
The native library on Linux is in
`${XDG_STATE_HOME:-~/.local/state}/kol` (other systems use the app's local
data directory). Use `KOL_HOME` for an isolated native profile. Keep it
private. Kol compresses new retained audio as Ogg Opus. Existing WAV files
remain playable. Local recordings, settings, the spelling list and SQLite
databases rely on operating system protection. Protect them with your OS account and disk encryption.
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

See the [Kol 4 verification log](docs/kol-4-verification.md) for fixes, performance
measurements and outstanding hardware checks. The [build guide](docs/development.md)
covers native builds, packaging and offline tests. The [architecture guide](docs/architecture.md)
covers process and data boundaries.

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
