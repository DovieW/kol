import type { JobEvent, JobRunner } from "./job"
import type { RunRecord } from "./types"

export type Runner = Pick<JobRunner, "run" | "restart" | "requestPause">
export interface JobEntry {
  run: RunRecord
  event: JobEvent
  startedAt: number
  endedAt?: number
  busy: boolean
  pausing: boolean
  runner?: Runner
  settled: Promise<RunRecord>
}

/** Owns job lifetime independently of the screen or selected library item. */
export class JobController {
  readonly entries = new Map<string, JobEntry>()
  closing = false
  private running = 0
  private readonly queued = new Map<string, {begin:()=>void, skip:()=>void}>()
  constructor(private factory: (notify: (event: JobEvent) => void) => Runner, private changed: () => void = () => {}, private readonly concurrency = 2) {}
  isActive(id: string): boolean { return this.entries.get(id)?.busy === true }
  get active(): JobEntry[] { return [...this.entries.values()].filter((entry) => entry.busy) }
  start(run: RunRecord, restart = false, mode: "queued" | "interactive" = "queued"): Promise<RunRecord> {
    if (this.closing) return Promise.reject(new Error("The app is shutting down."))
    if (this.isActive(run.id)) return Promise.reject(new Error("This run is already active."))
    const work = Promise.withResolvers<RunRecord>()
    const entry: JobEntry = { run: structuredClone(run), event: { type: "status", message: "Queued" }, startedAt: Date.now(), busy: true, pausing: false, settled: work.promise }
    this.entries.set(run.id, entry)
    let started = false
    const begin = () => {
      started = true
      this.running++
      entry.startedAt = Date.now()
      entry.event = { type:"status", message:"Starting…" }
      try {
        entry.runner = this.factory(event => {
          if (entry.busy) { entry.event = event; this.changed() }
        })
        work.resolve(restart ? entry.runner.restart(run.id) : entry.runner.run(run.id))
      } catch (error) { work.reject(error) }
    }
    const skip = () => {
      entry.event = { type:"status", message:"Removed from queue" }
      work.resolve(entry.run)
    }
    entry.settled = work.promise.then((result) => {
      entry.run = result
      return result
    }).catch((reason) => {
      entry.run = { ...entry.run, status: entry.pausing ? "paused" : "failed", error: String(reason instanceof Error ? reason.message : reason) }
      entry.event = { type: "error", message: entry.run.error! }
      throw reason
    }).finally(() => {
      entry.busy = false
      entry.endedAt = Date.now()
      if (started) this.running--
      this.next()
      this.changed()
    })
    if (mode === "interactive") begin()
    else {
      this.queued.set(run.id,{begin,skip})
      this.next()
    }
    this.changed()
    return entry.settled
  }
  private next() {
    while (!this.closing && this.running < this.concurrency && this.queued.size) {
      const [id,job] = this.queued.entries().next().value!
      this.queued.delete(id)
      job.begin()
    }
  }
  pause(id: string): void {
    const entry = this.entries.get(id)
    if (!entry?.busy || entry.pausing) return
    const waiting = this.queued.get(id)
    if (waiting) {
      this.queued.delete(id)
      waiting.skip()
      this.changed()
      return
    }
    entry.pausing = true
    entry.event = { ...entry.event, message: "Pausing after current work finishes…" }
    entry.runner?.requestPause()
    this.changed()
  }
  pauseAll(): void { for (const entry of this.active) this.pause(entry.run.id) }
  async shutdown(): Promise<void> {
    this.closing = true
    this.pauseAll()
    await Promise.allSettled(this.active.map((entry) => entry.settled))
  }
}
