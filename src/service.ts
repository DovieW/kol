import { basename } from "node:path"
import { loadSettings, saveSettings, type FormKind } from "./config"
import { JobRunner, type JobEvent } from "./job"
import { inspectInput, type InputInfo } from "./media"
import { Library } from "./storage"
import { validateSettings } from "./models"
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
  {uniqueName=false, inspected, kind, remember=true}: {uniqueName?: boolean, inspected?: InputInfo, kind?: FormKind, remember?: boolean} = {}): Promise<RunRecord[]> {
  const errors = validateSettings(settings)
  if (errors.length) throw new Error(errors.join(" "))
  const info = inspected ?? await inspectInput(input)
  if (kind && (info.kind === "local") !== (kind === "file"))
    throw new Error("Check the selected source type.")
  if (info.kind === "local" && settings.provider === "youtube-transcript")
    throw new Error("Subtitle extraction requires a YouTube URL.")
  if (info.kind !== "playlist") {
    const source = library.sourceFor(info.kind, info.locator, info.title, info.fingerprint)
    let suggested = name || `${source.title.replace(/\.[^.]+$/, "")} — ${settings.model || settings.provider}`
    if (uniqueName) suggested = nextAvailableRunName(suggested, library.listRunsForSource(source.id).map((run) => run.name))
    const run = library.createRun(source, suggested, settings)
    if (remember) saveSettings(settings, kind)
    return [run]
  }
  if (!info.entries?.length || !info.playlistId) throw new Error("The playlist was unavailable.")
  const entries = info.entries
  // Resolve every name before publishing a playlist or any of its drafts.
  const runs = library.db.transaction(() => {
    // sourceFor also writes a manifest. Preflight using read-only lookups so
    // a name conflict cannot leave orphaned folders after the SQL rollback.
    const existing = library.db.query<{name: string}, [string]>(
      "SELECT r.name FROM runs r JOIN sources s ON s.id=r.source_id WHERE s.kind='youtube' AND s.locator=?"
    )
    const names = entries.map(entry => {
      const number = String(entry.position + 1).padStart(3, "0")
      const desired = ((name ? name + " — " : "") + number + " — " + entry.title).trim()
      const used = existing.all(entry.locator).map(row => row.name)
      if (!uniqueName && used.includes(desired))
        throw new Error("A run named " + desired + " already exists. Choose a different batch name.")
      return uniqueName ? nextAvailableRunName(desired, used) : desired
    })
    const playlist = library.sourceFor("playlist", input, info.title, info.playlistId)
    const batch = entries.map(entry => ({
      position: entry.position,
      source: library.sourceFor("youtube", entry.locator, entry.title, entry.videoId),
    }))
    library.createPlaylist(playlist, info.title, batch)
    return batch.map((item, i) => library.createRun(item.source, names[i]!, settings))
  }).immediate()
  if (remember) saveSettings(settings, kind)
  return runs
}

export async function createAndRun(library: Library, input: string, name: string | undefined, settings = loadSettings(), notify?: (event: JobEvent) => void): Promise<RunRecord[]> {
  const runs = await createRuns(library, input, name, settings, {remember:false})
  const runner = new JobRunner(library, notify)
  const results: RunRecord[] = []
  for (const run of runs) {
    const result = await runner.run(run.id)
    results.push(result)
    if (result.status !== "completed") break
  }
  if (results.every(run => run.status === "completed")) saveSettings(settings)
  return results
}

export function suggestedRunName(input: string, settings: Settings): string {
  return `${basename(input).replace(/\.[^.]+$/, "")} — ${settings.model}`
}
