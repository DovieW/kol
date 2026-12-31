# Managing Kol from a terminal

The native CLI ships with the desktop. General commands start disabled.
Enable **Settings → Features → Command line** or run `kol setup --cli on --apply`
when local policy permits. Managed deployments require an administrator grant
if `featureCli` is locked. Use `kol setup --cli off --apply` to disable local access.

Use the **native CLI** included with the desktop for these commands. The standalone `transcribe` executable manages the file workbench. Run commands as the signed-in user. Start with the local capability list and a read-only health check.

```sh
kol schema
kol agent --json
kol doctor --json
kol settings list --json
kol library --help
kol queue resolve --help
```

`kol schema` includes the original commands and a `control` object. `kol agent --json` returns that object under `data`. Its `operations` map describes parameters, types, required fields, effects and whether a running desktop is needed. `kol agent queue.changeSpeech` and `kol queue change-speech` address the same operation. Multiword flags use hyphens on the command line and camel case in JSON. A positional ID maps to `id`. Use `--stdin` to pass one UTF-8 JSON object, up to 2 MiB. Specify each parameter once.

For these control operations check both the exit code and `ok`. Success includes `data`. Failure includes `error`. The original `kol schema` is a plain JSON object. Legacy commands such as bare `kol settings` and `kol doctor` require the optional standalone workbench. Use `kol settings list --json` and `kol doctor --json` for native operations.

| Option | How to use it |
| --- | --- |
| `--content` | Explicitly read private data such as transcripts, settings text or local paths. Credentials are never returned. |
| `--preview` | Validate a settings or saved form change without writing. This is the default for those edits. |
| `--apply` | Commit a reviewed change or invoke an operation with side effects. |
| `--confirm` | Also required for sensitive actions including deletion, sending keystrokes, sharing data, starting paid requests and changes flagged in a settings preview. |
| `--if-revision REV` | Apply a settings edit only if the stored settings still match the preview. Read again on a conflict. |

These options apply to the operations listed under `control`. Older direct commands retain their own syntax. In particular, `history show` prints private content and `history retry` immediately requests transcription. Avoid putting secrets or transcript edits on the command line. Supply them through a private pipe to operations marked `stdin`.

## Inspect, explain and change settings

```sh
kol settings get language provider model --json
kol settings get language --global --json
kol settings explain provider model paste --app editor --site https://example.org/chat --json
kol settings explain device --json
kol profiles id --json
```

Read `settings.keys` from the schema for defaults, scope, mutability, availability, nested fields, allowed values, limits and effects. The ordinary read resolves the active profile and presets. Use `--profile ID` for another profile. An explanation can include app and site rules and the ordered microphone IDs. A destination supplied for explanation does not change focus. Use `recording trace` to inspect the last actual delivery.

A patch contains just the fields to change. Use `--global` to edit the base settings. Arrays replace complete arrays. Read them with `--content` and preserve unrelated entries and managed fields. Keep the resulting JSON private. These examples use Bash and jq.

```sh
change='{"timer":true,"timerDelaySeconds":15}'
preview=$(printf '%s' "$change" | kol settings patch --global --stdin --preview --json)
printf '%s' "$preview" | jq '.data'
rev=$(printf '%s' "$preview" | jq -er '.data.revision')
printf '%s' "$change" | kol settings patch --global --stdin --if-revision "$rev" --apply --json
kol settings get timer timerDelaySeconds --global --json
```

Check `requiresConfirmation` before applying a change. Retention edits can remove saved material. Use `kol history usage --days 30` first. Use `settings reset language --apply` for the global factory value. Use `settings inherit language --profile ID --apply` to remove just the named profile override. Leave out `--apply` to preview either change. Settings validation uses the same preferences and profile code as the window. With Kol stopped, supported changes use the session lock. Operations that need a live platform hook tell you to open Kol.

`shortcutHoldMs` is a global object keyed by the requested portable key
combination. Values are whole milliseconds from 0 to 60000. Zero and
missing entries fire immediately. A delay applies to both actions for that
key. Read and preserve other entries when replacing either `shortcutBindings`
or `shortcutHoldMs`. Add a recording action for `Esc` before setting a delay
or include both edits in a single patch. Bare Escape starts unassigned and
requires a platform that can register it during recording only.

`keepTranscriptOnClipboard` defaults to `true`. Set it to `false` to request
restoration after automatic paste. Copy and history-only delivery retain
their existing behavior. On Windows, `checkClipboardAvailability` defaults
to `true` and controls the access check before Ctrl+V. `requireClipboardRead` defaults to `false` and controls the
Windows safeguard before sending Enter.

## Find a transcript and export an excerpt

```sh
kol library list --from 2026-12-14 --to 2026-12-20 --limit 25 --json
kol library list --source history --filters '{"hasAudio":true}' --order oldest --json
kol history info ID --json
kol library read ID --source history --field raw --search meeting --limit 240 --content --json
kol library export ID --source history --field raw --search meeting --limit 240 --output excerpt.txt --content --apply --json
```

Replace `ID` with the returned ID and use its `source`. Sources are `history` (including imports), `meeting`, `file`, `youtube` and `shared`. Supply the returned `--scope` for a shared item when needed. A list omits private text unless requested. Pass its `next` object as `--before` with the same filters for another newest-first page. Use `--offset` for oldest-first pages. A page can contain 1–100 rows. Disabled sources are listed separately. The schema lists filters including duration, word count, profile and audio availability.

For history, choose `text`, `raw`, `edited` or `cleaned`. Meetings also support `timestamps` and `notes`. Text offsets count UTF-16 units. A search selects the first case-insensitive match at or after that offset. Continue at `offset + length` while `more` is true. A library export creates a new UTF-8 file and refuses to overwrite one. Reading or exporting saved text requires no provider. To copy an excerpt to the local clipboard use `library copy` with the same selection, `--content --apply --confirm`.

## Compare periods without opening transcripts

```sh
kol stats models --days 0 --json
kol stats --from 2026-11-01 --to 2026-11-30 --model gpt-transcribe --wpm 50 --json
kol stats --from 2026-12-01 --to 2026-12-31 --model gpt-transcribe --wpm 50 --json
kol stats latency --days 30 --json
kol stats reliability --days 30 --json
```

Use a model ID from your own report. The date range uses local dates. The default is 30 days. Numeric filters follow the order in `statsFilters` starting at zero. For example `--source 1 --length 1 --week 1` selects new recordings under 30 seconds on weekdays. Each tab uses the same report so an agent can compare chart data and totals in one call. `--wpm` changes this query only. Persist it with `kol stats typing-speed --wpm 55 --apply`.

Check sample counts, missing totals and estimated prices before comparing cost, tokens and P95. P95 with fewer than 20 observations is the slowest observation. The reliability section covers new recorded outcomes, including jobs without retained text. The latency section covers timed dictations and separates single and parallel requests. Changes in recording length, provider and network conditions can affect comparisons.

## Diagnose one failed job

```sh
kol queue status --json
kol queue result ID --json
kol recording trace --json
kol organization reporting --json
kol diagnostics recent --json
```

Check the shortcut, resolved stop action, profile or rule, focus check and delivery stage. A dispatched shortcut alone cannot confirm text appeared in the target editor. Check pending enrollment and credentials before retrying a provider failure. Never retry the entire queue in response to a single failure.

For a paused queue item, `kol queue resolve ID --action retry --apply --confirm` requests another attempt. For a saved recording, `kol history retry ID` uses the original selection and `--current` uses current settings. `history retry-once` takes a one-time provider and model. Reprocessing can incur a charge. Poll `queue result` for completion. Edit a saved transcript with `history edit ID --stdin --apply` and a JSON object containing `text`. This preserves the original transcript.

## Desktop and workbench coverage

Use `kol GROUP --help` for parameters, required inputs and effects. Commands in this table omit flags for brevity. Use `kol schema` to discover availability on the current operating system. Names in the last column are repository test targets or scripts in `tools/`.

| Window or workflow | CLI commands | Verification |
| --- | --- | --- |
| Welcome, feature switches, window, tray and quit | `app open`, `app onboard`, `app dismiss`, `app quit`, `settings get`, `setup` | `settings_window_test`, `tray-smoke.mjs`, `control-smoke.mjs` |
| Profiles, rules, delivery precedence, shortcuts, overlay presets and custom cleanup | `settings list/get/explain/patch/reset/inherit`, `profiles id` | `profile_test`, `shortcut_test`, `control_test` |
| Microphones, priority, startup and level tests | `devices list/benchmark/stop-test`, `recording command --command test`, `settings explain device` | `audio_test`, `linux-smoke.mjs` |
| Dictation, hold, stop, send, Enter choice, cancel, copy and paste last | `recording status`, `recording command`, `recording enter`, `recording trace` | `dictation_test`, `windows_paste_test`, `insertion_test` |
| Waiting jobs and paused failures | `queue status/result/change-speech/resolve` | `dictation_test`, `control-smoke.mjs` |
| Provider configuration, model lists, Desktop Mods, identity, sample tests, credentials | `providers list/id/add/username/mods/refresh/test`, `auth status/save/remove`, `settings patch` | `provider_test`, `organization_test` |
| Work setup, sync, reporting, error export and manual resubmission | `setup`, `organization status/refresh/connect/defaults/cancel-pending/reporting`, `diagnostics`, `diagnostics recent/send` | `setup_test`, `organization-smoke.sh`, `enrollment-smoke.mjs` |
| Permissions, system shortcuts, Chrome and Chromium integration | `paste status/grant/revoke`, `shortcuts status/configure`, `browser status/install/export/add-rule` | `portal_test`, `shortcut_test`, `browser-smoke.cjs` |
| Appearance, Recording and Loading, timer and preview | `settings get/patch`, `overlay example/levels` | `overlay_test`, `settings_window_test`, `window-smoke.mjs` |
| History, meetings, shared, files and YouTube in one list | `library list/read/export/copy` | `library_test`, `control_test`, `control-smoke.mjs` |
| Saved dictations, corrections, cleanup, original text, metadata, audio and retention | `history list/show/info/edit/play/reveal/usage/retry/retry-once/retranscribe/cleanup/delete`, `settings patch` | `dictation_test`, `library_test`, `control_test` |
| All nine statistics views, filters, typing speed and sharing | `stats words/dictations/speaking/saved/latency/reliability/models/tokens/cost`, `stats typing-speed/sharing` | `control_test`, `settings_window_test`, `agent-audit.mjs` |
| Meetings, microphone and system audio, captions, notes and screenshots | `meeting start/status/mute/pause/finish/stop-transcription/retry/screenshot/remove-image` | `meeting_test`, `meetings-smoke.mjs` |
| Meeting library, export and playback | `meeting list/detail/lines/text/edit/revise/play/reveal/delete`, `library export` | `meeting_test`, `control_test` |
| Shared transcripts and attachments | `shared list/get/create/edit/export/delete` | `workbench_test`, `control-smoke.mjs` |
| File and YouTube defaults, terminal defaults and model choice | `forms schema/file/youtube/terminal`, `files providers/preview`, `workbench --help` | `workbench_test`, `control-smoke.mjs`, `npm test` |
| File and playlist queue, progress and reprocessing | `files create/list/detail/start/pause/pause-all/restart/duplicate/rename/completed/delete`, `run/resume/restart` | `workbench_test`, `npm test` |
| Saved file results, editing, comparison and export | `files edit/compare/export`, `library read`, `compare/export` | `workbench_test`, `npm test` |
| Kolboo migration, audio recovery and key transfer | `migration inspect/preview/apply/status/cancel/restore`, `import`, `setup` | `import_test`, `import-smoke.mjs`, `setup_test` |
| Startup, update channel, version, mirror, update and rollback | `settings get/patch`, `setup`, `update status/channel/source/check/rollback/resume` | `windows_update_test`, `test-setup-windows.ps1`, `test-rollback-macos.sh` |

### Details that affect automation

* Use `meeting start ID` to resume a paused meeting. Query `meeting lines` for timestamped revisions. Editing notes requires the current version. Revising one line requires its prior text. Only installed capture backends and authorized devices can provide audio or screenshots.
* Saved file and YouTube forms use separate state. Read `forms schema`, preview a JSON object such as `{"changes":{"language":"es"}}` with `forms file --stdin`, then add `--apply`. `files start` resumes a paused job. Poll `files detail`. Use `files compare --left ID1 --right ID2 --local --content` for a local text diff. Model comparison sends both transcripts to the selected provider. `files edit` changes the text version and keeps the original provider JSON. Use `shared export` to save an attachment for local playback.
* `auth save` takes a JSON object containing the provider and key over stdin. `auth status` checks availability without returning a key. Provider sample tests and transcription retries can be billed. Organization administrators can query [customer spend](../service/README.md#litellm-budgets) through the separate tunnel. The desktop has no LiteLLM administrator credential.
* Device access, the system credential store, shortcut registration, desktop input, browser installation and macOS privacy settings can require a local prompt. A successful request to open a system panel only confirms it opened. Check the corresponding status afterward. Linux uses package updates. Windows and macOS support [release management](release-management.md).
* Run `node tools/agent-audit.mjs build/kol` after adding a command or Stats tab. The audit checks window and workbench routes against the schema and the original CLI equivalents. `control_test` compares every native settings default to its schema entry and tests persistence, validation, redaction and stale revisions. On Linux, `xvfb-run -a dbus-run-session -- node tools/control-smoke.mjs build/kol` exercises an isolated profile with Kol stopped and running.
