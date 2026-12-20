import { basename } from "node:path"
import { loadSettings, saveSettings, type FormKind } from "./config"
import { JobRunner, type JobEvent } from "./job"
import { inspectInput, type InputInfo } from "./media"
import { Library } from "./storage"
import type { RunRecord, Settings } from "./types"

export function nextAvailableRunName(desired: string, existing: string[]): string {
  const names = new Set(existing)
  if (!names.has(desired)) return desired
  for (let suffix = 2; ; suffix++) {
    const candidate = `${desired} (${suffix})`
    if (!names.has(candidate)) return candidate
  }
}

export async function createRuns(library: Library, input: string, name: string | undefined, settings: Settings,
  {uniqueName=false, inspected, kind}: {uniqueName?: boolean, inspected?: InputInfo, kind?: FormKind} = {}): Promise<RunRecord[]> {
  const info = inspected ?? await inspectInput(input)
  if (kind && (info.kind === "local") !== (kind === "file"))
    throw new Error("Check the selected source type.")
  saveSettings(settings, kind)
  if (info.kind !== "playlist") {
    const source = library.sourceFor(info.kind, info.locator, info.title, info.fingerprint)
    let suggested = name || `${source.title.replace(/\.[^.]+$/, "")} — ${settings.model || settings.provider}`
    if (uniqueName) suggested = nextAvailableRunName(suggested, library.listRunsForSource(source.id).map((run) => run.name))
    return [library.createRun(source, suggested, settings)]
  }
  if (!info.entries || !info.playlistId) throw new Error("The playlist was unavailable.")
  const playlistSource = library.sourceFor("playlist", input, info.title, info.playlistId)
  const sources = info.entries.map((entry) => library.sourceFor("youtube", entry.locator, entry.title, entry.videoId))
  library.createPlaylist(playlistSource, info.title, sources)
  return sources.map((source, index) => {
    let desired = `${name ? `${name} — ` : ""}${String(index + 1).padStart(3, "0")} — ${source.title}`
    if (uniqueName) desired = nextAvailableRunName(desired, library.listRunsForSource(source.id).map((run) => run.name))
    return library.createRun(source, desired, settings)
  })
}

export async function createAndRun(library: Library, input: string, name: string | undefined, settings = loadSettings(), notify?: (event: JobEvent) => void): Promise<RunRecord[]> {
  const runs = await createRuns(library, input, name, settings)
  const runner = new JobRunner(library, notify)
  const results: RunRecord[] = []
  for (const run of runs) {
    const result = await runner.run(run.id)
    results.push(result)
    if (result.status !== "completed") break
  }
  return results
}

export function suggestedRunName(input: string, settings: Settings): string {
  return `${basename(input).replace(/\.[^.]+$/, "")} — ${settings.model}`
}
