import { expect, mock, test } from "bun:test"
import { EventEmitter } from "node:events"
import { connect } from "../src/meeting-services"
import { serve } from "../src/meetings"

class Stream extends EventEmitter {
  closed = false
  hasAudio = false
  connect() {}
  async waitForOpen() {}
  sendMedia() {
    this.hasAudio = true
  }
  sendCloseStream() {}
  send() {
    this.hasAudio = true
  }
  commit() {
    if (this.hasAudio) setTimeout(() => this.emit("committed", { text: "last decision" }), 3330)
  }
  close() {
    this.closed = true
    this.emit("close")
  }
}

const deepgram = new Stream()
let scribe = new Stream()
mock.module("@deepgram/sdk", () => ({
  DeepgramClient: class {
    listen = { v1: { connect: async () => deepgram } }
  },
}))
mock.module("@elevenlabs/elevenlabs-js", () => ({
  ElevenLabsClient: class {
    speechToText = {
      realtime: {
        connect: async () => {
          setTimeout(() => scribe.emit("started"), 0)
          return scribe
        },
      },
    }
  },
  RealtimeEvents: {
    SESSION_STARTED: "started",
    PARTIAL_TRANSCRIPT: "partial",
    COMMITTED_TRANSCRIPT: "committed",
    ERROR: "error",
    CLOSE: "close",
  },
  CommitStrategy: { VAD: "vad" },
  AudioFormat: { PCM_24000: "pcm_24000" },
}))

async function* input(model: string) {
  yield { action: "meeting-session", protocol: 1, model, chunkSeconds: 6, overlapSeconds: 0 }
  yield { action: "audio", pcm: "AAA=" }
  yield { action: "stop", flush: true }
}

test("a slow Scribe commit drains before done and a silent Deepgram stop fails closed", async () => {
  scribe = new Stream()
  const scribeFrames: unknown[] = [],
    deepgramFrames: unknown[] = []
  const results = await Promise.allSettled([
    serve(
      input("scribe_v3_live"),
      (m) => scribeFrames.push(m.text ?? m.event),
      (_m, _n, _k, events, signal) => connect("scribe_v3_live", events, signal, "fixture"),
    ),
    serve(
      input("nova-3"),
      (m) => deepgramFrames.push(m.event),
      (_m, _n, _k, events, signal) => connect("nova-3", events, signal, "fixture"),
    ),
  ])
  expect(scribe.hasAudio && deepgram.hasAudio).toBeTrue()
  expect(results[0]?.status).toBe("fulfilled")
  expect(scribeFrames).toEqual(["started", "last decision", "done"])
  expect(results[1]?.status).toBe("rejected")
  expect(deepgramFrames).toEqual(["started"])
  expect(scribe.closed && deepgram.closed).toBeTrue()
}, 15000)

test("a flush acknowledgement cannot finish newer Scribe audio", async () => {
  const replies: string[] = []
  let commits = 0
  scribe = new Stream()
  scribe.commit = () => {
    commits++
  }
  const session = await connect(
    "scribe_v3_live",
    {
      text: (text) => replies.push(text),
      fail: () => {
        throw Error("unexpected stream failure")
      },
    },
    new AbortController().signal,
    "fixture",
  )
  try {
    session.audio("AAA=")
    session.flush()
    session.flush()
    expect(commits).toBe(1)
    session.audio("AAA=")
    const stop = session.stop(true).then(() => replies.push("done"))
    expect(commits).toBe(2)
    scribe.emit("committed", { text: "first" })
    await Bun.sleep(20)
    expect(replies).toEqual(["first"])
    scribe.emit("committed", { text: "second" })
    await stop
    expect(replies).toEqual(["first", "second", "done"])
  } finally {
    session.close()
  }
})
