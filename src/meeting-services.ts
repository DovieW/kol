import { authentication } from "./auth"
export const realtime = {
  "assemblyai-stt-3-7-realtime": "assemblyai",
  "nova-3": "deepgram",
  scribe_v3_live: "elevenlabs",
} as const
export type Events = { text: (value: string, draft: boolean, at?: number) => void; fail: () => void }
export type Session = {
  audio: (pcm: string) => void
  flush: () => void
  stop: (flush: boolean) => Promise<void>
  close: () => void
}
// A closed socket alone doesn't confirm that the provider sent its last result.
export async function waitForFinal(ack: Promise<boolean>, timeoutMs = 10000) {
  let timer: ReturnType<typeof setTimeout> | undefined
  try {
    const deadline = new Promise<boolean>((resolve) => {
      timer = setTimeout(() => resolve(false), timeoutMs)
    })
    if (!(await Promise.race([ack, deadline])))
      throw Error("The provider did not confirm the end of the transcript.")
  } finally {
    clearTimeout(timer)
  }
}
export async function connect(
  model: keyof typeof realtime,
  events: Events,
  signal: AbortSignal,
  token?: string,
): Promise<Session> {
  const key = token ? undefined : await authentication.key(realtime[model])
  let ending = false
  const finished = Promise.withResolvers<boolean>()
  const fail = () => {
    if (!signal.aborted) events.fail()
    finished.resolve(false)
  }
  const closed = () => {
    if (!ending) fail()
    else finished.resolve(false)
  }
  if (model === "assemblyai-stt-3-7-realtime") {
    const { StreamingTranscriber } = await import("assemblyai/streaming")
    signal.throwIfAborted()
    const stream = new StreamingTranscriber({
      ...(token ? { token } : { apiKey: key! }),
      sampleRate: 24000,
      speechModel: model,
    })
    const close = () => {
      ending = true
      void stream.close(false).catch(() => {})
    }
    signal.addEventListener("abort", close, { once: true })
    let last = -1
    stream.on("turn", (turn) => {
      if (turn.turn_order <= last) return
      if (turn.end_of_turn) last = turn.turn_order
      events.text(turn.transcript, !turn.end_of_turn)
    })
    stream.on("error", fail)
    stream.on("close", closed)
    await stream.connect()
    return {
      audio(pcm) {
        stream.sendAudio(Uint8Array.from(Buffer.from(pcm, "base64")).buffer)
      },
      flush() {
        stream.forceEndpoint()
      },
      async stop(flush) {
        ending = true
        await stream.close(flush, 8000)
      },
      close,
    }
  }
  if (model === "nova-3") {
    const { DeepgramClient } = await import("@deepgram/sdk")
    signal.throwIfAborted()
    const client = new DeepgramClient(token ? { accessToken: token } : { apiKey: key! })
    const stream = await client.listen.v1.connect({
      model,
      encoding: "linear16",
      sample_rate: 24000,
      interim_results: "true",
      smart_format: "true",
      language: "multi",
      reconnectAttempts: 0,
      abortSignal: signal,
    })
    const close = () => {
      ending = true
      stream.close()
    }
    signal.addEventListener("abort", close, { once: true })
    stream.on("message", (m) => {
      if (m.type === "Results") {
        const text = m.channel.alternatives[0]?.transcript
        if (text) events.text(text, !m.is_final)
      }
      if (m.type === "Metadata" && ending) finished.resolve(true)
    })
    stream.on("error", fail)
    stream.on("close", closed)
    stream.connect()
    await stream.waitForOpen()
    return {
      audio(pcm) {
        stream.sendMedia(Buffer.from(pcm, "base64"))
      },
      flush() {
        stream.sendFinalize({ type: "Finalize" })
      },
      async stop(flush) {
        ending = true
        if (flush) {
          stream.sendCloseStream({ type: "CloseStream" })
          await waitForFinal(finished.promise)
        }
      },
      close,
    }
  }
  const { ElevenLabsClient, AudioFormat, RealtimeEvents, CommitStrategy } =
    await import("@elevenlabs/elevenlabs-js")
  const client = new ElevenLabsClient(token ? {} : { apiKey: key! })
  const ready = Promise.withResolvers<void>()
  const stream = await client.speechToText.realtime.connect({
    ...(token ? { token } : {}),
    modelId: model,
    audioFormat: AudioFormat.PCM_24000,
    sampleRate: 24000,
    commitStrategy: CommitStrategy.VAD,
  })
  const close = () => {
    ending = true
    stream.close()
  }
  signal.addEventListener("abort", close, { once: true })
  // A flush can still be awaiting its reply when more audio and stop arrive.
  // Count explicit commits so an earlier reply cannot finish a later turn.
  let pending = false
  let outstanding = 0
  const commit = () => {
    if (!pending) return
    pending = false
    outstanding++
    stream.commit()
  }
  stream.on(RealtimeEvents.SESSION_STARTED, () => {
    ready.resolve()
  })
  stream.on(RealtimeEvents.PARTIAL_TRANSCRIPT, (m) => {
    events.text(m.text, true)
  })
  stream.on(RealtimeEvents.COMMITTED_TRANSCRIPT, (m) => {
    if (outstanding) outstanding--
    else pending = false // The provider detected the end of a turn.
    events.text(m.text, false)
    if (ending && !outstanding && !pending) finished.resolve(true)
  })
  stream.on(RealtimeEvents.ERROR, () => {
    ready.reject(Error())
    fail()
  })
  stream.on(RealtimeEvents.CLOSE, () => {
    ready.reject(Error())
    closed()
  })
  await ready.promise
  return {
    audio(pcm) {
      stream.send({ audioBase64: pcm, sampleRate: 24000 })
      pending = true
    },
    flush: commit,
    async stop(flush) {
      ending = true
      if (flush && (pending || outstanding)) {
        commit()
        await waitForFinal(finished.promise)
      }
    },
    close,
  }
}
