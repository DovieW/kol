# Kol 4.0 verification

This log tracks the changes from 3.0.1 and the checks for each area.
The [build guide](development.md) has commands for repeating the tests.
The [user guide](../README.md) explains the new controls and defaults.

## Findings and fixes

| Area | What changed | Evidence |
| --- | --- | --- |
| Slow microphone startup | Previously a new capture could look ready while the device was still opening. **Starting mic…** lasts until audio reaches the writer. Diagnostics separate dispatch, discovery, opening, first buffer and first write. Compare native and 16 kHz formats locally. Sound, warm input and the optional half-second buffer start off. | `audio_test`, `tst_AudioSetup`, `tools/capture-perf.mjs` |
| Recording controls | The timer has a reserved width. Stop and Cancel retain the recording ID from the press, including when a shortcut starts another recording before release. Usage counts follow the actual microphone, including automatic selection. A fallback keeps the first startup timing and avoids a second ready sound. A disconnected pinned meeting mic prompts for a working device before a new draft starts. Quick transcribe skips the floating overlay. | `dictation_test`, `library_test`, `tools/window-smoke.mjs` |
| Shortcuts and delivery | Idle and recording actions can share keys. Conflicts within one state are explicit. Capturing a key prevents window shortcuts from firing. Rebinding a shortcut keeps the visible row in place. Import preserves the physical Control and Command keys on macOS and skips unmappable keys individually. Setup shows the assigned bindings. The queue preserves order across slow requests, clipboard contention and retries. Copy and save modes do not send Enter. | `shortcut_test`, `tst_ShortcutCapture`, `tst_ShortcutGuide`, `insertion_test`, `tools/linux-smoke.mjs` |
| Uneven animation | The recording meter and preview share a time-based response with 50% smoothness by default. Reusing the shell, bars and particle coverage reduces painting. Silent meters can rest. Reduced motion retains microphone feedback. | `overlay_test` covers syllables, silence, caching and fractional scaling |
| Overlay editing | One editable default, custom presets, separate recording and loading choices, linking, 31 styles, 18 shapes, eight screen positions, independent width and height, backgrounds, borders and status stages. Both phases use the same four groups. The stage picker keeps the preview visible. Re-enabling an empty selection restores the defaults. | `tst_OverlaySettings`, `overlay_test`, desktop preview and 760 × 540 window checks |
| Settings and navigation | Circular swatches, linked or independent palettes, provider logos and library icons. Search opens the correct section and highlights the control. Desktop Mods stays hidden when absent. The scroll multiplier was removed. Wayland finger scrolling uses the system line distance when pixel deltas are tiny. | `tst_Theme`, `tst_ColorSetting`, `tst_SettingsSearch`, `tst_ProviderPanel`, `scroll_test` |
| Profiles, apps and sites | App and site editors share the same fields. Desktop site rules follow browser overrides. At stop, a destination change preserves live speech and delivery, replaces pending processing settings and drops stale screenshots. Permissions and retention remain global. | `profile_test`, `dictation_test`, `screen_test`, `tst_Profiles`, `tst_Autosave`, `tools/rules.test.mjs`, `tools/browser-smoke.cjs`, `tools/linux-smoke.mjs` |
| History | Continuous paging uses stable cursors. Entering the last screenful fetches the next page even during an uninterrupted scroll. Duration and word counts accompany results. Filters cover source, time, size, model, profile and more. Local playback and file reveal are distinct. Outside writes refresh results without replacing an unsaved edit. | `library_test`, `workbench_test`, `tst_TranscriptEditors`, `tests/workbench.test.ts` |
| First steps and transfer | A collapsed importer explains what can be selected. It separates missing files from unsupported formats. A repeat import can add audio, recognize old copies and preserve edits. Move keeps the source history and verifies each original. Return avoids overwriting conflicts. A Windows hard-link regression has a dedicated test. | `import_test`, `tools/import-smoke.mjs`, isolated 3.0.1 upgrade |
| Provider import | Each compatible provider has a separate key choice. Wallet transfers require confirmation on the original computer. Existing keys are kept unless replacement is selected. Backups allow new keys. | `import_test` with synthetic configuration and a preview using mock provider metadata |
| Meetings | A dedicated recorder keeps drafts, notes, separate takes and local screenshots. The mini controls support independent mute, collapse, drag and hide. Changing the playback device preserves mute state. Caption gaps stay on disk, transient disconnects retry, and a rejected request stops retrying. | `meeting_test`, `provider_test` with a local WebSocket disconnect, `tools/meeting-window.mjs` |
| Long meeting review | Saved meetings open at the first caption and live ones at the latest. Scrolling in either direction across takes keeps up to 240 captions in the view. | `meeting_test`, `tst_MeetingTranscript` |
| Files, captions and terminal | Preserve edits when arguments fail validation, distinguish silent responses from completed speech, wait for final acknowledgements and keep Unicode search offsets. File and YouTube drafts remain independent. | `npm test`, SDK tests and `workbench_test` |
| Extension download | A single ZIP opens in the file manager with the manifest at the archive root. Chrome registration and local matching use the packaged helper. | `tools/browser-smoke.cjs`, `tools/meetings-smoke.mjs`, extension rule tests |
| Windows startup | A pending named pipe write could close the window at launch. The client now keeps the connection open while the write completes. All 24 cold starts failed in the isolated MinGW and Wine test before the fix. All 24 opened afterward. | The packaged tray test on all three systems also verifies that a second activation opens an attached window, and the window exits with the tray |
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
| 30 seconds of a continuous tone, Braid at 2× | Shading the waveform once per frame reduced resident CPU use from 8.26% to 2.83% of one core |
| 10,000 text rows | Recovery 8 ms, first 50 results under 1 ms, filtered page 2 ms, expiry of 1,000 rows and verification 61 ms |
| 100 app rules and 1,000 spelling hints | Validation 7.1 ms, route and snapshot 3.1 ms |
| 1,000 three-second WAVs on the same filesystem | Preview 86 ms, move 2.32 s, repeat preview 35 ms, return 1.60 s. The source index and all restored files matched |
| 40 min 40 s meeting, minimized | A virtual computer-audio tone with the mic muted averaged 32,000 bytes/s across 485 samples. The resident, window and audio helper used 0.92% of a core combined. Peak proportional set sizes were 30.8 MiB for the resident and 64.9 MiB for the window. Pause, resume and finish succeeded |
| Preview of 1,000 standard WAVs and 386 missing files | A trace showed 32,768 bytes of reads per WAV due to read-ahead. The revised importer reads 44 bytes per standard header. Median time across six runs dropped from 113 ms to 81 ms with identical preview tokens |
| Interrupted 41 min 32 s meeting | Recovered 79,759,440 bytes of audio, 249 captions, notes and a screenshot. Only the final 1.4 s needed transcription. Resuming and finishing a second take kept the repaired recording byte-for-byte intact |
| Four hours of simulated meeting metadata | 1,200 caption commits in 4.30 s, then page traversal, edit, search and export in 8 ms |

An upgrade fixture imported 64 transcripts through 3.0.1. The original app
accepted 16 recordings. Kol 4 added the 32 available 48 and 64 kHz files,
reported the 16 missing WAVs and identified all 64 source entries. Returning
the 32 transferred originals left the old copies intact. A second fixture
covered 1,000 dictations, 386 absent files and five excluded meetings.

## Native runner measurements

The [before](https://github.com/DovieW/kol/actions/runs/50876304603)
and [after](https://github.com/DovieW/kol/actions/runs/50878685532) runs
compare the highest 95th-percentile paint time among 84 warmed overlay
cases on each platform. They exclude window composition. Each column
comes from a separate hosted VM, so expect some run-to-run variation.

| Platform | Before the paint change | After the paint change |
| --- | ---: | ---: |
| Windows x64 | 1.422 ms | 0.550 ms |
| macOS arm64 | 2.559 ms | 0.412 ms |
| Linux x86-64 | 0.927 ms | 0.260 ms |

The [packaged transfer check](https://github.com/DovieW/kol/actions/runs/50885415881)
used 1,000 three-second WAVs. Each run compared every returned file and
the original history index. The [previous run](https://github.com/DovieW/kol/actions/runs/50883087498)
before the read-ahead fix took 712, 103 and 60 ms respectively to preview.
The last column measures a second launch until the resident confirms
the window connected, including polling and CLI process startup.

| Platform | Preview | Move | Repeat preview | Return | Window connected |
| --- | ---: | ---: | ---: | ---: | ---: |
| Windows x64 | 300 ms | 6.67 s | 56 ms | 4.18 s | 319 ms |
| macOS arm64 | 72 ms | 2.97 s | 24 ms | 1.87 s | 680 ms |
| Linux x86-64 | 44 ms | 1.70 s | 27 ms | 1.13 s | 420 ms |

## Checks that still require a device

The local tests use temporary folders, simulated provider responses and
disposable desktops. Hardware startup delay, touchpad feel, application
permissions, real keychain prompts and live provider behavior vary by
computer. Follow the [manual acceptance checks](development.md#acceptance-before-release)
before general distribution. In particular, try a real Windows headset
switch during WASAPI capture and permission denial and recovery for
ScreenCaptureKit on macOS. The original builds were unsigned on Windows and ad hoc signed on Apple silicon. Use the [production packaging procedure](managed-deployment.md#production-packaging)
for publisher verification and macOS notarization.
