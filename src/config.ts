import { homedir } from "node:os"
import { mkdirSync, readFileSync, renameSync, writeFileSync, chmodSync, existsSync } from "node:fs"
import { dirname, join, resolve } from "node:path"
import { providerAccess } from "./mods"
import type { Settings } from "./types"
import { modelsFor, validateSettings } from "./models"

export const DEFAULT_SETTINGS: Settings = {
  schemaVersion: 2,
  provider: "groq",
  model: "whisper-large-v3-turbo",
  language: "auto",
  access: "local",
  diarize: false,
  cleanup: false,
  prompt: "",
  chunkSeconds: 900,
  chunkOverlapSeconds: 0,
  continuityChars: 0,
  chunkConcurrency: 1,
  maxUploadMb: 24,
  maxRetries: 10,
  initialRetrySeconds: 30,
  keepAudio: false,
  keepChunks: false,
}

export function xdgConfigHome(): string { return process.env.XDG_CONFIG_HOME || join((process.env.HOME || homedir()), ".config") }
export function xdgStateHome(): string { return process.env.XDG_STATE_HOME || join((process.env.HOME || homedir()), ".local", "state") }
export function configPath(): string {
  return process.env.TRANSCRIBE_CONFIG_DIR
    ? join(resolve(process.env.TRANSCRIBE_CONFIG_DIR), "config.json")
    : join(xdgConfigHome(), "transcribe", "config.json")
}

export function legacyConfigPaths(): string[] {
  return [
    join(xdgConfigHome(), "dotfiles", "transcribe", "config.json"),
    join(xdgConfigHome(), "dotfiles", "transcribe.json"),
  ]
}

export function stateRoot(): string {
  if (process.env.TRANSCRIBE_STATE_DIR) return resolve(process.env.TRANSCRIBE_STATE_DIR)
  const preferred = join(xdgStateHome(), "transcribe")
  const legacy = join(xdgStateHome(), "dotfiles", "transcribe")
  return existsSync(preferred) || !existsSync(legacy) ? preferred : legacy
}

function asNumber(value: unknown, fallback: number): number { const number = Number(value); return Number.isFinite(number) ? number : fallback }
function asBoolean(value: unknown, fallback: boolean): boolean { return value === undefined ? fallback : value === true || value === 1 || value === "1" }

export function normalizeSettings(raw: Record<string, unknown> = {}): Settings {
  const legacy = (camel: string, snake: string): unknown => raw[camel] ?? raw[snake]
  const provider = String(legacy("provider", "provider") ?? DEFAULT_SETTINGS.provider) as Settings["provider"]
  let model = String(legacy("model", "model") ?? "")
  if (!model) model = modelsFor(provider).find((candidate) => candidate.default)?.id || ""
  const settings: Settings = {
    schemaVersion: 2,
    access: providerAccess(raw.access),
    ...(raw.rewriteProvider!==undefined ? {rewriteProvider:String(raw.rewriteProvider)} : {}),
    rewriteModel:String(raw.rewriteModel ?? "gpt-6-luna"),
    effort:String(raw.effort ?? "auto"),
    serviceTier:String(raw.serviceTier ?? "default"),
    provider,
    model,
    language: String(legacy("language", "language") ?? DEFAULT_SETTINGS.language),
    diarize: asBoolean(legacy("diarize", "diarize"), false),
    cleanup: asBoolean(legacy("cleanup", "cleanup"), false),
    prompt: String(legacy("prompt", "prompt") ?? ""),
    chunkSeconds: asNumber(legacy("chunkSeconds", "chunk_seconds"), DEFAULT_SETTINGS.chunkSeconds),
    chunkOverlapSeconds: asNumber(legacy("chunkOverlapSeconds", "chunk_overlap_seconds"), DEFAULT_SETTINGS.chunkOverlapSeconds),
    continuityChars: asNumber(legacy("continuityChars", "continuity_chars"), DEFAULT_SETTINGS.continuityChars),
    chunkConcurrency: asNumber(legacy("chunkConcurrency", "chunk_concurrency"), DEFAULT_SETTINGS.chunkConcurrency),
    maxUploadMb: asNumber(legacy("maxUploadMb", "max_upload_mb"), DEFAULT_SETTINGS.maxUploadMb),
    maxRetries: asNumber(legacy("maxRetries", "max_retries"), DEFAULT_SETTINGS.maxRetries),
    initialRetrySeconds: asNumber(legacy("initialRetrySeconds", "initial_retry_seconds"), DEFAULT_SETTINGS.initialRetrySeconds),
    keepAudio: asBoolean(legacy("keepAudio", "keep_audio"), false),
    keepChunks: asBoolean(legacy("keepChunks", "keep_chunks"), false),
  }
  if (settings.access!=="mods" && provider === "openai" && /^(gpt-4o(-mini)?-transcribe(-diarize)?|whisper-1)$/.test(model)) {
    settings.model = "gpt-transcribe"
    settings.diarize = false
  }
  return settings
}

export type FormKind = "file" | "youtube"

// Read the existing terminal defaults until a form saves its own choices.
function formPath(kind: FormKind): string {
  return join(dirname(configPath()), kind === "file" ? "file.json" : "youtube.json")
}

export function loadSettings(kind?: FormKind): Settings {
  const preferred = configPath()
  const paths = kind ? [formPath(kind),preferred,...legacyConfigPaths()] : [preferred,...legacyConfigPaths()]
  const target = paths.find(existsSync) || preferred
  if (!existsSync(target)) return { ...DEFAULT_SETTINGS }
  try {
    const settings = normalizeSettings(JSON.parse(readFileSync(target, "utf8")))
    if (legacyConfigPaths().includes(target) && !existsSync(preferred)) saveSettings(settings)
    return settings
  } catch { throw new Error("The saved settings could not be read. Check the config file before proceeding; no provider was selected.") }
}

export function saveSettings(settings: Settings, kind?: FormKind): void {
  const errors = validateSettings(settings)
  if (errors.length) throw new Error(errors.join(" "))
  const target = kind ? formPath(kind) : configPath()
  mkdirSync(dirname(target), { recursive: true, mode: 0o700 })
  const temporary = `${target}.tmp-${crypto.randomUUID()}`
  writeFileSync(temporary, JSON.stringify(settings, null, 2) + "\n", { mode: 0o600, flag:"wx" })
  chmodSync(temporary, 0o600)
  renameSync(temporary, target)
}
