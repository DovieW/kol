# Kol

The resident Qt application owns interactive dictation and meeting capture.
The Bun workbench is a sibling executable for files, playlists, subtitles and
comparisons. Opening a second window must never duplicate a paid request or
open a second microphone.

## Processes and capture

- `kol` launches the terminal workbench. `transcribe` is its original entry
  point and uses the same config, state, credentials and library.
  `kol desktop` starts or reveals the tray app. Recording works with the
  settings window closed and the file engine asleep.
- The resident owns a per-user session, shortcuts, overlay and capture
  state. Only the capture thread owns the input device and WAV writer.
  Generation numbers reject stale events. The first saved buffer signals
  readiness. Fallback advances through enabled devices in the same file.
  Warm capture is opt-in and drains idle samples. A separate opt-in retains
  at most half a second of pre-roll in memory.
- `resolveDestination` starts with global preferences, inherited profiles,
  app profiles and app overrides. It applies restricted browser overrides
  and then matching desktop site rules from broad to narrow. The browser
  receives configured patterns and returns indexes. Full rule values stay
  in Kol. Permissions, wallet access, shortcuts and retention stay global.
  Each unique shortcut is registered once and dispatched by capture state.
- Dictation snapshots its settings at start. Stop signals the capture worker
  before checking the destination. If it changed, the job updates pending
  file transcription and cleanup while retaining live speech and the original
  delivery policy. History commits the final request and transcription stage
  together. The previous screenshot is discarded. Only an explicit rule can
  request a replacement, with focus checked before and after capture.
- The recorder and preview share the raster renderer and time-based
  `IndicatorMotion`. Each surface caches its own backdrop and fixed grid
  cells. Moving dots and strokes reuse a coverage mask and apply the color
  gradient once per frame. The window only needs occasional status updates
  during ordinary dictation. It never has to draw the real recording.
  A quick recording takes the same path with its overlay disabled.
- Dictations can be in flight concurrently. Delivery stays in original
  order. Speech uploads use bounded chunks and store successful progress.
  Cleanup, screenshot context and automatic Enter each have separate
  controls. Paste, copy and history-only delivery have distinct behavior.
  Optional focus checks verify the target. Automatic Enter from a rule
  requires the matching destination.
- A queued file transcription gets at most one automatic retry. Failed
  preflight checks, refused connections and rate limits can recover before
  showing the paused state. The global `retryUnconfirmed` option also covers
  ambiguous submissions for recordings up to 60 seconds. The timer checks
  the attempt token and cancellation before reusing the pending chunk.
  Diagnostics retain the failure category and the retry event separately
  from the final result, without provider payloads or transcript text.

## Storage and recovery

- The window opens on demand. The history list merges pages from native
  dictations, meetings and workbench sources. List queries fetch metadata
  and previews. Details, playback and waveform data load independently.
  The native libraries use SQLite and private local audio. Dictations keep
  text and audio by default with independent expiry limits.
- Kolboo migration checks a selection before applying it. The origin index
  lets later imports add missing data to the same row. For moves, a journal
  tracks the original recording apart from playback audio. The transfer
  verifies the saved file before removing the source. Return checks the
  target before dropping Kol's copy. Existing conflicting files are kept.
- A meeting uses one append-only WAV per take. The microphone is the clock.
  Optional loopback audio enters a bounded buffer and is mixed at 16 kHz
  mono. Silence advances time. Each checkpoint records the byte position
  and any pending speech spans. Live transcription commits one range at a
  time. Segment-based models read the same ranges from disk. The longest
  recovery range is 12 seconds. The client never queues a whole meeting
  in memory to retry missing captions.
- During an active meeting, transient errors back off and retry the
  earliest pending range. A provider may charge for a lost response.
  Authorization and configuration failures leave gaps for manual retry.
  Startup repairs interrupted takes and leaves a draft. It never starts
  an upload. Meeting screenshots are local attachments. Dictation cleanup
  images are transient and require the global permission switch.

## Credentials

Provider keys are resolved through the environment or OS wallet. The
settings file and workbench manifests hold no keys. Optional Desktop Mods
access grants operations through a local broker. A user-confirmed Kolboo
wallet transfer resolves selected accounts from the original local
installation, checks the destination and reports per-provider status to
the window. Neither previews nor diagnostics include key material.

## Provider assumptions

The [OpenAI transcription contract](https://developers.openai.com/api/reference/resources/audio/subresources/transcriptions/methods/create/)
accepts a multipart audio file; `gpt-transcribe` uses a list of possible
languages and the other non-diarized models take a single language.
[Groq transcription](https://console.groq.com/docs/speech-to-text) accepts a
single language and has a short prompt budget. Auto omits the hint. Spelling
hints are suggestions, not guaranteed replacements. Built-in cleanup uses the
[OpenAI Responses API](https://developers.openai.com/api/docs/guides/text/)
or [Groq chat completions](https://console.groq.com/docs/text-chat).
Compatible custom endpoints can use transcription or chat protocols.
A catalog entry does not guarantee availability on an individual account.
