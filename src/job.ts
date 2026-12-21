import { lstatSync, mkdirSync, rmSync } from "node:fs"
import { join } from "node:path"
import { mergeOverlap } from "../sdk/index"
import { chunkPath, createChunks, downloadYoutubeSubtitles, prepareAudio } from "./media"
import { cleanupTranscript, transcribeChunk } from "./providers"
import { validateSettings } from "./models"
import { Library } from "./storage"
import type { ChunkRecord, RunRecord, Segment, TranscriptDocument } from "./types"

export interface JobEvent {
  type: "status" | "chunk" | "retry" | "done" | "error"
  message: string
  completed?: number
  total?: number
}

// The viewer uses timed segments when available, so trim their shared prefix
// too. Keep the provider's timestamps and speaker tags on surviving text.
function appendSegments(out: Segment[], segments: Segment[], start: number, previous: string, overlap: number) {
  const lines = segments.map(segment => String(segment.text || "").trim())
  let skip = 0
  if (overlap && lines.length) {
    const joined = lines.join("\n")
    skip = joined.length - mergeOverlap(previous, joined, overlap, 1).length
  }
  for (const [i, segment] of segments.entries()) {
    const line = lines[i]!
    const text = line.slice(skip).trim()
    skip = Math.max(0, skip - line.length - 1)
    if (!text) continue
    out.push({
      start: segment.start !== null && Number.isFinite(segment.start) ? start + segment.start : null,
      end: segment.end !== null && Number.isFinite(segment.end) ? start + segment.end : null,
      speaker: segment.speaker == null ? null : String(segment.speaker),
      text,
    })
  }
}

function assembleTranscript(chunks: ChunkRecord[], hasOverlap: boolean) {
  const segments: Segment[] = []
  const usage: Record<string, number> = {}
  const paragraphs: string[] = []
  for (const [index, chunk] of chunks.entries()) {
    const previous = chunks[index - 1]
    const overlap = previous && hasOverlap
      ? Math.max(0, previous.startSeconds + previous.durationSeconds - chunk.startSeconds) : 0
    const original = chunk.text?.trim() || ""
    const fresh = mergeOverlap(previous?.text || "", original, overlap, 1)
    let raw: {segments?: Segment[], usage?: Record<string, unknown>} = {}
    try { raw = JSON.parse(chunk.responseJson || "{}") } catch {}
    for (const [key, value] of Object.entries(raw.usage || {}))
      if (typeof value === "number") usage[key] = (usage[key] || 0) + value
    if (!fresh) continue
    paragraphs.push(fresh)
    appendSegments(segments, raw.segments || [], chunk.startSeconds, previous?.text || "", fresh === original ? 0 : overlap)
  }
  if (!paragraphs.length) throw new Error("No speech was detected. Check the recording before restarting with another model.")
  return {text: paragraphs.join("\n\n"), segments, usage}
}

export class JobRunner {
  private pauseRequested = false
  private forceRequested = false
  private pause = new AbortController()
  constructor(private library: Library, private notify: (event: JobEvent) => void = () => {}, private options: { handleSignals?: boolean } = {}) {}

  requestPause(force = false): void {
    this.pauseRequested = true
    this.pause.abort()
    this.forceRequested ||= force
  }

  restart(reference: string): Promise<RunRecord> {
    return this.execute(reference, true)
  }

  run(reference: string): Promise<RunRecord> {
    return this.execute(reference, false)
  }

  private async execute(reference: string, restart: boolean): Promise<RunRecord> {
    const run = this.library.requireRun(reference)
    const release = this.library.claim(run.id)
    try {
      if (!restart && run.status === "completed") return run
      const errors = validateSettings(run.settings)
      if (errors.length) throw new Error(errors.join(" "))
      const writable = this.library.writableRun(run.id)
      if (restart) this.reset(writable)
      return await this.processRun(run.id)
    } finally { release() }
  }

  private reset(run: RunRecord) {
    this.library.db.run("DELETE FROM chunks WHERE run_id = ?", [run.id])
    // Explicit restarts must read the new input. Never take a partial chunk
    // or a normalized copy from an earlier attempt as the current source.
    for (const name of ["prepared", "chunks"]) rmSync(join(run.artifactDir, name), {recursive:true,force:true})
    this.library.updateRun(run.id, { status: "draft", error: null, completedAt: null })
  }

  private async prepare(run: RunRecord) {
    const source = this.library.requireSource(run.sourceId)
    const dir = join(run.artifactDir, "chunks")
    const cache = join(run.artifactDir, "prepared")
    let chunks = this.library.listChunks(run.id)
    if (!chunks.length) {
      try {
        const audio = await prepareAudio(source.locator, source.kind, cache, this.pause.signal)
        if (this.pauseRequested) return []
        const plan = await createChunks(audio, dir, run.settings, this.pause.signal)
        if (!plan.length) throw new Error("No readable audio chunks.")
        this.library.setChunks(run.id, plan)
        chunks = this.library.listChunks(run.id)
      } finally {
        if (!run.settings.keepAudio) rmSync(cache,{recursive:true,force:true})
        // Incomplete preparations have no commit point. Never reuse or
        // leave half a file behind when the next attempt can start cleanly.
        if (!chunks.length) rmSync(dir,{recursive:true,force:true})
      }
    }
    // Verify every pending chunk before dispatching even the first request.
    // Mixing a new source with already billed chunks would corrupt the run.
    for (const chunk of chunks) {
      if (chunk.status === "completed") continue
      const expected = chunkPath(dir, chunk.position)
      const file = chunk.path === expected ? lstatSync(expected,{throwIfNoEntry:false}) : undefined
      if (!file?.isFile() || file.nlink !== 1 || !file.size || file.size > run.settings.maxUploadMb * 1024 * 1024)
        throw new Error(`Chunk ${chunk.position + 1} is missing or invalid. Restore the chunk or restart with the original media.`)
    }
    return chunks
  }

  private async processRun(reference: string): Promise<RunRecord> {
    let run = this.library.requireRun(reference)
    const source = this.library.requireSource(run.sourceId)
    this.pauseRequested = false
    this.pause = new AbortController()
    this.forceRequested = false
    const signal = () => this.requestPause()
    const forceSignal = () => this.requestPause(true)
    if (this.options.handleSignals !== false) { process.once("SIGINT", signal); process.once("SIGTERM", forceSignal) }
    try {
      run = this.library.updateRun(run.id, { status: "preparing", error: null })
      this.notify({ type: "status", message: `Preparing ${source.title}` })
      if (run.provider === "youtube-transcript") return await this.runSubtitles(run)
      const chunks = await this.prepare(run)
      if (this.pauseRequested) return this.library.updateRun(run.id, { status: "paused" })
      run = this.library.updateRun(run.id, { status: "transcribing" })
      const pending = chunks.filter((chunk) => chunk.status !== "completed")
      let completedCount = chunks.length - pending.length
      const concurrency = run.settings.continuityChars > 0 ? 1 : Math.max(1, run.settings.chunkConcurrency)
      let next = 0, stopScheduling = false
      const worker = async () => {
        while (next < pending.length && !this.pauseRequested && !stopScheduling) {
          const chunk = pending[next++]!
          this.library.updateChunk(chunk.id, { status: "active", attempts: chunk.attempts + 1, error: null })
          let continuity = ""
          if (run.settings.continuityChars > 0) {
            for (let i=chunk.position-1; i>=0 && !continuity; i--)
              continuity = chunks[i]?.text?.slice(-run.settings.continuityChars) || ""
          }
          this.notify({ type: "chunk", message: `Transcribing chunk ${chunk.position + 1}/${chunks.length}`, completed: completedCount, total: chunks.length })
          try {
            const result = await transcribeChunk(chunk.path, run.settings, continuity, (message) => this.notify({ type: "retry", message }), this.pause.signal)
            this.library.updateChunk(chunk.id, { status: "completed", text: result.text, responseJson: JSON.stringify({segments:result.segments,usage:result.usage}), error: null })
            chunk.text = result.text
            completedCount++
          } catch (error) {
            const message = (error as Error).message
            this.library.updateChunk(chunk.id, { status: "failed", error: message })
            stopScheduling = true
            throw error
          }
        }
      }
      const outcomes = await Promise.allSettled(Array.from({ length: Math.min(concurrency, pending.length || 1) }, () => worker()))
      const failure = outcomes.find((outcome): outcome is PromiseRejectedResult => outcome.status === "rejected")
      if (failure && !this.pauseRequested) throw failure.reason
      if (this.pauseRequested) {
        const warning = failure ? (failure.reason as Error).message : this.forceRequested ? "Interrupted" : null
        run = this.library.updateRun(run.id, { status: "paused", error: warning })
        this.notify({ type: "status", message: warning || "Paused; completed chunks were saved." })
        return run
      }
      const completed = this.library.listChunks(run.id)
      if (completed.some((chunk) => chunk.status !== "completed")) throw new Error("Not all chunks completed.")
      const {text, segments, usage} = assembleTranscript(completed, run.settings.chunkOverlapSeconds > 0)
      const document: TranscriptDocument = { schemaVersion: 1, runId: run.id, source: { id: source.id, kind: source.kind, locator: source.locator, title: source.title }, provider: run.provider, model: run.model, language: run.settings.language, text, segments, usage, createdAt: new Date().toISOString() }
      this.library.writeTranscript(run, document)
      if (!run.settings.keepChunks) rmSync(join(run.artifactDir, "chunks"), { recursive: true, force: true })
      run = this.library.updateRun(run.id, { status: "completed", completedAt: new Date().toISOString() })
      this.notify({ type: "done", message: `Transcript written to ${join(run.artifactDir, "transcript.txt")}`, completed: chunks.length, total: chunks.length })
      return run
    } catch (error) {
      if (this.pauseRequested && run.status === "preparing" && run.provider !== "youtube-transcript")
        return this.library.updateRun(run.id,{status:"paused",error:null})
      const message = (error as Error).message
      run = this.library.updateRun(run.id, { status: this.pauseRequested ? "paused" : "failed", error: message })
      this.notify({ type: "error", message })
      throw error
    } finally {
      process.off("SIGINT", signal)
      process.off("SIGTERM", forceSignal)
    }
  }

  private async runSubtitles(run: RunRecord): Promise<RunRecord> {
    const source = this.library.requireSource(run.sourceId)
    if (source.kind === "local" || source.kind === "playlist") throw new Error("YouTube subtitle mode requires a video URL.")
    mkdirSync(run.artifactDir, { recursive: true, mode: 0o700 })
    let text: string
    try { text = await downloadYoutubeSubtitles(source.locator,join(run.artifactDir,"subtitles"),this.pause.signal) }
    catch (error) {
      if (this.pauseRequested) return this.library.updateRun(run.id,{status:"paused",error:null})
      throw error
    }
    if (this.pauseRequested) return this.library.updateRun(run.id, { status: "paused" })
    if (run.settings.cleanup) text = await cleanupTranscript(text, run.settings.prompt, run.settings.access,run.settings)
    // A cleanup already accepted by the provider must be checkpointed even
    // if the user pressed Pause during the request.
    const document: TranscriptDocument = { schemaVersion: 1, runId: run.id, source: { id: source.id, kind: source.kind, locator: source.locator, title: source.title }, provider: "youtube-transcript", model: run.settings.cleanup ? (run.settings.rewriteModel || "gpt-6-luna") : "youtube", language: run.settings.language, text, segments: [], usage: {}, createdAt: new Date().toISOString() }
    this.library.writeTranscript(run, document)
    const completed = this.library.updateRun(run.id, { status: "completed", completedAt: new Date().toISOString() })
    this.notify({ type: "done", message: `Transcript written to ${join(run.artifactDir, "transcript.txt")}` })
    return completed
  }
}
