import { configureForm } from "./form-control"
import { selection } from "./selection"
import { createInterface } from "node:readline"
import { searchKey } from "./search"
import { libraryCursor, matchesLibrary, WordCounter } from "./library-filters"
import { createReadStream, existsSync, readFileSync, renameSync, statSync, writeFileSync } from "node:fs"
import { basename, join, resolve } from "node:path"
import { createHash, randomUUID } from "node:crypto"
import { loadSettings, normalizeSettings, saveSettings } from "./config"
import { JobRunner } from "./job"
import { JobController, type Runner } from "./jobs"
import { MODELS, bridgeId, validateSettings } from "./models"
import { runProgress } from "./progress"
import { modsStatus, providerAccess } from "./mods"
import { diffWordsWithSpace } from "diff"
import { compareTranscripts } from "./providers"
import { inspectInput, type InputInfo } from "./media"
import { createRuns, nextAvailableRunName } from "./service"
import type { Library } from "./storage"
import type { RunRecord, Settings } from "./types"

type Args = Record<string, unknown>
type Event = { active: number, notice?:string, jobs: ReturnType<Workbench["jobs"]> }
const maxView = 4 * 1024 * 1024
const text = (value: unknown) => typeof value === "string" ? value : ""
function confirmed(args: Args) {
  if (args.confirmed !== true) throw new Error("Confirm the operation before proceeding.")
}
function settingsFor(args: Args) {
  if (!args.settings || typeof args.settings !== "object") throw new Error("Choose transcription settings first.")
  const input = args.settings as Settings
  const settings = normalizeSettings({ ...input })
  if (settings.provider !== input.provider || settings.model !== input.model)
    throw new Error("Select the matching provider and diarization model.")
  const errors = validateSettings(settings)
  if (errors.length) throw new Error(errors.join(" "))
  return settings
}
function transcript(file: string) {
  const stat = statSync(file)
  if (!stat.isFile() || stat.size > maxView) throw new Error("Choose a text file up to 4 MiB, or export the full result.")
  const content = readFileSync(file,"utf8")
  if (content.includes("\0")) throw new Error("Choose a plain-text transcript.")
  return {content, revision:createHash("sha256").update(content).digest("hex")}
}
function savedFile(run: Pick<RunRecord,"artifactDir">) {
  const file = join(run.artifactDir,"transcript.txt")
  return existsSync(file) ? file : file + ".completed"
}
// Cache counts only. Never cache transcript content, and let atomic replacements
// and external edits invalidate a record even when the length stays the same.
type WordCache = Map<string,{stamp:string,count:number}>
async function matchesFile(file: string, needle: string, words?: WordCounter, cache?: WordCache) {
  // Large TXT exports are still searchable. Keep enough context to match
  // across UTF-8 stream boundaries without reading the entire file into RAM.
  let tail = "", found = !needle
  try {
    const info = statSync(file)
    if (!info.isFile()) return false
    const stamp = [info.dev,info.ino,info.size,info.mtimeMs,info.ctimeMs].join("/")
    const prior = cache?.get(file)
    let counting = words
    if (words && prior?.stamp === stamp) {
      words.count = prior.count
      if (found) return true
      counting = undefined
    }
    for await (const block of createReadStream(file, {encoding:"utf8"})) {
      counting?.add(block)
      if (!found) {
        const value = tail + block
        found = searchKey(value).includes(needle)
        if (found && !counting) return true
        tail = value.slice(-2 * needle.length - 16)
      }
    }
    if (cache && counting) {
      if (cache.size >= 1024) cache.delete(cache.keys().next().value!)
      cache.set(file,{stamp,count:counting.count})
    }
    return found
  } catch { return false } // A file can disappear while the library is open.
}

const youtubeLink = /^https?:\/\/(?:[a-z0-9-]+\.)*(?:youtube\.com|youtu\.be|youtube-nocookie\.com)\//i
function summary(run: RunRecord) {
  const { id, name, sourceId, provider, model, status, updatedAt } = run
  return { id, name, sourceId, provider, model, status, updatedAt }
}

// The native tray owns the pipe. Jobs survive a closed GUI; losing the tray
// stops scheduling new uploads and waits for in-flight requests to checkpoint.
export class Workbench {
  private preview?: {input:string, info:InputInfo, token:string}
  private controller: JobController
  private changeQueued = false
  private notice?:string
  private baseline = new Map<string, number>()
  private jobKinds = new Map<string, "file" | "youtube">()
  private closing = false
  private readonly wordCache: WordCache = new Map()

  constructor(private library: Library, private emit: (event: Event) => void,
    factory: (notify: ConstructorParameters<typeof JobRunner>[1]) => Runner =
      notify => new JobRunner(library,notify,{handleSignals:false})) {
    this.controller = new JobController(factory, () => this.changed())
  }
  get active() { return this.controller.active.length }
  jobs() {
    return this.controller.active.map(entry => {
      const base = {id:entry.run.id,kind:this.jobKinds.get(entry.run.id),name:entry.run.name,
        message:entry.event.message,pausing:entry.pausing}
      if (!entry.runner) return {...base,fraction:0}
      const chunks = this.library.progressGroups(entry.run.id)
      const progress = runProgress(chunks,(Date.now()-entry.startedAt)/1000,this.baseline.get(entry.run.id))
      return {...base,...progress}
    })
  }
  private changed() {
    // Collapse a playlist's synchronous starts into one IPC snapshot.
    if (this.changeQueued) return
    this.changeQueued = true
    queueMicrotask(() => {
      this.changeQueued = false
      this.emit({ active:this.active, jobs:this.jobs(), notice:this.notice })
      this.notice = undefined
    })
  }
  private ensureIdle(run: RunRecord) {
    if (this.controller.isActive(run.id) || this.library.isOwned(run.id))
      throw new Error("This run is already active.")
  }
  private schedule(runs: RunRecord[], restart=false) {
    if (this.closing) throw new Error("Kol is closing.")
    for (const run of runs) this.ensureIdle(run)
    for (const run of runs) {
      this.jobKinds.set(run.id, this.library.requireSource(run.sourceId).kind === "local" ? "file" : "youtube")
      this.baseline.set(run.id,restart || run.status === "draft" ? 0 : this.library.progressGroups(run.id)
        .filter(c=>c.status === "completed").reduce((sum,c)=>sum+c.durationSeconds,0))
      const task = this.controller.start(run,restart)
      void task.catch(() => {
        // This also covers failures before JobRunner could take ownership.
        this.notice = "A file job could not finish. Check its details before resuming."
        this.changed()
      }).finally(()=>{
        if (this.controller.entries.get(run.id)?.settled !== task) return
        this.baseline.delete(run.id)
        this.jobKinds.delete(run.id)
        this.controller.entries.delete(run.id)
      })
    }
    return runs.map(summary)
  }
  private listing(args: Args) {
    const search = text(args.search).toLowerCase()
    const sourceId = text(args.sourceId)
    const sources = this.library.listSources()
    const runs = sourceId ? this.library.listRunsForSource(sourceId) : this.library.listRuns()
    const titles = new Map(sources.map(s=>[s.id,s.title]))
    const matching = runs.filter(run=>!search ||
      [run.name,run.model,run.provider,titles.get(run.sourceId)].some(value=>value?.toLowerCase().includes(search)))
    const start = Math.max(0,Number(args.offset) || 0)
    return {
      jobs:this.jobs(), count:matching.length, runs:matching.slice(start,start+50).map(summary),
      sources:sources.map(({id,title,kind})=>({id,title,kind})),
    }
  }
  async dispatch(action: string, args: Args) {
    if (this.closing) throw new Error("Kol is closing.")
    const id = text(args.id)
    const name = text(args.name).trim()
    const kind = args.kind === "file" || args.kind === "youtube" ? args.kind : undefined
    switch (action) {
      case "forms": return configureForm(args)
      case "selection": {
        if (args.source === "shared")
          return (await import("./transcript-library")).libraryAction({...args,action:"selection"},true)
        const run = this.library.requireRun(id)
        const local = this.library.requireSource(run.sourceId).kind === "local"
        if (args.source !== (local ? "file" : "youtube")) throw Error("Check the selected source.")
        const file = savedFile(run)
        if (run.status !== "completed" || !existsSync(file)) throw Error("No saved transcript is available for this run.")
        if (statSync(file).size > 64*1024*1024) throw Error("Use files export for very large results.")
        const content = readFileSync(file,"utf8")
        return selection(content,createHash("sha256").update(content).digest("hex"),args)
      }
      case "libraryFiles": {
        if (args.kind !== "file" && args.kind !== "youtube") throw new Error("Choose Files or YouTube.")
        const needle = searchKey(text(args.search).trim())
        let skip = Math.max(0, Math.floor(Number(args.offset) || 0))
        const local = args.kind === "file" ? 1 : 0
        const feed = args.feed === true
        const filters = args.filters && typeof args.filters === "object" ? args.filters as Args : {}
        const {wordsMin,wordsMax,bytesMin,bytesMax,hasAudio,...metadataFilters} = filters
        const cursor = libraryCursor(args)
        const since = cursor ? new Date(cursor.started).toISOString() : ""
        const rows = this.library.db.query(`
          SELECT r.id, r.status, substr(s.title,1,200) || ' · ' || substr(r.name,1,100) AS title,
                 cast(round((julianday(r.created_at)-2440587.5)*86400000) AS integer) AS started,
                 r.artifact_dir AS artifactDir, s.title || ' ' || r.name || ' ' || r.model || ' ' || r.provider AS metadata,
                 s.locator, r.provider, r.model,
                 (SELECT max(start_seconds+duration_seconds) FROM chunks c WHERE c.run_id=r.id) AS seconds
          FROM runs r JOIN sources s ON s.id=r.source_id
          WHERE (s.kind = 'local') = ?
            AND (?='' OR r.created_at < ? OR (r.created_at = ? AND r.id > ?))
          ORDER BY r.created_at DESC,r.id LIMIT 100 OFFSET ?`)
        const out = []
        const chunks = this.library.db.query<{text:string},[string]>(
          "SELECT text FROM chunks WHERE run_id=? AND text IS NOT NULL ORDER BY position")
        type Candidate = {id:string, status:string, artifactDir:string, metadata:string, title:string, started:number,
          locator:string, model:string, provider:string, seconds:number|null}
        for (let start=0; ; start+=100) {
          const batch = rows.all(local,since,since,since,cursor?.id ?? "",start) as Candidate[]
          for (const {metadata,artifactDir,locator,model,provider,seconds,...row} of batch) {
            if (feed && !matchesLibrary({...row,model,provider,seconds},metadataFilters)) continue
            const counter = new WordCounter()
            const find = needle && !searchKey(metadata).includes(needle) ? needle : ""
            if (feed || find) {
              const file = savedFile({artifactDir})
              if (row.status === "completed" && existsSync(file)) {
                const match = await matchesFile(file,find,feed ? counter : undefined,this.wordCache)
                if (find && !match) continue
              } else {
                let found = !find
                for (const part of chunks.iterate(row.id)) {
                  if (feed) counter.add(part.text + " ")
                  if (!found) found = searchKey(part.text).includes(find)
                }
                if (!found) continue
              }
            }
            if (feed) {
              let bytes: number | undefined
              for (const path of [local ? locator : "",join(artifactDir,"prepared","source.mp3")]) {
                if (!path) continue
                try {
                  const stat = statSync(path)
                  if (stat.isFile()) { bytes = stat.size; break }
                } catch { /* External media may have moved. */ }
              }
              Object.assign(row, {provider,model,seconds,bytes,hasAudio:!!bytes,words:counter.count})
              if (!matchesLibrary(row,{wordsMin,wordsMax,bytesMin,bytesMax,hasAudio})) continue
            }
            if (skip > 0) { skip--; continue }
            out.push(row)
            if (out.length === 50) return out
          }
          if (batch.length < 100) return out
        }
      }
      case "library": return (await import("./transcript-library")).libraryAction(args,true)
      case "shutdown": await this.close(); return true
      case "init": return { settings:loadSettings(kind), models:MODELS,
        ...(args.detailOnly ? { jobs:this.jobs() } : this.listing(args)) }
      case "list": return this.listing(args)
      case "completed": {
        const sources = new Map(this.library.listSources().filter(source =>
          source.kind === "local" ? args.files !== false : args.youtube !== false).map(source => [source.id,source]))
        return this.library.listRuns().filter(r => r.status === "completed" && sources.has(r.sourceId)).map(r=>{
          const source=sources.get(r.sourceId)!
          return {...summary(r),sourceTitle:source.title,locator:source.locator}
        })
      }
      case "settings": {
        const settings = settingsFor(args)
        saveSettings(settings, kind)
        return settings
      }
      case "preview": {
        const input = text(args.input).trim()
        if (!youtubeLink.test(input)) throw new Error("Choose a YouTube video or playlist URL.")
        const info = await inspectInput(input)
        const token = crypto.randomUUID()
        this.preview = {input,info,token}
        const count = info.playlistSize ?? 1
        const positions = new Set(info.entries?.map(e => e.position))
        const skipped = info.entries ? Array.from({length:count},(_,i)=>i).filter(i=>!positions.has(i)).map(i=>i+1) : []
        return {token,count,skipped,title:info.title.slice(0,120)}
      }
      case "create": {
        const input = text(args.input).trim()
        if (!input) throw new Error("Choose audio, video or a YouTube URL.")
        if ((kind === "file" && /^[a-z]+:\/\//i.test(input)) ||
            (kind === "youtube" && !youtubeLink.test(input)))
          throw new Error("Check the source. Choose a local file or a YouTube link in its own form.")
        if (kind === "youtube" && !args.token) throw new Error("Preview the link again.")
        if (args.start) confirmed(args)
        const settings = settingsFor(args)
        if (settings.provider === "youtube-transcript" && !/^https?:\/\//i.test(input))
          throw new Error("Subtitle extraction requires a YouTube URL.")
        let inspected: InputInfo | undefined
        if (args.token) {
          const preview=this.preview
          if (!preview || preview.input!==input || preview.token!==args.token) throw new Error("Preview the link again.")
          inspected=preview.info
          if (inspected.entries) {
            const first=Number(args.first), last=Number(args.last)
            if (!Number.isInteger(first) || !Number.isInteger(last) || first<1 || last<first || last>(inspected.playlistSize ?? inspected.entries.length))
              throw new Error("Choose a valid playlist range.")
            const entries=inspected.entries.filter(e=>e.position>=first-1 && e.position<last)
            if (!entries.length) throw new Error("No available videos in this range. Choose another range.")
            inspected={...inspected,entries}
          }
        }
        const runs = await createRuns(this.library,input,name,settings,{uniqueName:true,inspected,kind})
        return args.start ? this.schedule(runs) : runs.map(summary)
      }
      case "pause":
        this.controller.pause(id)
        this.changed()
        return true
      case "pauseAll":
        this.controller.pauseAll()
        this.changed()
        return true
      case "providers": {
        const status = await modsStatus()
        for (const [id, account] of Object.entries(status.providers)) {
          if (!bridgeId(id) || !["openai","groq","custom"].includes(account.kind)) delete status.providers[id]
        }
        if (status.defaults.transcribe && !status.providers[status.defaults.transcribe.provider])
          delete status.defaults.transcribe
        return status
      }
      case "compare": {
        confirmed(args)
        const file = (ref: string, path: string) => {
          if (!ref && path && /\.txt$/i.test(path)) return resolve(path)
          const run = this.library.requireRun(ref)
          if (run.status !== "completed") throw new Error("Only completed runs can be compared.")
          return savedFile(run)
        }
        const a = file(text(args.left),text(args.firstPath))
        const b = file(text(args.right),text(args.secondPath))
        if (a === b) throw new Error("Choose two different transcripts.")
        if (args.local === true) {
          const changes = diffWordsWithSpace(transcript(a).content, transcript(b).content, {timeout:1500, maxEditLength:4000})
          if (!changes) throw new Error("Too many differences. Compare smaller excerpts.")
          return changes.map(c => c.added ? "{+" + c.value + "+}" : c.removed ? "[-" + c.value + "-]" : c.value).join("")
        }
        return compareTranscripts(basename(a),transcript(a).content,basename(b),transcript(b).content,providerAccess(args.access),{effort:String(args.effort??"auto"),rewriteModel:String(args.rewriteModel??"gpt-6-luna"),serviceTier:String(args.serviceTier??"default")})
      }
    }
    if (!id) throw new Error("Choose a run.")
    const run = this.library.requireRun(id)
    switch (action) {
      case "detail": {
        const source = this.library.requireSource(run.sourceId)
        const chunks = this.library.progressGroups(id)
        const progress = runProgress(chunks,0)
        const file = savedFile(run)
        const readable = run.status === "completed" && existsSync(file)
        const tooLarge = readable && statSync(file).size > maxView
        return { run, source, progress, tooLarge, locked:this.library.isOwned(id),
          ...(readable && !tooLarge ? transcript(file) : {}) }
      }
      case "start":
      case "restart":
        confirmed(args)
        if (this.library.requireSource(run.sourceId).kind === "local" ? args.files === false : args.youtube === false)
          throw new Error("Enable this source in Features first.")
        if (args.allowCleanup === false && run.settings.cleanup)
          throw new Error("This job requires cleanup. Enable it in Features or create a new job without cleanup.")
        return this.schedule([run],action === "restart")
      case "duplicate": {
        const desired = name || run.name + " copy"
        const unique = nextAvailableRunName(desired, this.library.listRuns(run.sourceId).map(r=>r.name))
        return summary(this.library.duplicateRun(id,unique))
      }
      case "export":
        confirmed(args)
        if (!["txt","json"].includes(text(args.format))) throw new Error("Unknown format.")
        return this.library.exportRun(id,args.format === "json" ? "json" : "txt",text(args.output),args.replace === true)
      case "rename":
      case "edit": {
        this.ensureIdle(run)
        const release = this.library.claim(run.id)
        try {
          if (action === "rename") return summary(this.library.updateRun(run.id, {name}))
          const file = savedFile(this.library.writableRun(id))
          if (run.status !== "completed" || !text(args.content).trim()) throw new Error("Only completed transcripts can be edited.")
          if (transcript(file).revision !== args.revision) throw new Error("This transcript changed elsewhere. Copy your changes, then reload.")
          // Same behavior as the terminal editor: TXT is editable; JSON stays verbatim.
          const tmp = file + ".tmp-" + randomUUID()
          writeFileSync(tmp,text(args.content),{mode:0o600,flag:"wx"})
          renameSync(tmp,file)
          return true
        } finally { release() }
      }
      case "delete":
        confirmed(args)
        this.ensureIdle(run)
        this.library.deleteRun(run.id)
        return true
      default: throw new Error("Unknown workbench operation.")
    }
  }
  async close() {
    this.closing = true
    await this.controller.shutdown()
  }
}

export async function serveWorkbench(library: Library) {
  let connected = true
  const send = (packet: Record<string,unknown>) => {
    if (!connected) return
    const json = JSON.stringify(packet)
    process.stdout.write((Buffer.byteLength(json) > 15 * 1024 * 1024
      ? JSON.stringify({id:packet.id,ok:false,error:"Result too large. Export it instead."}) : json) + "\n")
  }
  process.stdout.on("error", () => { connected = false; process.stdin.destroy() })
  const workbench = new Workbench(library,data=>send({event:"workbench", data}))
  const tasks = new Set<Promise<void>>()
  const lines = createInterface({input:process.stdin,terminal:false})
  for await (const line of lines) {
    if (line.length > 2 * 1024 * 1024) break
    const {id,action,params} = JSON.parse(line)
    if (!Number.isSafeInteger(id) || typeof action !== "string" || !params || typeof params !== "object") break
    const task = workbench.dispatch(action,params).then(data=>send({id,ok:true,data}))
      .catch((reason:unknown)=>send({id,ok:false,error:reason instanceof Error ? reason.message : "This operation failed."}))
    tasks.add(task)
    void task.finally(()=>tasks.delete(task))
  }
  connected = false
  await workbench.close()
  await Promise.allSettled(tasks)
}
