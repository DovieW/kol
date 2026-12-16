import type { Events, Session } from "./meeting-services"
import { mods } from "./mods"

const rate = 24000
function wav(pcm: Buffer) {
  const file = Buffer.alloc(44 + Math.max(rate, pcm.length))
  file.write("RIFF")
  file.writeUInt32LE(file.length - 8, 4)
  file.write("WAVEfmt ", 8)
  file.writeUInt32LE(16, 16)
  file.writeUInt16LE(1, 20)
  file.writeUInt16LE(1, 22)
  file.writeUInt32LE(rate, 24)
  file.writeUInt32LE(rate * 2, 28)
  file.writeUInt16LE(2, 32)
  file.writeUInt16LE(16, 34)
  file.write("data", 36)
  file.writeUInt32LE(file.length - 44, 40)
  pcm.copy(file, 44)
  return file.toString("base64")
}
export const viaMods = ["mods:whisper-large-v3", "mods:whisper-large-v3-turbo"] as const
export function batches(
  model: string,
  seconds: number,
  overlap: number,
  events: Events,
  signal: AbortSignal,
  dispatch = mods,
): Session {
  if (
    !viaMods.some((id) => id === model) ||
    !Number.isInteger(seconds) ||
    seconds < 2 ||
    seconds > 480 ||
    !Number.isInteger(overlap * 2) ||
    overlap < 0 ||
    overlap > 5 ||
    overlap >= seconds
  )
    throw Error("Invalid batch")
  const pcm = Buffer.alloc(rate * 2 * seconds)
  let offset = 0,
    retained = 0,
    pending = 0,
    previous = "",
    queue = Promise.resolve()
  function flush() {
    if (offset === retained || signal.aborted) return
    if (pending >= 2) throw Error("Transcription fell behind")
    const at = Date.now() - Math.round(offset / 48)
    const segment = Buffer.from(pcm.subarray(0, offset)),
      match = retained > 0
    retained = Math.min(offset - retained, overlap * 48000)
    pcm.copy(pcm, 0, offset - retained, offset)
    offset = retained
    let energy = 0
    for (let i = 0; i < segment.length; i += 2) energy += segment.readInt16LE(i) ** 2
    if (energy <= 175 * segment.length) return
    pending++
    queue = queue
      .then(async () => {
        if (signal.aborted) return
        const { text } = await dispatch(
          {
            op: "transcribe",
            provider: "groq",
            model: model.slice(5),
            data: { format: "wav", audio: wav(segment), language: "auto", prompt: "" },
          },
          signal,
        )
        if (typeof text !== "string") throw Error("Invalid result")
        if (signal.aborted) return
        const words = text.trim().split(/\s+/)
        if (match)
          for (let n = Math.min(words.length, Math.ceil(overlap * 5)); n >= 2; n--) {
            if ((" " + previous).endsWith(" " + words.slice(0, n).join(" "))) {
              words.splice(0, n)
              break
            }
          }
        previous = text.trim()
        events.text(words.join(" "), false, at)
      })
      .catch(() => events.fail())
      .finally(() => {
        pending--
      })
  }
  return {
    audio(value) {
      const bytes = Buffer.from(value, "base64")
      for (let i = 0; i < bytes.length;) {
        const n = bytes.copy(pcm, offset, i)
        offset += n
        i += n
        if (offset === pcm.length) flush()
      }
    },
    flush,
    async stop(send) {
      if (send) {
        flush()
        await queue
      }
    },
    close() {
      pcm.fill(0)
    },
  }
}
