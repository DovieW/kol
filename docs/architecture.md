# Kol

Kol keeps two execution paths. The native Qt 6 application owns interactive
dictation. The existing Bun workbench owns files, playlists, subtitles and
comparison. The workbench is a sibling executable, not a service. Opening
a second window must not open a second microphone or duplicate a paid job.

* `kol` runs the terminal workbench; `transcribe` remains its original entry
  point and uses the same config, state, credentials and library. `kol desktop`
  starts or reveals the tray app. Its recording path must work without Bun,
  a webview, an account or a running settings window.
* The resident process owns a per-user session, keyboard bindings, overlay,
  and an exclusive recording state machine. Microphone capture is event-driven
  on its own thread. Data goes directly to a private WAV, not to a growing
  in-memory queue. A generation number rejects stale completions. The system
  default is resolved on each press. A missing explicit input is an error.
* The UI is created on demand. History defaults to local text and audio with
  no expiry; age limits and collection are separate. Normal dictation and
  file jobs deliberately have independent defaults. The catalog is shared.
* Only OpenAI and Groq are ordinary dictation providers. Spelling hints go
  to the selected model, not a separate AI service. A separate cleanup request
  runs only when enabled. A stopped recording is split into bounded uploads;
  only successful chunks are checkpointed. A restart never sends audio.
  Retry is explicit and can incur a second charge if a previous response was lost.
* Insertion is tied to the original destination. Stop and Send is distinct from
  Stop. Do not guess a new target or press Enter on unverified insertion.
* Secrets are separate from ordinary settings. Provider keys are resolved
  by the caller's environment or OS wallet. An optional local broker grants
  an explicit operation, not a credential. There is no telemetry or implicit
  upload of logs, dictionaries, past transcripts or previous audio.
* Keep compatibility with the independent CLI and its SQLite job manifests.
  The native dictation library is a separate, versioned, private SQLite
  database. Interrupted state is repairable without consulting a server.

## Provider assumptions

The [OpenAI transcription contract](https://developers.openai.com/api/reference/resources/audio/subresources/transcriptions/methods/create/)
accepts a multipart audio file; `gpt-transcribe` uses a list of possible
languages and the other non-diarized models take a single language.
[Groq transcription](https://console.groq.com/docs/speech-to-text) accepts a
single language and has a short prompt budget. Auto omits the hint. Spelling
hints are suggestions, not guaranteed replacements. Cleanup uses the
[OpenAI Responses API](https://developers.openai.com/api/docs/guides/text/)
or [Groq chat completions](https://console.groq.com/docs/text-chat).
A catalog entry does not guarantee availability on an individual account.
