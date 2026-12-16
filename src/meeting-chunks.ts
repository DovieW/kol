import { createBatch, wave } from "@doview/kol-speech"
import type { Events, Session } from "./meeting-services"
import { mods } from "./mods"

export const viaMods = [
  "mods:whisper-large-v3",
  "mods:whisper-large-v3-turbo",
  "mods:gpt-transcribe",
] as const
export function batches(
  model: string,
  seconds: number,
  overlap: number,
  events: Events,
  signal: AbortSignal,
  dispatch = mods,
  account = model === "mods:gpt-transcribe" ? "openai" : "groq",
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
  const batch = createBatch({
    chunkSeconds: seconds,
    overlapSeconds: overlap,
    minWords: 2,
    signal,
    async transcribe(samples, cancel) {
      const { text } = await dispatch(
        {
          op: "transcribe",
          provider: account,
          model: model.slice(5),
          data: {
            format: "wav",
            audio: Buffer.from(wave(samples)).toString("base64"),
            language: "auto",
            prompt: "",
          },
        },
        cancel,
      )
      if (typeof text !== "string") throw Error("Invalid result")
      return text
    },
    text: (text, at) => events.text(text, false, at),
    fail: () => events.fail(),
  })
  return {
    audio(value) {
      const bytes = Buffer.from(value, "base64")
      batch.write(new Int16Array(bytes.buffer, bytes.byteOffset, bytes.length / 2))
    },
    flush: batch.flush,
    async stop(send) {
      if (send) await batch.finish()
      else batch.abort()
    },
    close: batch.abort,
  }
}
