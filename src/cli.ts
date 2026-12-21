import { authentication, AUTH_PROVIDERS } from "./auth"
import { existsSync, readFileSync } from "node:fs"
import { basename, join, resolve } from "node:path"
import { modsStatus, providerAccess } from "./mods"
import { loadSettings } from "./config"
import { JobRunner } from "./job"
import { modelsFor, writingOptions } from "./models"
import { commandExists } from "./process"
import { compareTranscripts } from "./providers"
import { createAndRun } from "./service"
import { Library } from "./storage"
import type { Provider, Settings } from "./types"

import { version } from "../package.json"
export const VERSION = version

export const HELP = `Usage:
  transcribe
  transcribe meetings models
  transcribe meetings register
  transcribe meetings live MODEL  (24 kHz mono PCM16LE on stdin, JSON lines out)
  transcribe run INPUT [--name NAME] [settings]
  transcribe resume RUN
  transcribe restart RUN
  transcribe compare LEFT RIGHT [--access local|mods] [--rewrite-model MODEL]
      Send two completed runs or TXT files to OpenAI. Use ./ for a file path.
  transcribe providers status
  transcribe export RUN --format txt|json --output PATH [--replace]
  transcribe migrate [PATH...]
  transcribe doctor
  transcribe settings
  transcribe version

Run settings:
  --rewrite-provider ACCOUNT_ID (Desktop Mods caption cleanup)
  --provider ACCOUNT_ID|openai|groq|fireworks|microsoft|youtube-transcript
  --rewrite-model ID            Caption cleanup model
  --effort LEVEL                Reasoning effort (default auto)
  --service-tier TIER           default, fast, flex (Luna), ultrafast (Sol/6.2 Astra)
  --model MODEL                 Provider transcription model
  --language CODE               Remembered language hint
  --diarize / --no-diarize      Microsoft MAI-Transcribe-2 speaker labels
  --access local|mods           Use local credentials or Desktop Mods
  --prompt TEXT / --no-prompt   Set or clear context for this provider and task
  --chunk-seconds N             Default: 900
  --chunk-overlap-seconds N     Default: 0
  --continuity-chars N          Prior transcript context; forces sequential chunks
  --chunk-concurrency N         Concurrent chunk uploads
  --max-upload-mb N             Default: 24
  --max-retries N               Default: 10
  --initial-retry-seconds N     Default: 30
  --cleanup / --no-cleanup       Enable/disable subtitle cleanup
  --keep-audio / --keep-chunks

Use Authentication in the TUI to save API keys in your system wallet.
OPENAI_API_KEY, GROQ_API_KEY, FIREWORKS_API_KEY, and AZURE_SPEECH_KEY
override saved credentials. Microsoft also needs AZURE_SPEECH_ENDPOINT
or a saved Speech resource endpoint.`

function take(args: string[], index: number, flag: string): string {
  const value = args[index + 1]
  if (!value || value.startsWith("--")) throw new Error(`${flag} requires a value.`)
  args.splice(index, 2)
  return value
}

function parseSettings(args: string[]): { settings: Settings, name?: string } {
  const saved = loadSettings()
  const settings = {...saved}
  let prompt: string | undefined
  let name: string | undefined
  let providerChanged = false, modelChanged = false
  let diarize: boolean | undefined, cleanup: boolean | undefined
  for (let index = 0; index < args.length;) {
    const flag = args[index]!
    if (flag === "--name") { name = take(args, index, flag); continue }
    if (flag === "--provider") { settings.provider = take(args, index, flag) as Provider; providerChanged = true; continue }
    if (flag === "--rewrite-provider") { settings.rewriteProvider = take(args,index,flag); continue }
    if (flag === "--rewrite-model") { settings.rewriteModel = take(args,index,flag); continue }
    if (flag === "--effort") { settings.effort = take(args,index,flag); continue }
    if (flag === "--service-tier") { settings.serviceTier = take(args,index,flag); continue }
    if (flag === "--model") { settings.model = take(args, index, flag); modelChanged = true; continue }
    if (flag === "--access") { settings.access = providerAccess(take(args, index, flag)); continue }
    if (flag === "--language") { settings.language = take(args, index, flag); continue }
    if (flag === "--prompt") { prompt = take(args, index, flag); continue }
    if (flag === "--no-prompt") { prompt = ""; args.splice(index, 1); continue }
    const numbers: Record<string, keyof Settings> = { "--chunk-seconds": "chunkSeconds", "--chunk-overlap-seconds": "chunkOverlapSeconds", "--continuity-chars": "continuityChars", "--chunk-concurrency": "chunkConcurrency", "--max-upload-mb": "maxUploadMb", "--max-retries": "maxRetries", "--initial-retry-seconds": "initialRetrySeconds" }
    if (numbers[flag]) { (settings as any)[numbers[flag]!] = Number(take(args, index, flag)); continue }
    if (flag === "--diarize" || flag === "--no-diarize") { diarize = flag === "--diarize"; args.splice(index, 1); continue }
    if (flag === "--keep-audio") { settings.keepAudio = true; args.splice(index, 1); continue }
    if (flag === "--keep-chunks") { settings.keepChunks = true; args.splice(index, 1); continue }
    if (flag === "--cleanup" || flag === "--no-cleanup") { cleanup = flag === "--cleanup"; args.splice(index, 1); continue }
    throw new Error(`Unknown option: ${flag}`)
  }
  // Resolve explicit options together. An incompatible request must fail
  // before saving defaults, preparing media or contacting another provider.
  if (cleanup) {
    if ((providerChanged && settings.provider !== "youtube-transcript") || (modelChanged && settings.model !== "youtube"))
      throw new Error("--cleanup requires the YouTube subtitles provider.")
    settings.provider = "youtube-transcript"
    providerChanged = true
  }
  settings.cleanup = settings.provider === "youtube-transcript" && (cleanup ?? saved.cleanup)
  const sameTask = settings.provider === saved.provider && settings.access === saved.access &&
    (settings.provider !== "youtube-transcript" || (settings.cleanup === saved.cleanup &&
      settings.rewriteProvider === saved.rewriteProvider))
  settings.prompt = prompt ?? (sameTask ? saved.prompt : "")
  if (providerChanged && !modelChanged) settings.model = modelsFor(settings.provider).find((model) => model.default)?.id || ""
  settings.diarize = diarize ?? (providerChanged || modelChanged ? false : settings.diarize)
  return { settings, name }
}

function transcriptPath(library: Library, reference: string): string {
  const run = library.runByReference(reference)
  const path = resolve(reference)
  if (run) {
    if (existsSync(path)) throw new Error("Ambiguous transcript. Use an explicit path such as ./draft.txt for a file or a full run ID for a saved transcript.")
    if (run.status !== "completed") throw new Error("Only completed runs can be compared. A previous transcript may be out of date.")
    return join(run.artifactDir, "transcript.txt")
  }
  if (!existsSync(path)) throw new Error(`Transcript or run not found: ${reference}`)
  return path
}

export async function runCli(argv: string[], library: Library): Promise<number> {
  const command = argv[0]
  if (command === "help" || command === "--help" || command === "-h") { console.log(HELP); return 0 }
  if (command === "version" || command === "--version") { console.log(`transcribe ${VERSION}`); return 0 }
  if (command === "providers" && argv.length === 2 && argv[1] === "status") { console.log(JSON.stringify(await modsStatus(), null, 2)); return 0 }
  if (command === "settings") { console.log(JSON.stringify(loadSettings(), null, 2)); return 0 }
  if (command === "migrate") { const result = library.migrateLegacy(argv.slice(1)); console.log(`Imported ${result.sources} source(s) and ${result.runs} run(s).`); return 0 }
  if (command === "doctor") {
    const checks: Array<[string, boolean, string]> = [
      ["ffmpeg", commandExists("ffmpeg"), "install ffmpeg"], ["ffprobe", commandExists("ffprobe"), "install ffmpeg"], ["yt-dlp", commandExists("yt-dlp"), "install yt-dlp"],
      ["library", existsSync(library.root), library.root],
    ]
    for (const provider of AUTH_PROVIDERS) {
      try {
        const status = await authentication.status(provider.id)
        checks.push([`${provider.label} credential`, status.key !== "not configured", `optional; configure in Authentication or export ${provider.env}`])
        if (provider.id === "microsoft") checks.push(["Microsoft endpoint credential", Boolean(status.endpoint), "optional; configure in Authentication or export AZURE_SPEECH_ENDPOINT"])
      } catch {
        checks.push([`${provider.label} credential`, Boolean(process.env[provider.env]), "wallet unavailable; unlock it, or use environment variables"])
      }
    }
    for (const [name, ok, detail] of checks) console.log(`${ok ? "[OK]" : name.includes("credential") ? "[--]" : "[FAIL]"} ${name}: ${ok ? "ready" : detail}`)
    return checks.some(([name, ok]) => !ok && !name.includes("credential")) ? 1 : 0
  }
  if (command === "run") {
    const input = argv[1]
    if (!input || input.startsWith("--")) throw new Error("run requires a media path or URL.")
    const rest = argv.slice(2), parsed = parseSettings(rest)
    const results = await createAndRun(library, input, parsed.name, parsed.settings, (event) => console.error(`[${event.type.toUpperCase()}] ${event.message}`))
    for (const run of results) {
      if (run.status !== "completed") {
        console.error(`${run.status}: ${run.name}. Resume with transcribe resume ${run.id}`)
        return run.status === "paused" ? 130 : 1
      }
      console.log(join(run.artifactDir, "transcript.txt"))
    }
    return 0
  }
  if (command === "resume" || command === "restart") {
    if (argv.slice(1).some(arg => arg === "--help" || arg === "-h")) { console.log(HELP); return 0 }
    if (argv.length !== 2 || !argv[1] || argv[1].startsWith("-"))
      throw new Error(command + " takes exactly one run reference and no options.")
    const runner = new JobRunner(library, (event) => console.error(`[${event.type.toUpperCase()}] ${event.message}`))
    const run = command === "restart" ? await runner.restart(argv[1]) : await runner.run(argv[1])
    console.log(`${run.status}: ${run.name}`)
    return run.status === "completed" ? 0 : run.status === "paused" ? 130 : 1
  }
  if (command === "compare") {
    const args = argv.slice(1)
    const prefs = {rewriteModel:"gpt-6-luna",serviceTier:"default",effort:"auto"}
    for (const [flag,key] of [["--effort","effort"],["--rewrite-model","rewriteModel"],["--service-tier","serviceTier"]] as const) {
      const at = args.indexOf(flag)
      if (at >= 0) prefs[key] = take(args,at,flag)
    }
    const i = args.indexOf("--access")
    const access = i >= 0 ? providerAccess(take(args,i,"--access")) : loadSettings().access
    argv = [command,...args]
    if (!argv[1] || !argv[2] || argv[3]) throw new Error("compare requires exactly two run references or TXT files.")
    const first = transcriptPath(library, argv[1]), second = transcriptPath(library, argv[2])
    if (first === second) throw new Error("Choose two different transcripts.")
    writingOptions(prefs)
    const a = readFileSync(first, "utf8"), b = readFileSync(second, "utf8")
    if (!a.trim() || !b.trim()) throw new Error("Choose two nonempty transcripts.")
    console.error("Comparing with OpenAI · " + prefs.rewriteModel + (access === "mods" ? " via Desktop Mods" : " via local key"))
    console.log(await compareTranscripts(basename(first), a, basename(second), b, access, prefs))
    return 0
  }
  if (command === "export") {
    const reference = argv[1]
    if (!reference) throw new Error("export requires a run reference.")
    let format: "txt" | "json" = "txt", output = "", replace = false
    for (let index = 2; index < argv.length;) {
      if (argv[index] === "--format") { const value = take(argv, index, "--format"); if (value !== "txt" && value !== "json") throw new Error("--format must be txt or json."); format = value; continue }
      if (argv[index] === "--output") { output = take(argv, index, "--output"); continue }
      if (argv[index] === "--replace") { replace = true; argv.splice(index,1); continue }
      throw new Error(`Unknown option: ${argv[index]}`)
    }
    if (!output) throw new Error("export requires --output PATH.")
    console.log(library.exportRun(reference, format, output, replace)); return 0
  }
  throw new Error(`Unknown command: ${command}\n\n${HELP}`)
}
