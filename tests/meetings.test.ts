import { expect, test } from "bun:test"
import { frames, raw, serve } from "../src/meetings"
import { batches, viaMods } from "../src/meeting-chunks"
import { realtime } from "../src/meeting-services"

async function* fixture(...chunks: Uint8Array[]) {
  yield* chunks
}
const start = { action: "meeting-session", protocol: 1, model: "nova-3", chunkSeconds: 6, overlapSeconds: 0 }
async function* messages(...data: Record<string, unknown>[]) {
  yield* data
}
test("native framing handles split reads, errors and early disconnect", async () => {
  const payload = Buffer.from(JSON.stringify(start)),
    prefix = Buffer.alloc(4)
  prefix.writeUInt32LE(payload.length)
  const data = Buffer.concat([prefix, payload])
  const all = async (input: AsyncIterable<Uint8Array>) => {
    const out = []
    for await (const item of frames(input)) out.push(item)
    return out
  }
  expect(await all(fixture(data.subarray(0, 1), data.subarray(1), data))).toEqual([start, start])
  await expect(all(fixture(data.subarray(0, 6)))).rejects.toThrow("Truncated")
  await expect(all(fixture(Buffer.from([0, 0, 1, 0])))).rejects.toThrow("large")
  for (const initial of [
    { ...start, model: "old-model" },
    { ...start, protocol: 2 },
    { ...start, url: "somewhere" },
    { ...start, chunkSeconds: 481 },
  ]) {
    await expect(
      serve(
        messages(initial),
        () => {},
        async () => {
          throw Error("dispatched")
        },
      ),
    ).rejects.toThrow("Invalid model")
  }
  let closed = false
  await expect(
    serve(
      messages(start, { action: "audio", pcm: "AQ==" }),
      () => {},
      async () => ({
        audio() {},
        flush() {},
        async stop() {},
        close() {
          closed = true
        },
      }),
    ),
  ).rejects.toThrow("Bad audio")
  expect(closed).toBeTrue()
})
test("live and extension clients use the same models with bounded frames and drain before done", async () => {
  for (const name of [...Object.keys(realtime), ...viaMods]) {
    const output: unknown[] = []
    let bytes = 0,
      closed = false
    await serve(
      raw(name, fixture(new Uint8Array(3), new Uint8Array(19499))),
      (m) => output.push(m.event),
      async (model, n, k, events) => {
        expect(model).toBe(name)
        return {
          audio(pcm) {
            const count = Buffer.from(pcm, "base64").length
            bytes += count
            expect(count).toBeLessThanOrEqual(9600)
          },
          flush() {},
          async stop(send) {
            expect(send).toBeTrue()
            events.text("draft", true)
            events.text("final", false)
          },
          close() {
            closed = true
          },
        }
      },
    )
    expect(output).toEqual(["started", "draft", "transcript", "done"])
    expect(bytes).toBe(19502)
    expect(closed).toBeTrue()
  }
})
test("Desktop Mods grants are used for the exact Groq model, with overlap only once", async () => {
  const output: string[] = []
  const calls: unknown[] = []
  const session = batches(
    viaMods[0],
    2,
    1,
    {
      text: (value) => output.push(value),
      fail() {
        throw Error("failed")
      },
    },
    new AbortController().signal,
    async (request) => {
      if (request.op !== "transcribe") throw Error()
      calls.push([
        request.model,
        request.provider,
        Buffer.from(String(request.data.audio), "base64").toString("utf8", 0, 4),
      ])
      return { text: calls.length === 1 ? "we agreed on the date" : "the date is Tuesday" }
    },
  )
  for (let i = 0; i < 15; i++) session.audio(Buffer.alloc(9600, 5).toString("base64"))
  await session.stop(true)
  expect(calls).toEqual(Array(2).fill(["whisper-large-v3", "groq", "RIFF"]))
  expect(output).toEqual(["we agreed on the date", "is Tuesday"])
})

test("large final events preserve every word and UTF-16 pair before done", async () => {
  for (const final of ["a".repeat(18800), "a" + "🚀".repeat(91000), "\t".repeat(130000)]) {
    const text = final + " MOTION APPROVED"
    const frames: Record<string, unknown>[] = []
    await serve(
      messages({ ...start, chunkSeconds: 480 }, { action: "stop", flush: true }),
      (m) => frames.push(m),
      async (_model, _n, _k, events) => ({
        audio() {},
        flush() {},
        close() {},
        async stop() {
          events.text(text, false, 45)
        },
      }),
    )
    expect(frames[0]?.event).toBe("started")
    expect(frames.at(-1)?.event).toBe("done")
    for (const frame of frames.slice(1, -1)) {
      expect(frame.event).toBe("transcript")
      expect(frame.at).toBe(45)
      expect(Buffer.byteLength(JSON.stringify(frame))).toBeLessThan(256000)
      expect(String(frame.text).isWellFormed()).toBeTrue()
    }
    expect(frames.map((f) => f.text).join("")).toBe(text)
  }
})

test("stop requires a final acknowledgement and never reports success on timeout", async () => {
  const { waitForFinal } = await import("../src/meeting-services")
  await waitForFinal(Promise.resolve(true))
  await expect(waitForFinal(Promise.resolve(false))).rejects.toThrow("did not confirm")
  const frames: unknown[] = []
  let closed = false
  await expect(
    serve(
      messages(start, { action: "stop", flush: true }),
      (m) => frames.push(m.event),
      async () => ({
        audio() {},
        flush() {},
        close() {
          closed = true
        },
        stop() {
          return waitForFinal(new Promise(() => {}), 20)
        },
      }),
    ),
  ).rejects.toThrow("did not confirm")
  expect(frames).toEqual(["started"])
  expect(closed).toBeTrue()
})
