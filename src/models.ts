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
export const MODELS = catalog as ModelCapability[]

export function modelsFor(provider: Provider): ModelCapability[] {
  return MODELS.filter((model) => model.provider === provider)
}

export function effectiveModel(settings: Settings): ModelCapability {
  const id = settings.diarize && settings.provider === "openai" ? "gpt-4o-transcribe-diarize" : settings.model
  const model = MODELS.find((candidate) => candidate.provider === settings.provider && candidate.id === id)
  if (!model) throw new Error(`Unsupported ${settings.provider} model: ${id}`)
  return model
}

export function validateSettings(settings: Settings): string[] {
  const errors: string[] = []
  if (settings.access !== undefined && !["local","mods"].includes(settings.access)) errors.push("Choose local or mods access.")
  if (settings.access === "mods" && !["groq","openai","youtube-transcript"].includes(settings.provider))
    errors.push("Desktop Mods file transcription supports OpenAI and Groq only. Select a local key for other providers.")
  if (settings.diarize && settings.provider !== "openai" && !(settings.provider === "microsoft" && settings.model === "MAI-Transcribe-2")) errors.push("Diarization requires OpenAI or Microsoft MAI-Transcribe-2.")
  try { effectiveModel(settings) } catch (error) { errors.push((error as Error).message) }
  for (const [name, value, minimum, maximum] of [
    ["chunk seconds", settings.chunkSeconds, 10,86400],
    ["chunk concurrency", settings.chunkConcurrency, 1,16],
    ["maximum upload MB", settings.maxUploadMb, 1,1024],
    ["maximum retries", settings.maxRetries, 0,50],
    ["initial retry seconds", settings.initialRetrySeconds, 1,300],
    ["context characters",settings.continuityChars,0,100000],
  ] as const) if (!Number.isSafeInteger(value) || value < minimum || value > maximum)
    errors.push(`${name} must be a whole number between ${minimum} and ${maximum}.`)
  if (!Number.isSafeInteger(settings.chunkOverlapSeconds) || settings.chunkOverlapSeconds < 0 || settings.chunkOverlapSeconds >= settings.chunkSeconds) errors.push("Chunk overlap must be non-negative and shorter than the chunk.")
  if (!settings.language.trim()) errors.push("Language cannot be blank.")
  return errors
}
