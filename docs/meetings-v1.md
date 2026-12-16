# Kol Meetings

Use a compiled `transcribe` binary for this integration. Run
`transcribe meetings models` to check support. Moving the binary requires
registering its new path and may require a new Desktop Mods approval.

## Set up

1. Open `transcribe` and choose **Authentication** to add the key for your
   preferred live provider to the system wallet. Environment variables take
   precedence when set in the host process.
2. Run `transcribe meetings register` to register the current executable as
   the per-user Chrome native messaging host `app.kol.meetings`. It accepts
   the signed Browser Mods origin. Registration replaces this host's previous
   path and leaves other native hosts alone.
3. Open Meetings in Browser Mods, choose Kol and select a model. Start
   capture from Browser Mods. For the two Groq routes, configure the Groq
   account and approve the Kol executable for transcription in Desktop Mods.

| Model ID | Where access comes from |
| --- | --- |
| `assemblyai-stt-3-7-realtime` | AssemblyAI or `ASSEMBLYAI_API_KEY` |
| `nova-3` | Deepgram or `DEEPGRAM_API_KEY` |
| `scribe_v3_live` | ElevenLabs or `ELEVENLABS_API_KEY` |
| `mods:whisper-large-v3`, `mods:whisper-large-v3-turbo` | Desktop Mods provider bridge v2 |

To use the same adapters without Chrome, pipe real-time, mono 24 kHz
signed 16-bit little-endian PCM into `transcribe meetings live MODEL`.
Read one JSON event per line from stdout. EOF requests a final flush.
Use the normal file commands for offline input. Sending an entire recording
as fast as possible can overwhelm the live session.

Audio is sent to the selected transcription service and may incur charges.
The host keeps audio in memory during processing and creates no local
recording or library entry. Clients own their transcript. Check the
provider's retention settings before sharing sensitive conversations.

## Chrome protocol v1

Send UTF-8 JSON objects prefixed with their length as an unsigned 32-bit
little-endian integer. The maximum input body is 16,384 bytes. Use one
session per port. Begin with this request and wait for the `started` event.

```json
{"action":"meeting-session","protocol":1,"model":"nova-3","chunkSeconds":6,"overlapSeconds":0}
```

The chunk duration is an integer from 2 to 480 seconds. Overlap is 0–5
seconds in half-second steps and must be shorter than the chunk. These
settings apply to Groq batches. Streaming providers handle their own turns.

- Send `{"action":"audio","pcm":"AAA="}` with the base64 encoding of up to
  9,600 bytes of whole PCM samples per message.
- `{"action":"flush"}` requests a turn boundary or sends a partial batch.
- `{"action":"stop","flush":true}` requests final text before closing.
  Use `false` to discard outstanding work. Disconnecting may lose text.

Responses use the same framing, with a maximum body of 256,000 bytes.
Replace provisional text on `draft`, append final text on `transcript`,
and clear the draft. Both events contain `text`. A batch may include
`at`, its estimated start in Unix milliseconds. Wait for `done` on normal
shutdown. Treat `error` or disconnection before `done` as an interruption.
The host never asks the client to send credentials.
