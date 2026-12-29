import { existsSync, realpathSync } from "node:fs"
import { isAbsolute, join } from "node:path"
import { homedir } from "node:os"

import { rewriteModels, validModsModel } from "./models"

const LIMIT = 40 * 1024 * 1024
const uncertain = "No confirmed result from Desktop Mods. The provider may have processed the request. Check before retrying."
const unavailable = "Desktop Mods is unavailable. Check the installed launcher and AI Providers permission."

function launcher() {
  if (process.env.KOL_ALLOW_MODS === "0") throw new Error(unavailable)
  const companion = join(homedir(), ".local/lib/kol-provider-bridge/kol-bridge")
  const linux = join(homedir(), ".local/bin/mods")
  let legacy = false
  if (!process.env.DESKTOP_MODS_BIN && process.platform === "linux") {
    try { legacy = /\/desktop-mods\/0\.2\.[0-3]\/mods$/.test(realpathSync(linux)) } catch {}
  }
  const path = process.env.DESKTOP_MODS_BIN || (process.platform === "linux"
    ? (legacy && existsSync(companion) ? companion : linux) : process.platform === "win32" && process.env.LOCALAPPDATA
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
async function exchange(request: Operation, version:number): Promise<Record<string,unknown>> {
  const input = new Blob([JSON.stringify({ ...request, v: version, client: "kol" })])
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
      if (total > (status ? 4194304 : LIMIT)) throw new Error()
      chunks.push(chunk)
    }
    if (await proc.exited !== 0) throw new Error()
    result = JSON.parse(Buffer.concat(chunks).toString("utf8"))
    if (result?.v !== version || typeof result.ok !== "boolean") throw new Error()
    if (result.ok && (!result.data || typeof result.data !== "object" || Array.isArray(result.data))) throw new Error()
  } catch {
    proc.kill("SIGKILL")
    throw new Error(status ? unavailable : uncertain)
  } finally { clearTimeout(timer) }
  if (!result.ok) throw new Error(failure(result.code))
  return result.data
}

export async function modsStatus() {
  let version = 2
  const data = await exchange({op:"status"},2).catch(() => {
    version = 1
    return exchange({op:"status"},1)
  })
  const providers = data.providers as Record<string, any>
  const defaults = data.defaults as Record<string, any> | undefined
  if (!providers || typeof providers !== "object" || Array.isArray(providers)) throw new Error(unavailable)
  const output: Record<string, { name:string, kind:string, protocol:string, configured:boolean, granted:boolean, models:Record<string,string[]> }> = {}
  const choices: Record<string, {provider:string, model:string}> = {}
  for (const [key,info] of Object.entries(providers)) {
    const builtin = ["openai","groq","deepgram","assemblyai","elevenlabs"].includes(key)
    if (!builtin && (version!==2 || !/^custom-[a-f0-9]{32}$/.test(key) || info?.granted!==true)) continue
    const kind = info?.kind ?? key
    if (!["openai","groq","custom","deepgram","assemblyai","elevenlabs"].includes(kind) || (builtin && kind!==key)) continue
    const models: Record<string,string[]> = {}
    for (const task of ["transcribe","text"]) {
      const ids = info?.models?.[task]
      const allowed = Array.isArray(ids) && info.granted===true ? ids.filter(id =>
        typeof id==="string" && validModsModel(id) &&
        !(task==="transcribe" && ["gpt-live-transcribe","gpt-realtime-whisper"].includes(id))).slice(0,256) : []
      models[task]=allowed
      const pick=defaults?.[task]
      if (pick?.provider===key && allowed.includes(pick.model)) choices[task]={provider:key,model:pick.model}
    }
    output[key]={kind, name:typeof info?.name==="string"?info.name.slice(0,100):key,
      protocol:info?.protocol==="responses"?"responses":"chat", configured:info?.configured===true,
      granted:info?.granted===true,models}
  }
  return {version,providers:output,defaults:choices}
}

export async function mods(request: Operation, pause?: AbortSignal): Promise<Record<string,unknown>> {
  const status=await modsStatus()
  if(request.op==="status") return status
  const row=status.providers[request.provider]
  if(!row?.granted || !row.configured || !row.models[request.op]?.includes(request.model))
    throw new Error("Grant this account and model access in Desktop Mods or reselect the provider.")
  if(request.op==="text" && (row.kind!=="openai" || !rewriteModels.includes(request.model))) {
    const {instructions,input}=request.data
    request={...request,data:{instructions,input}}
  }
  if (pause?.aborted) throw new Error("Paused before upload.")
  return exchange(request,status.version)
}
