import { existsSync } from "node:fs"
import { isAbsolute, join } from "node:path"
import { homedir } from "node:os"

import { rewriteModels } from "./models"

const LIMIT = 40 * 1024 * 1024
const uncertain = "No confirmed result from Desktop Mods. The provider may have processed the request. Check before retrying."
const unavailable = "Desktop Mods is unavailable. Check the installed launcher and AI Providers permission."

function launcher() {
  const companion = join(homedir(), ".local/lib/kol-provider-bridge/kol-bridge")
  const path = process.env.DESKTOP_MODS_BIN || (process.platform === "linux"
    ? (existsSync(companion) ? companion : join(homedir(), ".local/bin/mods")) : process.platform === "win32" && process.env.LOCALAPPDATA
      ? join(process.env.LOCALAPPDATA, "Desktop Mods", "Programs", "commands", "mods.exe") : "")
  if (!isAbsolute(path)) throw new Error(unavailable)
  return path
}

export function providerAccess(value: unknown): "local" | "mods" {
  if (value === undefined || value === "local") return "local"
  if (value === "mods") return value
  throw new Error("Access must be local or mods.")
}

function failure(code: unknown) {
  switch (code) {
    case "access_denied": case "unrecognized_client": case "unconfigured":
      return "Grant this compiled application access in Desktop Mods → AI Providers and check the saved key."
    case "unsupported_selection": case "unsupported_option":
      return "Desktop Mods does not support this provider, model or option."
    case "request_too_large": case "invalid_request":
      return "Desktop Mods rejected this request. Check the input size and settings."
    case "provider_401": case "provider_403": return "Check provider credentials and model access in Desktop Mods."
    case "provider_429": return "Provider rate or quota limit reached. Check before retrying."
    case "provider_400": case "provider_404": case "provider_413": case "provider_422":
      return "The provider rejected this request. Check your input and model settings."
    default: return uncertain
  }
}

type Operation = { op: "status" } | { op: "text" | "transcribe", provider: string, model: string, data: Record<string,unknown> }

// Only payloads go through the pipe. Never fall back to a different credential,
// surface helper stderr or automatically resubmit an ambiguous request.
export async function mods(request: Operation): Promise<Record<string,unknown>> {
  const input = new Blob([JSON.stringify({ ...request, v: 1, client: "kol" })])
  if (input.size > LIMIT) throw new Error(failure("request_too_large"))
  const env = Object.fromEntries(Object.entries(process.env).filter(([name]) => !/(_KEY$|TOKEN|SECRET|PASSWORD|^KOL_)/i.test(name)))
  const program = launcher()
  let proc
  try {
    proc = Bun.spawn([program, "provider-bridge", "--stdio"], { stdin: input, stdout: "pipe", stderr: "ignore", env })
  } catch { throw new Error(unavailable) }
  const status = request.op === "status"
  const timer = setTimeout(() => proc.kill("SIGKILL"), status ? 10_000 : 540_000)
  let result
  try {
    const chunks: Uint8Array[] = []
    let total = 0
    for await (const chunk of proc.stdout) {
      total += chunk.byteLength
      if (total > (status ? 131_072 : LIMIT)) throw new Error()
      chunks.push(chunk)
    }
    if (await proc.exited !== 0) throw new Error()
    result = JSON.parse(Buffer.concat(chunks).toString("utf8"))
    if (result?.v !== 1 || typeof result.ok !== "boolean") throw new Error()
    if (result.ok && (!result.data || typeof result.data !== "object" || Array.isArray(result.data))) throw new Error()
  } catch {
    proc.kill("SIGKILL")
    throw new Error(status ? unavailable : uncertain)
  } finally { clearTimeout(timer) }
  if (!result.ok) throw new Error(failure(result.code))
  return result.data
}

export async function modsStatus() {
  const data = await mods({ op: "status" })
  const providers = data.providers as Record<string, any> | undefined
  const defaults = data.defaults as Record<string, any> | undefined
  if (!providers || !defaults) throw new Error(unavailable)
  const output: Record<string, { configured:boolean, granted:boolean, models:Record<string,string[]> }> = {}
  const choices: Record<string, { provider:string, model:string }> = {}
  for (const name of ["openai","groq"]) {
    const info = providers[name]
    const models: Record<string,string[]> = {}
    for (const task of ["transcribe","text"]) {
      const ids = info?.models?.[task]
      const allowed = Array.isArray(ids) ? ids.filter(id => typeof id === "string" && /^[a-zA-Z0-9_./:-]{1,128}$/.test(id)
        && (name !== "openai" || (task === "transcribe" ? id === "gpt-transcribe" : rewriteModels.includes(id)))) : []
      models[task] = allowed
      const pick = defaults[task]
      if (pick?.provider === name && allowed.includes(pick.model)) choices[task] = { provider:name, model:pick.model }
    }
    output[name] = { configured:info?.configured === true, granted:info?.granted === true, models }
  }
  return { providers:output, defaults:choices }
}
