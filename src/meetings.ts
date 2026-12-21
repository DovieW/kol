import { accessSync, constants, mkdirSync, renameSync, writeFileSync, writeSync } from "node:fs"
import { homedir } from "node:os"
import { basename, isAbsolute, join } from "node:path"
import { connect, realtime, type Events, type Session } from "./meeting-services"
import { batches, viaMods } from "./meeting-chunks"
import { mods, modsStatus } from "./mods"

export const origin = "chrome-extension://heohbljjdnlklnheaohejlgkakcbfdhe/"
const host = "app.kol.meetings"
const models = [...Object.keys(realtime), ...Object.keys(realtime).map((id) => "mods:" + id), ...viaMods]
function register() {
  if (!/^transcribe(\.exe)?$/i.test(basename(process.execPath)))
    throw Error("Register the installed executable")
  const exe = process.platform === "linux" && process.env.APPIMAGE ? process.env.APPIMAGE : process.execPath
  if (!isAbsolute(exe)) throw Error("Choose a permanent location for Kol before registering it.")
  accessSync(exe, constants.X_OK)
  const dir =
    process.platform === "win32"
      ? join(process.env.LOCALAPPDATA!, "Kol", "NativeMessagingHosts")
      : process.platform === "darwin"
        ? join(homedir(), "Library/Application Support/Google/Chrome/NativeMessagingHosts")
        : join(
            process.env.XDG_CONFIG_HOME || join(homedir(), ".config"),
            "google-chrome/NativeMessagingHosts",
          )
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
  let maximum = 16384,
    first = true
  for await (const block of input) {
    bytes = Buffer.concat([bytes, block])
    while (bytes.length >= 4) {
      const n = bytes.readUInt32LE()
      if (!n || n > maximum) throw Error("Frame too large")
      if (bytes.length < n + 4) break
      const frame: unknown = JSON.parse(bytes.toString("utf8", 4, 4 + n))
      if (!frame || typeof frame !== "object" || Array.isArray(frame)) throw Error("Invalid frame")
      if (
        first &&
        "action" in frame &&
        frame.action === "library" &&
        "protocol" in frame &&
        frame.protocol === 2
      )
        maximum = 220000
      first = false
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
  const id = model.slice(5)
  const managed = await modsStatus()
  const live = Object.hasOwn(realtime, id) ? (id as keyof typeof realtime) : undefined
  const kind = live ? realtime[live] : id === "gpt-transcribe" ? "openai" : "groq"
  const account = managed.providers[kind]
  if (!account?.configured || !account.granted || !account.models.transcribe?.includes(id))
    throw Error("Grant required")
  if (live) {
    const { session } = await mods({ op: "transcribe", provider: kind, model: id, data: {} }, signal)
    if (typeof session !== "string" || !session) throw Error("No session credential")
    signal.throwIfAborted()
    return connect(live, events, signal, session)
  }
  return batches(model, seconds, overlap, events, signal)
}
export async function serve(
  input: AsyncIterable<Record<string, unknown>>,
  emit: (msg: Record<string, unknown>) => void,
  open = start,
) {
  let library: import("./transcript-library").TranscriptLibrary | undefined
  let handle: ((msg: Record<string, unknown>) => Record<string, unknown>) | undefined
  const controller = new AbortController()
  let session: Session | undefined
  const failure = Promise.withResolvers<never>()
  const events: Events = {
    text(text, draft, at) {
      if (controller.signal.aborted || !text.trim()) return
      const frame = { event: draft ? "draft" : "transcript", text, at }
      if (Buffer.byteLength(JSON.stringify(frame)) < 256000) return emit(frame)
      // A draft replaces its predecessor, so only finals can span frames.
      // Even a JSON-escaped control character takes at most six bytes per unit.
      if (draft) return
      for (let offset = 0; offset < text.length;) {
        let end = Math.min(text.length, offset + 40000)
        if (end < text.length) {
          const space = text.lastIndexOf(" ", end - 1)
          if (space > offset + 20000) end = space + 1
          else if (/[\uD800-\uDBFF]/.test(text[end - 1]!)) end--
        }
        emit({ ...frame, text: text.slice(offset, end) })
        offset = end
      }
    },
    fail() {
      failure.reject(Error("Service unavailable"))
    },
  }
  async function run() {
    for await (const msg of input) {
      if (controller.signal.aborted) return
      if (handle) {
        try {
          emit({ ok: true, ...handle(msg) })
        } catch (e) {
          emit({
            ok: false,
            code:
              e instanceof Error && e.message === "Conflict"
                ? "conflict"
                : e instanceof Error && e.message === "Missing"
                  ? "missing"
                  : "library_failed",
          })
          return
        }
        continue
      }
      if (!session && msg.action === "library" && msg.protocol === 2 && typeof msg.scope === "string") {
        const { TranscriptLibrary, openInKol } = await import("./transcript-library")
        library = new TranscriptLibrary()
        // Never allow the browser transport to enter the local Desktop collection.
        if (
          msg.scope ===
          (await import("node:crypto")).createHash("sha256").update("desktop-mods").digest("hex")
        )
          throw Error("Invalid scope")
        handle = library.session(msg.scope, openInKol)
        emit({ ok: true, protocol: 2 })
        continue
      }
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
        if (!controller.signal.aborted) emit({ event: "done" })
        return
      } else throw Error("Unknown operation")
    }
    if (!handle) throw Error("Missing stop")
  }
  try {
    await Promise.race([run(), failure.promise])
  } finally {
    controller.abort()
    session?.close()
    library?.close()
  }
}
export async function runMeetings(args: string[]) {
  const native = args[0] === origin
  if (native && process.stdin.isTTY) throw Error()
  if (!native) {
    if (args[0] !== "meetings") throw Error()
    if (args[1] === "records" && !process.stdin.isTTY) {
      const { libraryAction } = await import("./transcript-library")
      let length = 0
      const chunks: Uint8Array[] = []
      for await (const data of Bun.stdin.stream()) {
        length += data.length
        if (length > 40 * 1024 * 1024) throw Error("Input too large")
        chunks.push(data)
      }
      const result = libraryAction(JSON.parse(Buffer.concat(chunks).toString("utf8")))
      await Bun.write(Bun.stdout, JSON.stringify(result))
      return
    }
    if (args[1] === "library") {
      await serve(frames(Bun.stdin.stream()), (value) => write(value, true))
      return
    }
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
