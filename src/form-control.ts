import { loadSettings, normalizeSettings, saveSettings } from "./config"
import { efforts, MODELS, rewriteModels, tiers, validateSettings } from "./models"
import type { Settings } from "./types"

// Keep this exhaustive. Adding a workbench field also requires describing
// its type and constraints for callers who don't have the editor open.
const fields = {
  schemaVersion: { type: "integer", readOnly: true },
  access: { type: "string", values: ["local", "mods"] },
  provider: { type: "string", catalog: "models", custom: "mods" },
  model: { type: "string", catalog: "models", custom: "mods" },
  language: { type: "string", minLength: 1 },
  diarize: { type: "boolean", requires: "Microsoft MAI-Transcribe-2" },
  cleanup: { type: "boolean", appliesTo: "youtube-transcript" },
  rewriteProvider: { type: "string", optional: true },
  rewriteModel: { type: "string", catalog: "writing", custom: "mods" },
  effort: { type: "string", catalog: "writing" },
  serviceTier: { type: "string", catalog: "writing" },
  prompt: { type: "string", private: true },
  chunkSeconds: { type: "integer", min: 10, max: 86400 },
  chunkOverlapSeconds: { type: "integer", min: 0, lessThan: "chunkSeconds" },
  continuityChars: { type: "integer", min: 0, max: 100000 },
  chunkConcurrency: { type: "integer", min: 1, max: 16 },
  maxUploadMb: { type: "integer", min: 1, max: 1024 },
  maxRetries: { type: "integer", min: 0, max: 50 },
  initialRetrySeconds: { type: "integer", min: 1, max: 300 },
  keepAudio: { type: "boolean" },
  keepChunks: { type: "boolean" },
} satisfies Record<keyof Settings, {type:string, [key:string]:unknown}>

type Args = Record<string, unknown>
function fieldName(key: unknown): keyof Settings {
  if (typeof key !== "string" || !Object.hasOwn(fields,key) || key === "schemaVersion")
    throw Error("Unknown or read-only preference. See kol forms schema.")
  return key as keyof Settings
}
export function configureForm(args: Args) {
  const defaults = normalizeSettings()
  if (args.kind === "schema") {
    return {schemaVersion:1, fields, defaults, models: MODELS,
      writing:rewriteModels.map(id=>({id, efforts:["auto", ...efforts(id)], tiers:tiers(id)})),
      scopes:["file","youtube","terminal"], fallback:"Unsaved forms use terminal defaults."}
  }
  if (args.kind !== "file" && args.kind !== "youtube" && args.kind !== "terminal")
    throw Error("Choose file, youtube or terminal.")
  const kind = args.kind === "terminal" ? undefined : args.kind
  const before = normalizeSettings({...loadSettings(kind)})
  const next: Args = {...before}
  const changes = args.changes || {}
  const reset = args.reset || []
  if (!Array.isArray(reset) || typeof changes !== "object" || Array.isArray(changes))
    throw Error("Supply a changes object and an array of keys to reset.")
  for (const name of reset) {
    const key = fieldName(name)
    if (Object.hasOwn(changes,key)) throw Error("Change or reset each field only once.")
    next[key] = defaults[key]
  }
  for (const [name,value] of Object.entries(changes)) {
    const key = fieldName(name)
    const type = fields[key].type
    if (type === "integer" ? !Number.isSafeInteger(value) : typeof value !== type)
      throw Error("Invalid type for " + key + ".")
    next[key] = value
  }
  const settings = normalizeSettings(next)
  for (const name of Object.keys(changes)) {
    const key = fieldName(name)
    if (settings[key] !== next[key]) throw Error("Check the selected value for " + key + ".")
  }
  const changed = (Object.keys(fields) as (keyof Settings)[]).filter(key=>before[key]!==settings[key])
  if (changed.length) {
    if (kind === "file" && settings.provider === "youtube-transcript")
      throw Error("Subtitle extraction requires the YouTube form.")
    const errors = validateSettings(settings)
    if (errors.length) throw Error(errors.join(" "))
    if (args.apply === true) saveSettings(settings,kind)
  }
  const {prompt,...publicSettings}=settings
  return {kind:args.kind, applied:args.apply===true, changed,
    values:args.content===true ? settings : {...publicSettings,prompt:{redacted:true,configured:Boolean(prompt)}}}
}
