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
   path and leaves other native hosts alone. For a Linux AppImage, run
   `./Kol.AppImage workbench meetings register` using the actual filename.
   Keep that AppImage in place so Chrome can launch it after Kol exits.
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
  Deepgram and ElevenLabs get up to ten seconds to acknowledge outstanding
  final audio. A timeout reports an error. Use `false` to discard outstanding
  work. Disconnecting may lose text.

Responses use the same framing, with a maximum body of 256,000 bytes.
Replace provisional text on `draft`, append final text on `transcript`,
and clear the draft. Long final text can span multiple consecutive
`transcript` events. Both events contain `text`. A batch may include
`at`, its estimated start in Unix milliseconds. Wait for `done` on normal
shutdown. Treat `error` or disconnection before `done` as an interruption.
The host never asks the client to send credentials.

## Shared transcripts

Build Kol and its companion from the same checkout. In Browser Mods, go
to Meetings → Transcription accounts and history and select Kol for each
workflow you want to share. This is independent of the provider. Desktop
Mods can issue approved live sessions for the three streaming models above
with the `mods:` prefix and supports `mods:gpt-transcribe` for batches.
Review the Kol grant when you replace an executable.

Open **Library** in Kol to browse shared records or run `kol library UUID`.
A browser profile sees only the collection it created. Kol also searches native dictations
and completed file jobs in place. A native result opens its original editor,
which keeps its existing audio, retry and deletion controls. File search
matches the source, run name, model and current saved TXT, including edits
and downloaded captions. Unfinished jobs can also match saved chunks.
Native histories stay private to Kol. There is no automatic import or cloud sync.

**Open in Kol** selects the originating collection. When multiple collections
contain the same record ID, select a copy in the library. Choose **Export JSON**
to save the entire document, including notes. Large documents open in a paged,
read-only preview. Select an audio passage and choose **Save recording** to
play it in your audio player. Save other attachments separately.
Deleting a shared record also deletes its attachments.

Publishing to the library is a separate operation from transcribing.
The same Chrome host supports a protocol 2 library session on a new port.
Begin with `{"action":"library","protocol":2,"scope":"…"}`, using a private
random 64-character lowercase hexadecimal collection ID. Wait for the
protocol acknowledgement. Use list, search, get, read, open or delete to
access a record. Send begin and sequential base64 chunks of up to 144 KiB
for the document and each attachment. Commit with the expected revision,
zero for a new record. Verify the resulting SHA-256 and revision before
removing a recovery copy. The document limit is 16 MiB and the whole
transfer limit is 128 MiB. A disconnect before commit leaves the previous
revision intact. You can resend an unchanged attachment with the same file
ID. Use a new file ID if the bytes or media type change. After a conflict,
reload and review the newer version.

For native clients, `transcribe meetings records` accepts one JSON request on
stdin. Keep this local interface separate from Chrome. It can access all
collections. Use a private temporary `TRANSCRIBE_STATE_DIR` for tests.
