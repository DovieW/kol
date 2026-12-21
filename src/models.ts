import type { Provider, Settings } from "./types"

export interface ModelCapability {
  provider: Provider
  id: string
  label: string
  diarization: boolean
  prompt: boolean
  timestamps: boolean
  languageField: "language" | "languages" | "none"
  default?: boolean
}

import catalog from "./catalog.json"
export const MODELS = catalog.filter((m) => !m.live) as ModelCapability[]

export function modelsFor(provider: Provider): ModelCapability[] {
  return MODELS.filter((model) => model.provider === provider)
}

export function effectiveModel(settings: Settings): ModelCapability {
  const id = settings.model
  const model = MODELS.find(
    (candidate) => candidate.provider === settings.provider && candidate.id === id,
  )
  if (!model && settings.access==="mods" && bridgeId(settings.provider) && validFileModel(id))
    return {provider:settings.provider,id,label:id,diarization:false,prompt:false,timestamps:false,languageField:"language"}
  if (!model) throw new Error(`Unsupported ${settings.provider} model: ${id}`)
  return model
}

import bundled from "./writing.json"
import { readFileSync, statSync } from "node:fs"
import { homedir } from "node:os"
import { join } from "node:path"
function catalogData(): typeof bundled {
  try {
    const root =
      process.env.KOL_HOME ||
      (process.platform === "linux"
        ? join(process.env.XDG_STATE_HOME || join(homedir(), ".local/state"), "kol")
        : join(process.env.LOCALAPPDATA || join(homedir(), "Library/Application Support"), "kol"))
    const path = join(root, "writing.json")
    if (statSync(path).size > 65536) return bundled
    const data = JSON.parse(readFileSync(path, "utf8"))
    if (
      Array.isArray(data) &&
      data.length &&
      data.every(
        (m) =>
          /^gpt-6(\.\d{1,2})?-(astra|luna|sol|terra)$/.test(m.id) &&
          Array.isArray(m.tiers) &&
          m.tiers.includes("default") &&
          m.tiers.every(
            (t: string) =>
              ["default", "fast", "flex", "ultrafast"].includes(t) &&
              !(m.id === "gpt-6.3-astra" && t === "ultrafast"),
          ) &&
          Array.isArray(m.efforts) &&
          m.efforts.length &&
          m.efforts.every((e: string) => ["none", "low", "medium", "high", "xhigh", "max"].includes(e)),
      )
    )
      return data
  } catch {}
  return bundled
}
const writing = catalogData()
export const rewriteModels = writing.map((m) => m.id)
export const tiers = (model = "gpt-6-luna") => writing.find((m) => m.id === model)?.tiers || []
export const efforts = (model = "gpt-6-luna") => writing.find((m) => m.id === model)?.efforts || []
export function writingOptions({
  rewriteModel: model = "gpt-6-luna",
  serviceTier: service_tier = "default",
  effort = "auto",
}: Pick<Settings, "rewriteModel" | "serviceTier" | "effort">) {
  if (!tiers(model).includes(service_tier) || (effort !== "auto" && !efforts(model).includes(effort)))
    throw Error("Unsupported OpenAI rewrite model, effort or service tier.")
  return {
    model,
    service_tier,
    reasoning: { effort: effort === "auto" ? efforts(model)[0] : effort },
    text: { verbosity: "low" },
    store: false,
  }
}
export const bridgeId = (id:string) => /^(openai|groq|custom-[a-f0-9]{32})$/.test(id)
export const validModsModel = (id:string) => /^[\p{L}\p{N}_.:-][\p{L}\p{N}_./:-]{0,160}$/u.test(id)
const validFileModel = (id:string) => validModsModel(id) && !["gpt-live-transcribe","gpt-realtime-whisper"].includes(id)
export function validateSettings(settings: Settings): string[] {
  const errors: string[] = []
  if (settings.cleanup && settings.provider === "youtube-transcript") {
    if (settings.rewriteProvider && settings.rewriteProvider !== "openai" &&
        (settings.access !== "mods" || !bridgeId(settings.rewriteProvider)))
      errors.push("Select a Desktop Mods rewrite account.")
    try {
      if (settings.access !== "mods" || rewriteModels.includes(settings.rewriteModel || "gpt-6-luna"))
        writingOptions(settings)
      else if (!validModsModel(settings.rewriteModel || "")) errors.push("Invalid rewrite model.")
    } catch (error) {
      errors.push((error as Error).message)
    }
  }
  if (settings.access !== undefined && !["local", "mods"].includes(settings.access))
    errors.push("Choose local or mods access.")
  if (
    settings.access === "mods" &&
    settings.provider!=="youtube-transcript" && !bridgeId(settings.provider)
  )
    errors.push(
      "Unsupported Desktop Mods account. Select a local key for other providers.",
    )
  if (settings.diarize && !(settings.provider === "microsoft" && settings.model === "MAI-Transcribe-2"))
    errors.push("Diarization requires Microsoft MAI-Transcribe-2.")
  try {
    effectiveModel(settings)
  } catch (error) {
    errors.push((error as Error).message)
  }
  for (const [name, value, minimum, maximum] of [
    ["chunk seconds", settings.chunkSeconds, 10, 86400],
    ["chunk concurrency", settings.chunkConcurrency, 1, 16],
    ["maximum upload MB", settings.maxUploadMb, 1, 1024],
    ["maximum retries", settings.maxRetries, 0, 50],
    ["initial retry seconds", settings.initialRetrySeconds, 1, 300],
    ["context characters", settings.continuityChars, 0, 100000],
  ] as const)
    if (!Number.isSafeInteger(value) || value < minimum || value > maximum)
      errors.push(`${name} must be a whole number between ${minimum} and ${maximum}.`)
  if (
    !Number.isSafeInteger(settings.chunkOverlapSeconds) ||
    settings.chunkOverlapSeconds < 0 ||
    settings.chunkOverlapSeconds >= settings.chunkSeconds
  )
    errors.push("Chunk overlap must be non-negative and shorter than the chunk.")
  if (!settings.language.trim()) errors.push("Language cannot be blank.")
  return errors
}
