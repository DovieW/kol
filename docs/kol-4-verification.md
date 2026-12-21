# Kol 4.0 verification

This log tracks the changes from 3.0.1 and the checks for each area.
The [build guide](development.md) has commands for repeating the tests.
The [user guide](../README.md) explains the new controls and defaults.

## Findings and fixes

| Area | What changed | Evidence |
| --- | --- | --- |
| Slow microphone startup | Previously a new capture could look ready while the device was still opening. **Starting mic…** lasts until audio reaches the writer. Diagnostics separate dispatch, discovery, opening, first buffer and first write. Compare native and 16 kHz formats locally. Sound, warm input and the optional half-second buffer start off. | `audio_test`, `tst_AudioSetup`, `tools/capture-perf.mjs` |
| Recording controls | The timer has a reserved width. Stop and Cancel retain the recording ID from the press, including when a shortcut starts another recording before release. Usage counts follow the actual microphone, including automatic selection. Quick transcribe skips the floating overlay. | `dictation_test`, `library_test`, `tools/window-smoke.mjs` |
| Shortcuts and delivery | Idle and recording actions can share keys. Conflicts within one state are explicit. Setup shows the assigned bindings. The queue preserves order across slow requests, clipboard contention and retries. Copy and save modes do not send Enter. | `shortcut_test`, `tst_ShortcutGuide`, `insertion_test`, `tools/linux-smoke.mjs` |
| Uneven animation | The recording meter and preview share a time-based response with 50% smoothness by default. Reusing the shell, bars and particle coverage reduces painting. Silent meters can rest. Reduced motion retains microphone feedback. | `overlay_test` covers syllables, silence, caching and fractional scaling |
| Overlay editing | Three presets, separate recording and loading choices, matching, 21 styles, eight shapes, eight screen positions, independent width and height, backgrounds, borders and status stages. Advanced controls start closed. The stage picker keeps the preview visible. Re-enabling an empty selection restores the defaults. | `tst_OverlaySettings`, `overlay_test`, desktop preview and 760 × 540 window checks |
| Settings and navigation | Circular swatches, linked or independent palettes, provider logos and library icons. Search opens the correct section and highlights the control. Desktop Mods stays hidden when absent. The scroll multiplier was removed. Wayland finger scrolling uses the system line distance when pixel deltas are tiny. | `tst_Theme`, `tst_ColorSetting`, `tst_SettingsSearch`, `tst_ProviderPanel`, `scroll_test` |
| Profiles and app rules | Global defaults, parent profiles, active and app profiles, local overrides and supported site fields resolve in order. Cleanup and overlay settings can be shared. Permissions, retention and screenshot authorization remain global. | `profile_test`, `tst_Profiles`, `tst_Autosave`, `tools/rules.test.mjs` |
| History | Continuous paging uses stable cursors. Duration and word counts accompany results. Filters cover source, time, size, model, profile and more. Local playback and file reveal are distinct. Outside writes refresh results without replacing an unsaved edit. | `library_test`, `workbench_test`, `tst_TranscriptEditors`, `tests/workbench.test.ts` |
| First steps and transfer | A collapsed importer explains what can be selected. It separates missing files from unsupported formats. A repeat import can add audio, recognize old copies and preserve edits. Move keeps the source history and verifies each original. Return avoids overwriting conflicts. A Windows hard-link regression has a dedicated test. | `import_test`, `tools/import-smoke.mjs`, isolated 3.0.1 upgrade |
| Provider import | Each compatible provider has a separate key choice. Wallet transfers require confirmation on the original computer. Existing keys are kept unless replacement is selected. Backups allow new keys. | `import_test` with synthetic configuration and a preview using mock provider metadata |
| Meetings | A dedicated recorder keeps drafts, notes, separate takes and local screenshots. The mini controls support independent mute, collapse, drag and hide. Changing the playback device preserves mute state. Caption gaps stay on disk, transient disconnects retry, and a rejected request stops retrying. | `meeting_test`, `provider_test` with a local WebSocket disconnect, `tools/meeting-window.mjs` |
| Long meeting review | Saved meetings open at the first caption and live ones at the latest. Scrolling in either direction across takes keeps up to 240 captions in the view. | `meeting_test`, `tst_MeetingTranscript` |
| Files, captions and terminal | Preserve edits when arguments fail validation, distinguish silent responses from completed speech, wait for final acknowledgements and keep Unicode search offsets. File and YouTube drafts remain independent. | `npm test`, SDK tests and `workbench_test` |
| Extension download | A single ZIP opens in the file manager with the manifest at the archive root. Chrome registration and local matching use the packaged helper. | `tools/browser-smoke.cjs`, `tools/meetings-smoke.mjs`, extension rule tests |
| Windows | The installer includes the app-local runtime, removes incompatible older runtime files on upgrade and checks the installed tray, window, CLI, import and uninstall. Floating controls avoid taking keyboard focus. | Windows x64 CI, `floating_test`, `tools/test-installer-windows.ps1` |
| macOS | The app links the microphone permission handler. Floating panels remain visible when the destination app is active. Packaging checks the app bundle and tests from the mounted disk image. | macOS arm64 CI, `floating_test`, `tools/package-macos.sh` |

## Local measurements

One Linux x86-64 desktop, Qt 6.10.2, Release build, synthetic libraries, virtual
audio devices and local provider fixtures. CPU percentages are fractions of
one logical core. Other workloads ran on the same host. Use these as
reproducible examples of what to measure, with no device-specific guarantees.

| Workload | Observed result |
| --- | --- |
| Five minutes idle after 30 virtual mic tests | Resident used one CPU tick (0.003% of a core) and ended at 19.2 MiB proportional set size. Shared libraries are apportioned across running processes |
| 440 Hz tone, 60 seconds in each mode | Resident CPU averaged 0.78% with Studio and 0.12% in Quick transcribe |
| First saved samples on the virtual monitor | 1,988 ms cold and 8–70 ms across eight warm starts |
| 21 overlay styles, two phases, two pixel ratios | Studio recording at 1× took 29 µs median. The slowest of the 84 cases took 306 µs at the 95th percentile. At 2×, Braid recording dropped from 864 to 259 µs median and Level meter from 460 to 38 µs |
| 10,000 text rows | Recovery 8 ms, first 50 results under 1 ms, filtered page 2 ms, expiry of 1,000 rows and verification 61 ms |
| 100 app rules and 1,000 spelling hints | Validation 7.1 ms, route and snapshot 3.1 ms |
| 1,000 three-second WAVs on the same filesystem | Preview 108 ms, move 2.34 s, repeat preview 35 ms, return 1.59 s. The source index and all restored files matched |
| Interrupted 41 min 32 s meeting | Recovered 79,759,440 bytes of audio, 249 captions, notes and a screenshot. Only the final 1.4 s needed transcription. Resuming and finishing a second take kept the repaired recording byte-for-byte intact |
| Four hours of simulated meeting metadata | 1,200 caption commits in 4.30 s, then page traversal, edit, search and export in 8 ms |

An upgrade fixture imported 64 transcripts through 3.0.1. The original app
accepted 16 recordings. Kol 4 added the 32 available 48 and 64 kHz files,
reported the 16 missing WAVs and identified all 64 source entries. Returning
the 32 transferred originals left the old copies intact. A second fixture
covered 1,000 dictations, 386 absent files and five excluded meetings.

## Checks that still require a device

The local tests use temporary folders, simulated provider responses and
disposable desktops. Hardware startup delay, touchpad feel, application
permissions, real keychain prompts and live provider behavior vary by
computer. Follow the [manual acceptance checks](development.md#acceptance-before-release)
before general distribution. In particular, try a real Windows headset
switch during WASAPI capture and permission denial and recovery for
ScreenCaptureKit on macOS. The Windows installer is unsigned. The Apple
silicon build uses an ad hoc signature and is not notarized.
