import { Database } from "bun:sqlite"
import { createHash, randomUUID } from "node:crypto"
import { constants, lstatSync, mkdtempSync, chmodSync, copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, statSync, writeFileSync } from "node:fs"
import { basename, dirname, join, resolve } from "node:path"
import { normalizeSettings, stateRoot } from "./config"
import { expandUserPath } from "./paths"
import type { ChunkRecord, RunRecord, RunStatus, Settings, SourceKind, SourceRecord, TranscriptDocument } from "./types"

function now(): string { return new Date().toISOString() }
function id(prefix: string): string { return `${prefix}_${randomUUID()}` }
function legacyId(prefix: string, value: string): string { return `${prefix}_${createHash("sha256").update(value).digest("hex").slice(0, 24)}` }

export function atomicJson(path: string, value: unknown): void {
  mkdirSync(dirname(path), { recursive: true, mode: 0o700 })
  const temporary = `${path}.tmp-${randomUUID()}`
  writeFileSync(temporary, JSON.stringify(value, null, 2) + "\n", { mode: 0o600, flag: "wx" })
  chmodSync(temporary, 0o600)
  renameSync(temporary, path)
}

export class Library {
  readonly root: string
  readonly db: Database

  constructor(root = stateRoot()) {
    this.root = resolve(root)
    mkdirSync(this.root, { recursive: true, mode: 0o700 })
    const folder = lstatSync(this.root)
    if (!folder.isDirectory() || process.platform !== "win32" && (folder.mode & 0o077))
      throw new Error("The library needs a private directory (mode 700) that is not a link. Check TRANSCRIBE_STATE_DIR.")
    const databasePath = join(this.root, "library.sqlite3")
    for (const suffix of ["","-shm","-wal","-journal"]) {
      const file = lstatSync(databasePath + suffix, {throwIfNoEntry:false})
      if (file && (!file.isFile() || file.nlink !== 1)) throw new Error("The library database must not be a link.")
    }
    this.db = new Database(databasePath, { create: true })
    if ((statSync(databasePath).mode & 0o777) !== 0o600) chmodSync(databasePath, 0o600)
    this.db.run("PRAGMA busy_timeout = 5000")
    this.db.run("PRAGMA journal_mode = WAL")
    this.db.run("PRAGMA foreign_keys = ON")
    this.migrateSchema()
    this.db.run("CREATE TABLE IF NOT EXISTS legacy_imports(id TEXT PRIMARY KEY)")
    this.db.run("CREATE TABLE IF NOT EXISTS run_owners(run_id TEXT PRIMARY KEY REFERENCES runs(id) ON DELETE CASCADE, pid INTEGER NOT NULL, token TEXT NOT NULL)")
    this.restoreInterrupted()
  }

  close(): void { this.db.close() }

  private artifactPath(sourceId: string, runId?: string): string {
    if (!/^src_[a-f0-9-]+$/.test(sourceId) || (runId !== undefined && !/^run_[a-f0-9-]+$/.test(runId)))
      throw new Error("Invalid run identifiers.")
    const parts = ["sources",sourceId]
    if (runId) parts.push("runs",runId)
    let folder = this.root
    for (const part of parts) {
      folder = join(folder,part)
      const entry = lstatSync(folder, {throwIfNoEntry:false})
      if (entry && !entry.isDirectory()) throw new Error("Library folders must be directories, not links.")
    }
    return folder
  }

  private restoreInterrupted(): void {
    const stale = this.db.query("SELECT id FROM runs WHERE status IN ('preparing','transcribing','pausing')").all() as {id:string}[]
    if (!stale.length) return
    this.db.transaction(() => {
      for (const {id} of stale) {
        if (this.isOwned(id)) continue
        // No scheduled retry: an upload may have completed remotely after
        // this process exited. Retain the exact last committed checkpoints.
        const message = "Interrupted. Review before resuming; an unfinished request may have been billed."
        this.db.run("UPDATE runs SET status='paused', error=?, updated_at=? WHERE id=? AND status IN ('preparing','transcribing','pausing')", [message,now(),id])
        this.db.run("UPDATE chunks SET status='failed', error=? WHERE run_id=? AND status='active'", [message,id])
        this.db.run("DELETE FROM run_owners WHERE run_id=?", [id])
      }
    }).immediate()
  }

  // A terminal and the desktop can be open together. Never hold a write
  // transaction across a network call, or expire a lease just because a
  // laptop slept. Only reclaim an owner whose process is known to be gone.
  isOwned(id: string): boolean {
    const owner = this.db.query("SELECT pid FROM run_owners WHERE run_id = ?").get(id) as {pid:number} | null
    if (!owner) return false
    try { process.kill(owner.pid, 0); return true }
    catch (error) { return (error as NodeJS.ErrnoException).code !== "ESRCH" }
  }

  claim(id: string): () => void {
    const token = randomUUID()
    this.db.transaction(() => {
      if (this.isOwned(id)) throw new Error("This run is already active in another window or terminal.")
      this.db.run("INSERT OR REPLACE INTO run_owners(run_id,pid,token) VALUES(?,?,?)", [id, process.pid, token])
    }).immediate()
    return () => { this.db.run("DELETE FROM run_owners WHERE run_id=? AND token=?", [id, token]) }
  }

  private migrateSchema(): void {
    this.db.run(`CREATE TABLE IF NOT EXISTS schema_migrations(version INTEGER PRIMARY KEY, applied_at TEXT NOT NULL)`)
    const version = Number((this.db.query("SELECT COALESCE(MAX(version), 0) AS version FROM schema_migrations").get() as {version: number}).version)
    if (version > 1) throw new Error("The file library was written by a newer Kol version. Upgrade before opening it.")
    if (version < 1) this.db.transaction(() => {
      if (this.db.query("SELECT 1 FROM schema_migrations WHERE version=1").get()) return
      this.db.run(`CREATE TABLE sources(
        id TEXT PRIMARY KEY, kind TEXT NOT NULL, locator TEXT NOT NULL, title TEXT NOT NULL,
        fingerprint TEXT, created_at TEXT NOT NULL, updated_at TEXT NOT NULL,
        UNIQUE(kind, locator)
      )`)
      this.db.run(`CREATE TABLE runs(
        id TEXT PRIMARY KEY, source_id TEXT NOT NULL REFERENCES sources(id) ON DELETE CASCADE,
        name TEXT NOT NULL, status TEXT NOT NULL, provider TEXT NOT NULL, model TEXT NOT NULL,
        settings_json TEXT NOT NULL, artifact_dir TEXT NOT NULL, error TEXT,
        created_at TEXT NOT NULL, updated_at TEXT NOT NULL, completed_at TEXT,
        UNIQUE(source_id, name)
      )`)
      this.db.run(`CREATE TABLE chunks(
        id INTEGER PRIMARY KEY AUTOINCREMENT, run_id TEXT NOT NULL REFERENCES runs(id) ON DELETE CASCADE,
        position INTEGER NOT NULL, start_seconds REAL NOT NULL, duration_seconds REAL NOT NULL,
        status TEXT NOT NULL, path TEXT NOT NULL, text TEXT, response_json TEXT,
        attempts INTEGER NOT NULL DEFAULT 0, error TEXT, UNIQUE(run_id, position)
      )`)
      this.db.run(`CREATE TABLE playlists(
        id TEXT PRIMARY KEY, source_id TEXT NOT NULL REFERENCES sources(id) ON DELETE CASCADE,
        title TEXT NOT NULL, created_at TEXT NOT NULL
      )`)
      this.db.run(`CREATE TABLE playlist_items(
        playlist_id TEXT NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,
        position INTEGER NOT NULL, source_id TEXT NOT NULL REFERENCES sources(id) ON DELETE CASCADE,
        PRIMARY KEY(playlist_id, position)
      )`)
      this.db.run("INSERT INTO schema_migrations(version, applied_at) VALUES(1, ?)", [now()])
    }).immediate()
  }

  sourceById(reference: string): SourceRecord | null {
    const rows = this.db.query("SELECT * FROM sources WHERE instr(id, ?) = 1 ORDER BY id LIMIT 2").all(reference || null) as any[]
    if (rows.length > 1) throw new Error(`Ambiguous source reference: ${reference}`)
    return rows[0] ? this.mapSource(rows[0]) : null
  }

  sourceFor(kind: SourceKind, locator: string, title?: string, fingerprint?: string | null): SourceRecord {
    const canonical = kind === "local" ? resolve(locator) : locator
    const existing = this.db.query("SELECT * FROM sources WHERE kind = ? AND locator = ?").get(kind, canonical) as any
    if (existing) {
      const changedMedia = Boolean(fingerprint && fingerprint !== existing.fingerprint)
      if ((title && title !== existing.title) || changedMedia) this.db.run("UPDATE sources SET title = ?, fingerprint = ?, updated_at = ? WHERE id = ?", [title || existing.title, fingerprint ?? existing.fingerprint, now(), existing.id])
      const source = this.sourceById(existing.id)!
      atomicJson(join(this.artifactPath(source.id), "source.json"), { schemaVersion: 1, ...source })
      return source
    }
    const timestamp = now()
    const source: SourceRecord = { id: id("src"), kind, locator: canonical, title: title || basename(canonical), fingerprint: fingerprint ?? null, createdAt: timestamp, updatedAt: timestamp }
    this.db.run("INSERT INTO sources VALUES(?, ?, ?, ?, ?, ?, ?)", [source.id, source.kind, source.locator, source.title, source.fingerprint, timestamp, timestamp])
    const directory = this.artifactPath(source.id)
    mkdirSync(directory, { recursive: true, mode: 0o700 })
    atomicJson(join(directory, "source.json"), { schemaVersion: 1, ...source })
    return source
  }

  listSources(): SourceRecord[] {
    return (this.db.query("SELECT * FROM sources ORDER BY updated_at DESC").all() as any[]).map((row) => this.mapSource(row))
  }

  createPlaylist(source: SourceRecord, title: string, entries: {position: number, source: SourceRecord}[]): string {
    const playlistId = id("playlist")
    this.db.transaction(() => {
      this.db.run("INSERT INTO playlists VALUES(?, ?, ?, ?)", [playlistId, source.id, title, now()])
      for (const entry of entries)
        this.db.run("INSERT INTO playlist_items VALUES(?, ?, ?)", [playlistId, entry.position, entry.source.id])
    })()
    return playlistId
  }

  listRuns(sourceId?: string): RunRecord[] {
    const rows = sourceId
      ? this.db.query("SELECT * FROM runs WHERE source_id = ? ORDER BY updated_at DESC").all(sourceId)
      : this.db.query("SELECT * FROM runs ORDER BY updated_at DESC").all()
    return (rows as any[]).map((row) => this.mapRun(row))
  }

  listRunsForSource(sourceId: string): RunRecord[] {
    const source = this.requireSource(sourceId)
    if (source.kind !== "playlist") return this.listRuns(sourceId)
    return (this.db.query(`SELECT runs.* FROM playlists
      JOIN playlist_items ON playlist_items.playlist_id = playlists.id
      JOIN runs ON runs.source_id = playlist_items.source_id
      WHERE playlists.source_id = ?
      GROUP BY runs.id
      ORDER BY min(playlist_items.position), runs.updated_at DESC, runs.id`).all(sourceId) as any[]).map((row) => this.mapRun(row))
  }

  runByReference(reference: string): RunRecord | null {
    let rows = this.db.query("SELECT * FROM runs WHERE instr(id, ?) = 1 ORDER BY id LIMIT 3").all(reference || null) as any[]
    if (!rows.length) rows = this.db.query("SELECT * FROM runs WHERE name = ? ORDER BY updated_at DESC LIMIT 3").all(reference) as any[]
    if (rows.length > 1) throw new Error(`Ambiguous run reference: ${reference}; use a UUID prefix.`)
    return rows[0] ? this.mapRun(rows[0]) : null
  }

  createRun(source: SourceRecord, name: string, settings: Settings): RunRecord {
    const cleanName = name.trim()
    if (!cleanName) throw new Error("Run name cannot be blank.")
    if (this.db.query("SELECT 1 FROM runs WHERE source_id = ? AND name = ?").get(source.id, cleanName)) throw new Error(`A run named "${cleanName}" already exists for this source. Choose a different name or restart the existing run.`)
    const runId = id("run")
    const artifactDir = this.artifactPath(source.id,runId)
    mkdirSync(artifactDir, { recursive: true, mode: 0o700 })
    const timestamp = now()
    this.db.run(`INSERT INTO runs(id, source_id, name, status, provider, model, settings_json, artifact_dir, error, created_at, updated_at, completed_at)
      VALUES(?, ?, ?, 'draft', ?, ?, ?, ?, NULL, ?, ?, NULL)`, [runId, source.id, cleanName, settings.provider, settings.model, JSON.stringify(settings), artifactDir, timestamp, timestamp])
    const run = this.runByReference(runId)!
    this.writeRunManifest(run)
    return run
  }

  updateRun(id: string, values: { status?: RunStatus, error?: string | null, name?: string, completedAt?: string | null }): RunRecord {
    const run = this.writableRun(id)
    if (values.name !== undefined) {
      const name = values.name.trim()
      if (!name) throw new Error("Run name cannot be blank.")
      if (this.db.query("SELECT 1 FROM runs WHERE source_id = ? AND name = ? AND id != ?").get(run.sourceId, name, run.id)) throw new Error(`A run named "${name}" already exists for this source.`)
      values.name = name
    }
    const updated = { ...run, ...values, updatedAt: now() }
    this.db.run("UPDATE runs SET name=?, status=?, error=?, updated_at=?, completed_at=? WHERE id=?", [updated.name, updated.status, updated.error, updated.updatedAt, updated.completedAt, run.id])
    const result = this.runByReference(run.id)!
    this.writeRunManifest(result)
    return result
  }

  duplicateRun(reference: string, name: string): RunRecord {
    const run = this.requireRun(reference)
    return this.createRun(this.sourceById(run.sourceId)!, name, run.settings)
  }

  deleteRun(reference: string): void {
    const run = this.requireRun(reference)
    const release = this.claim(run.id)
    try { this.removeRun(run) } finally { release() }
  }

  private removeRun(run: RunRecord) {
    if (run.artifactDir !== this.artifactPath(run.sourceId,run.id)) {
      // Imported v1 directories may contain unrelated files, including original media.
      this.db.run("INSERT OR IGNORE INTO legacy_imports VALUES(?)", [run.id])
      this.db.run("DELETE FROM runs WHERE id = ?", [run.id])
      return
    }
    this.updateRun(run.id, { status: "deleting" })
    try { rmSync(run.artifactDir, { recursive: true, force: true }) }
    catch (error) {
      this.updateRun(run.id, { status: "failed", error: `Deletion failed: ${(error as Error).message}` })
      throw error
    }
    this.db.transaction(() => this.db.run("DELETE FROM runs WHERE id = ?", [run.id]))()
  }

  requireRun(reference: string): RunRecord { const run = this.runByReference(reference); if (!run) throw new Error(`Run not found: ${reference}`); return run }
  requireSource(reference: string): SourceRecord { const source = this.sourceById(reference); if (!source) throw new Error(`Source not found: ${reference}`); return source }

  setChunks(runId: string, chunks: Omit<ChunkRecord, "id" | "runId" | "text" | "responseJson" | "attempts" | "error">[]): void {
    this.db.transaction(() => {
      this.db.run("DELETE FROM chunks WHERE run_id = ?", [runId])
      for (const chunk of chunks) this.db.run(`INSERT INTO chunks(run_id, position, start_seconds, duration_seconds, status, path, attempts)
        VALUES(?, ?, ?, ?, ?, ?, 0)`, [runId, chunk.position, chunk.startSeconds, chunk.durationSeconds, chunk.status, chunk.path])
    })()
  }

  // Status refreshes must not read transcript bodies, prompts or segment JSON.
  progressGroups(runId: string) {
    return this.db.query(`SELECT status, COUNT(*) AS count, SUM(duration_seconds) AS durationSeconds
      FROM chunks WHERE run_id = ? GROUP BY status`).all(runId) as {
        status:ChunkRecord["status"], count:number, durationSeconds:number
      }[]
  }

  listChunks(runId: string): ChunkRecord[] {
    return (this.db.query("SELECT * FROM chunks WHERE run_id = ? ORDER BY position").all(runId) as any[]).map((row) => ({
      id: row.id, runId: row.run_id, position: row.position, startSeconds: row.start_seconds, durationSeconds: row.duration_seconds,
      status: row.status, path: row.path, text: row.text, responseJson: row.response_json, attempts: row.attempts, error: row.error,
    }))
  }

  updateChunk(id: number, values: Partial<Pick<ChunkRecord, "status" | "text" | "responseJson" | "attempts" | "error">>): void {
    const current = this.db.query("SELECT * FROM chunks WHERE id = ?").get(id) as any
    if (!current) throw new Error(`Chunk not found: ${id}`)
    this.db.run("UPDATE chunks SET status=?, text=?, response_json=?, attempts=?, error=? WHERE id=?", [
      values.status ?? current.status, values.text ?? current.text, values.responseJson ?? current.response_json,
      values.attempts ?? current.attempts, values.error === undefined ? current.error : values.error, id,
    ])
  }

  writeTranscript(run: RunRecord, document: TranscriptDocument): void {
    atomicJson(join(run.artifactDir, "transcript.json"), document)
    const target = join(run.artifactDir, "transcript.txt")
    const temporary = `${target}.tmp-${randomUUID()}`
    writeFileSync(temporary, document.text.trimEnd() + "\n", { mode: 0o600, flag: "wx" })
    renameSync(temporary, target)
  }

  exportRun(reference: string, format: "txt" | "json", output: string, replace = false): string {
    const run = this.requireRun(reference)
    if (run.status !== "completed") throw new Error(`Run is ${run.status}, not completed.`)
    let source = join(run.artifactDir, `transcript.${format}`)
    if (format === "txt" && !existsSync(source)) source += ".completed"
    if (!existsSync(source)) throw new Error(`Artifact is missing: ${source}`)
    if (!output.trim()) throw new Error("Enter an export file path.")
    const destination = resolve(expandUserPath(output.trim()))
    const entry = lstatSync(destination, {throwIfNoEntry:false})
    if (entry && !entry.isFile()) throw new Error("Choose a file path for export, not a directory or link.")
    if (entry && !replace) throw new Error("Export already exists. Choose a new name or confirm replacement with --replace.")
    mkdirSync(dirname(destination), { recursive: true, mode:0o700 })
    // Stage a confirmed replacement next to the destination. A failed copy
    // must not truncate a previous export, even on a full volume.
    if (replace && entry) {
      const staging = join(dirname(destination), ".kol-export-" + randomUUID())
      copyFileSync(source, staging, constants.COPYFILE_EXCL)
      try { renameSync(staging, destination) }
      catch (error) { rmSync(staging, {force:true}); throw error }
    } else copyFileSync(source, destination, constants.COPYFILE_EXCL)
    return destination
  }

  // v1 and early v2 could refer to an arbitrary media directory. Never
  // overwrite its manifests, delete its chunks, or edit the original text.
  // Transfer only explicitly recognized transcripts into a private directory.
  writableRun(reference: string): RunRecord {
    const run = this.requireRun(reference)
    const dir = this.artifactPath(run.sourceId,run.id)
    const parent = dirname(dir)
    if (dir === run.artifactDir) {
      for (const sub of ["prepared","chunks","subtitles"]) {
        const entry = lstatSync(join(dir,sub),{throwIfNoEntry:false})
        if (entry && !entry.isDirectory()) throw new Error("Linked media directories are not supported.")
      }
      return run
    }
    mkdirSync(parent, { recursive: true, mode: 0o700 })
    const temp = mkdtempSync(join(parent,".import-"))
    try {
      for (const format of ["txt","json"]) {
        const name = "transcript." + format
        const file = [name,name + ".completed"].map(n => join(run.artifactDir,n))
          .find(path => lstatSync(path,{throwIfNoEntry:false})?.isFile())
        if (!file) continue
        const target = join(temp,name)
        copyFileSync(file,target,constants.COPYFILE_EXCL)
        chmodSync(target,0o600)
      }
      if (run.status === "completed" && !existsSync(join(temp,"transcript.txt")))
        throw new Error("The imported transcript is missing or is a symbolic link.")
      const owned = {...run,artifactDir:dir}
      this.writeRunManifest({...owned,artifactDir:temp})
      this.db.transaction(() => {
        this.db.run("UPDATE runs SET artifact_dir=? WHERE id=?", [dir,run.id])
        this.db.run("INSERT OR IGNORE INTO legacy_imports VALUES(?)", [run.id])
        renameSync(temp,dir)
      }).immediate()
      return owned
    } finally { rmSync(temp,{recursive:true,force:true}) }
  }

  // Don't walk every run, media file and manifest each time a terminal opens.
  // An explicit "migrate" still rescans if a second archive is copied later.
  discoverLegacy(): void {
    const marker = "default-search-v1"
    if (this.db.query("SELECT 1 FROM legacy_imports WHERE id=?").get(marker)) return
    this.migrateLegacy()
    this.db.run("INSERT OR IGNORE INTO legacy_imports VALUES(?)",[marker])
  }

  migrateLegacy(paths: string[] = []): { sources: number, runs: number } {
    const roots = paths.length ? paths.map((path) => resolve(path)) : [join(this.root, "sources")]
    let sourceCount = 0, runCount = 0
    for (const root of roots) {
      if (!existsSync(root)) continue
      const runFiles: string[] = []
      const walk = (directory: string, depth: number) => {
        if (depth > 5) return
        for (const entry of readdirSync(directory, { withFileTypes: true })) {
          const path = join(directory, entry.name)
          if (entry.isDirectory()) walk(path, depth + 1)
          else if (entry.isFile() && entry.name === "run.json") runFiles.push(path)
        }
      }
      if (lstatSync(root).isDirectory()) walk(root, 0)
      for (const runFile of runFiles) {
        let raw: any
        try { raw = JSON.parse(readFileSync(runFile, "utf8")) } catch { continue }
        if (typeof raw?.source !== "string" || !raw.source || !raw.provider) continue
        const directory = dirname(runFile)
        const runId = legacyId("run", directory)
        if (this.runByReference(runId) || this.db.query("SELECT 1 FROM legacy_imports WHERE id=?").get(runId)) continue
        const locator = String(raw.source)
        const kind: SourceKind = /^https?:\/\//.test(locator) ? "youtube" : "local"
        const sourceId = legacyId("src", `${kind}:${kind === "local" ? resolve(locator) : locator}`)
        const match =  this.db.query("SELECT id FROM sources WHERE kind=? AND locator=?")
          .get(kind,kind === "local" ? resolve(locator) : locator) as {id:string} | null
        let source = this.sourceById(match?.id ?? sourceId)
        if (!source) {
          const timestamp = now()
          source = { id: sourceId, kind, locator: kind === "local" ? resolve(locator) : locator, title: basename(locator), fingerprint: null, createdAt: timestamp, updatedAt: timestamp }
          this.db.run("INSERT OR IGNORE INTO sources VALUES(?, ?, ?, ?, NULL, ?, ?)", [source.id, source.kind, source.locator, source.title, timestamp, timestamp])
          atomicJson(join(this.artifactPath(source.id), "source.json"), { schemaVersion: 1, ...source })
          sourceCount++
        }
        const settings = normalizeSettings(raw)
        const base = basename(directory)
        let name = base
        for (let n = 2; this.db.query("SELECT 1 FROM runs WHERE source_id=? AND name=?").get(source.id,name); n++)
          name = base + " (" + n + ")"
        const completed = existsSync(join(directory, "transcript.txt.completed")) || existsSync(join(directory, "transcript.txt"))
        const timestamp = statSync(runFile).mtime.toISOString()
        this.db.run(`INSERT INTO runs VALUES(?, ?, ?, ?, ?, ?, ?, ?, NULL, ?, ?, ?)`, [
          runId, source.id, name, completed ? "completed" : "paused", settings.provider, settings.model,
          JSON.stringify(settings), directory, timestamp, timestamp, completed ? timestamp : null,
        ])
        try { this.writableRun(runId) }
        catch (error) {
          this.db.run("DELETE FROM runs WHERE id=? AND artifact_dir=?", [runId,directory])
          throw error
        }
        runCount++
      }
    }
    return { sources: sourceCount, runs: runCount }
  }

  rebuildFromManifests(): number {
    return this.migrateLegacy([join(this.root, "sources")]).runs
  }

  private writeRunManifest(run: RunRecord): void {
    atomicJson(join(run.artifactDir, "run.json"), { schemaVersion: 2, id: run.id, sourceId: run.sourceId, name: run.name, status: run.status, settings: run.settings, error: run.error, createdAt: run.createdAt, updatedAt: run.updatedAt, completedAt: run.completedAt })
  }

  private mapSource(row: any): SourceRecord { return { id: row.id, kind: row.kind, locator: row.locator, title: row.title, fingerprint: row.fingerprint, createdAt: row.created_at, updatedAt: row.updated_at } }
  private mapRun(row: any): RunRecord { return { id: row.id, sourceId: row.source_id, name: row.name, status: row.status, provider: row.provider, model: row.model, settings: normalizeSettings(JSON.parse(row.settings_json)), artifactDir: row.artifact_dir, error: row.error, createdAt: row.created_at, updatedAt: row.updated_at, completedAt: row.completed_at } }
}
