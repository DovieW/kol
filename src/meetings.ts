import { mkdirSync, renameSync, writeFileSync, writeSync } from "node:fs"
import { homedir } from "node:os"
import { basename, join } from "node:path"
import { connect, realtime, type Events, type Session } from "./meeting-services"
import { batches, viaMods } from "./meeting-chunks"
import { modsStatus } from "./mods"

export const origin = "chrome-extension://heohbljjdnlklnheaohejlgkakcbfdhe/"
const host = "app.kol.meetings"
const models = [...Object.keys(realtime), ...viaMods]
function register() {
  const exe = process.execPath
  if (!/^transcribe(\.exe)?$/i.test(basename(exe))) throw Error("Register the installed executable")
  const dir =
    process.platform === "win32"
      ? join(process.env.LOCALAPPDATA!, "Kol", "NativeMessagingHosts")
      : process.platform === "darwin"
        ? join(homedir(), "Library/Application Support/Google/Chrome/NativeMessagingHosts")
        : join(process.env.XDG_CONFIG_HOME || join(homedir(), ".config"), "google-chrome/NativeMessagingHosts")
  mkdirSync(dir, { recursive: true, mode: 0o700 })
  const path = join(dir, host + ".json"),
    temp = path + "." + crypto.randomUUID()
  writeFileSync(
    temp,
    JSON.stringify(
      { name: host, type: "stdio", description: "Kol Meetings", path: exe, allowed_origins: [origin] },
      null,
      2,
    ),
    { mode: 0o600, flag: "wx" },
  )
  renameSync(temp, path)
  if (process.platform === "win32") {
    const result = Bun.spawnSync([
      join(process.env.SystemRoot!, "System32", "reg.exe"),
      "ADD",
      "HKCU\\Software\\Google\\Chrome\\NativeMessagingHosts\\" + host,
      "/ve",
      "/t",
      "REG_SZ",
      "/d",
      path,
      "/f",
    ])
    if (!result.success) throw Error("Registration failed")
  }
  console.log("Registered Kol Meetings for Browser Mods in Chrome.")
}

function write(value: Record<string, unknown>, native: boolean) {
  const body = Buffer.from(JSON.stringify(value) + (native ? "" : "\n"))
  if (body.length > 256000) throw Error("Response too large")
  let bytes = body
  if (native) {
    const header = Buffer.alloc(4)
    header.writeUInt32LE(body.length)
    bytes = Buffer.concat([header, body])
  }
  while (bytes.length) bytes = bytes.subarray(writeSync(1, bytes))
}

export async function* frames(input: AsyncIterable<Uint8Array>) {
  let bytes: Buffer = Buffer.alloc(0)
  for await (const block of input) {
    bytes = Buffer.concat([bytes, block])
    while (bytes.length >= 4) {
      const n = bytes.readUInt32LE()
      if (!n || n > 16384) throw Error("Frame too large")
      if (bytes.length < n + 4) break
      const frame: unknown = JSON.parse(bytes.toString("utf8", 4, 4 + n))
      if (!frame || typeof frame !== "object" || Array.isArray(frame)) throw Error("Invalid frame")
      yield frame as Record<string, unknown>
      bytes = bytes.subarray(4 + n)
    }
  }
  if (bytes.length) throw Error("Truncated frame")
}
export async function* raw(model: string, input: AsyncIterable<Uint8Array>) {
  yield { action: "meeting-session", protocol: 1, model, chunkSeconds: 10, overlapSeconds: 0 }
  let buffer: Buffer = Buffer.alloc(0)
  for await (const block of input) {
    buffer = Buffer.concat([buffer, block])
    while (buffer.length >= 9600) {
      yield { action: "audio", pcm: buffer.subarray(0, 9600).toString("base64") }
      buffer = buffer.subarray(9600)
    }
  }
  if (buffer.length % 2) throw Error("Incomplete sample")
  if (buffer.length) yield { action: "audio", pcm: buffer.toString("base64") }
  yield { action: "stop", flush: true }
}
async function start(model: string, seconds: number, overlap: number, events: Events, signal: AbortSignal) {
  if (Object.hasOwn(realtime, model)) return connect(model as keyof typeof realtime, events, signal)
  const account = (await modsStatus()).providers.groq
  if (!account?.configured || !account.granted || !account.models.transcribe?.includes(model.slice(5)))
    throw Error("Grant required")
  return batches(model, seconds, overlap, events, signal)
}
export async function serve(
  input: AsyncIterable<Record<string, unknown>>,
  emit: (msg: Record<string, unknown>) => void,
  open = start,
) {
  const controller = new AbortController()
  let session: Session | undefined
  const failure = Promise.withResolvers<never>()
  const events: Events = {
    text(text, draft, at) {
      if (!controller.signal.aborted && text.trim())
        emit({ event: draft ? "draft" : "transcript", text: text.slice(0, 16000), at })
    },
    fail() {
      failure.reject(Error("Service unavailable"))
    },
  }
  async function run() {
    for await (const msg of input) {
      if (controller.signal.aborted) return
      if (!session) {
        const { model, chunkSeconds: n, overlapSeconds: k } = msg
        if (
          msg.action !== "meeting-session" ||
          msg.protocol !== 1 ||
          typeof model !== "string" ||
          !models.includes(model) ||
          typeof n !== "number" ||
          !Number.isInteger(n) ||
          n < 2 ||
          n > 480 ||
          typeof k !== "number" ||
          !Number.isInteger(k * 2) ||
          k < 0 ||
          k > 5 ||
          k >= n ||
          Object.keys(msg).some(
            (key) => !["model", "protocol", "action", "chunkSeconds", "overlapSeconds"].includes(key),
          )
        )
          throw Error("Invalid model or settings")
        session = await open(model, n, k, events, controller.signal)
        emit({ event: "started" })
      } else if (msg.action === "audio") {
        const pcm = msg.pcm
        if (
          typeof pcm !== "string" ||
          !pcm.length ||
          pcm.length > 12800 ||
          !/^([A-Za-z0-9+/]+)={0,2}$/.test(pcm) ||
          Buffer.byteLength(pcm, "base64") % 2 ||
          Buffer.from(pcm, "base64").toString("base64") !== pcm
        )
          throw Error("Bad audio")
        session.audio(pcm)
      } else if (msg.action === "flush") session.flush()
      else if (msg.action === "stop" && typeof msg.flush === "boolean") {
        await session.stop(msg.flush)
        emit({ event: "done" })
        return
      } else throw Error("Unknown operation")
    }
    throw Error("Missing stop")
  }
  try {
    await Promise.race([run(), failure.promise])
  } finally {
    controller.abort()
    session?.close()
  }
}
export async function runMeetings(args: string[]) {
  const native = args[0] === origin
  if (native && process.stdin.isTTY) throw Error()
  if (!native) {
    if (args[0] !== "meetings") throw Error()
    if (args[1] === "models") {
      console.log(JSON.stringify(models))
      return
    }
    if (args[1] === "register") {
      register()
      return
    }
    if (args[1] !== "live" || !args[2]) throw Error()
  }
  try {
    await serve(native ? frames(Bun.stdin.stream()) : raw(args[2]!, Bun.stdin.stream()), (value) =>
      write(value, native),
    )
  } catch {
    if (native) write({ event: "error", code: "transcription_failed" }, true)
    throw Error("Meeting failed")
  }
}
