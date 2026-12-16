import { Database } from "bun:sqlite"
import { createHash } from "node:crypto"
import { lstatSync, mkdirSync } from "node:fs"
import { dirname, join } from "node:path"
import { stateRoot } from "./config"

type Row = { id: string; scope: string; revision: number; body: string; digest: string }
type Request = Record<string, unknown>
type Entry = {
  record: {
    id: string
    profile: string
    title: string
    started: number
    ended: number
    groups: string[]
    archived: boolean
    count: number
    workflow?: string
    notes?: unknown
  }
  parts: { meeting: string; seq: number; text: string; kind: string; file?: string; size?: number }[]
}
type FileData = { mime: string; bytes: Buffer }
const hash = (bytes: Buffer | string) => createHash("sha256").update(bytes).digest("hex")
const uuid = (s: unknown): s is string =>
  typeof s === "string" && /^[a-f0-9]{8}(-[a-f0-9]{4}){3}-[a-f0-9]{12}$/.test(s)
const limit = 128 * 1024 * 1024
const piece = 144 * 1024
function parse(body: string, id: string) {
  const data = JSON.parse(body) as Entry
  const { record: r, parts } = data
  if (
    r.id !== id ||
    typeof r.profile !== "string" ||
    typeof r.title !== "string" ||
    r.title.length > 500 ||
    !Number.isFinite(r.started) ||
    !Number.isFinite(r.ended) ||
    !Array.isArray(r.groups) ||
    !r.groups.every((g) => typeof g === "string") ||
    typeof r.archived !== "boolean" ||
    !Number.isSafeInteger(r.count) ||
    !Array.isArray(parts) ||
    !["meeting", "voice", "dictation", "file"].includes(r.workflow ?? "meeting")
  )
    throw Error("Invalid transcript")
  let seq = 0
  for (const p of parts) {
    if (
      p.meeting !== id ||
      !Number.isSafeInteger(p.seq) ||
      p.seq <= seq ||
      p.seq > r.count ||
      typeof p.text !== "string" ||
      !["speech", "gap", "note", "bookmark", "image", "clip", "audio"].includes(p.kind) ||
      (p.file !== undefined && (!uuid(p.file) || !Number.isSafeInteger(p.size)))
    )
      throw Error("Invalid passage")
    seq = p.seq
  }
  return data
}

// Each native port stages one bounded upload. No changes are visible until the
// document and every referenced attachment have passed verification.
export class TranscriptLibrary {
  db: Database
  constructor(root = stateRoot()) {
    const folder = join(root, "speech")
    mkdirSync(folder, { recursive: true, mode: 0o700 })
    const path = join(folder, "library.sqlite")
    if (!lstatSync(folder).isDirectory() || lstatSync(path, { throwIfNoEntry: false })?.isSymbolicLink())
      throw Error("Invalid library")
    this.db = new Database(path, { create: true, strict: true })
    this.db.exec(`PRAGMA busy_timeout=5000; PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;
      CREATE TABLE IF NOT EXISTS transcripts(scope TEXT,id TEXT,revision INTEGER,started INTEGER,body TEXT,digest TEXT,PRIMARY KEY(scope,id));
      CREATE INDEX IF NOT EXISTS chronological ON transcripts(scope,started DESC,id);
      CREATE TABLE IF NOT EXISTS media(scope TEXT,id TEXT,file TEXT,mime TEXT,bytes BLOB,PRIMARY KEY(scope,id,file),
        FOREIGN KEY(scope,id) REFERENCES transcripts(scope,id) ON DELETE CASCADE);`)
  }
  row(scope: string, id: string) {
    return this.db
      .query<Row, [string, string]>("SELECT * FROM transcripts WHERE scope=? AND id=?")
      .get(scope, id)
  }
  save(scope: string, id: string, revision: number, body: string, files: Map<string, FileData>) {
    if (Buffer.byteLength(body) > 16 * 1024 * 1024) throw Error("Transcript too large")
    const doc = parse(body, id),
      digest = hash(body)
    return this.db
      .transaction(() => {
        const old = this.row(scope, id)
        if (old?.digest === digest && !revision) return old.revision
        if ((old?.revision ?? 0) !== revision) throw Error("Conflict")
        const now = revision + 1
        this.db
          .query(
            `INSERT INTO transcripts VALUES(?,?,?,?,?,?) ON CONFLICT(scope,id) DO UPDATE SET
        body=excluded.body,revision=excluded.revision,started=excluded.started,digest=excluded.digest`,
          )
          .run(scope, id, now, doc.record.started, body, digest)
        const refs = new Set<string>()
        for (const p of doc.parts) {
          if (!p.file) continue
          refs.add(p.file)
          const f = files.get(p.file)
          if (f) this.db.query("INSERT INTO media VALUES(?,?,?,?,?)").run(scope, id, p.file, f.mime, f.bytes)
          const stored = this.db
            .query<{ size: number }, [string, string, string]>(
              "SELECT length(bytes) AS size FROM media WHERE scope=? AND id=? AND file=?",
            )
            .get(scope, id, p.file)
          if (!stored || stored.size !== p.size) throw Error("Missing attachment")
        }
        for (const { file } of this.db
          .query<{ file: string }, [string, string]>("SELECT file FROM media WHERE scope=? AND id=?")
          .all(scope, id))
          if (!refs.has(file))
            this.db.query("DELETE FROM media WHERE scope=? AND id=? AND file=?").run(scope, id, file)
        return now
      })
      .immediate()
  }
  close() {
    this.db.close()
  }
  session(scope: string, open: (id: string) => void) {
    if (!/^[a-f0-9]{64}$/.test(scope)) throw Error("Invalid scope")
    let incoming: Buffer | undefined,
      offset = 0,
      total = 0,
      pending = "",
      mime = "",
      digest = "",
      output: Buffer | undefined,
      doc = "",
      uploading = ""
    const files = new Map<string, FileData>()
    return (req: Request): Request => {
      const { action, id, revision } = req
      if (action === "search") {
        const start = Number(req.offset)
        if (!Number.isSafeInteger(start) || start < 0 || typeof req.query !== "string" || !req.query)
          throw Error()
        const needle = req.query.toLowerCase()
        const matches = []
        let count = 0
        const rows = this.db.query<Row, [string, number]>(
          "SELECT id, body FROM transcripts WHERE scope=? ORDER BY started DESC,id LIMIT 20 OFFSET ?",
        )
        for (const row of rows.iterate(scope, start)) {
          count++
          const { record, parts } = parse(row.body, row.id)
          const hit = parts.find((p) => p.text.toLowerCase().includes(needle))
          if (hit) matches.push({ id: row.id, seq: hit.seq, text: hit.text.slice(0, 160) })
          else if (
            JSON.stringify(record.notes ?? "")
              .toLowerCase()
              .includes(needle)
          )
            matches.push({ id: row.id })
        }
        return { matches, count }
      }
      if (action === "list") {
        const start = Number(req.offset)
        if (!Number.isSafeInteger(start) || start < 0) throw Error()
        const rows = this.db
          .query<{ record: string; revision: number }, [string, number]>(
            "SELECT json_remove(json_extract(body,'$.record'),'$.notes') AS record,revision FROM transcripts WHERE scope=? ORDER BY started DESC,id LIMIT 20 OFFSET ?",
          )
          .all(scope, start)
        return { items: rows.map((r) => ({ ...JSON.parse(r.record), revision: r.revision })) }
      }
      if (action === "read" && output) {
        const data = output.subarray(offset, offset + piece)
        if (!data.length) throw Error()
        offset += data.length
        return { data: data.toString("base64") }
      }
      if (action === "chunk" && incoming && typeof req.data === "string") {
        const data = Buffer.from(req.data, "base64")
        if (
          !data.length ||
          data.length > piece ||
          offset + data.length > incoming.length ||
          req.offset !== offset ||
          req.data !== data.toString("base64")
        )
          throw Error()
        data.copy(incoming, offset)
        offset += data.length
        if (offset === incoming.length) {
          if (hash(incoming) !== digest) throw Error("Invalid digest")
          if (pending) files.set(pending, { mime, bytes: incoming })
          else doc = incoming.toString("utf8")
          incoming = undefined
        }
        return { offset }
      }
      if (!uuid(id) || incoming || (uploading && uploading !== id)) throw Error()
      if (action === "begin") {
        const n = Number(req.size)
        if (!Number.isSafeInteger(n) || n <= 0 || (total += n) > limit || typeof req.sha !== "string")
          throw Error()
        uploading = id
        pending = ""
        if (req.file !== undefined) {
          if (
            !uuid(req.file) ||
            typeof req.mime !== "string" ||
            !/^(audio|video|image)\/[\w.+-]+(;[\w=., -]+)?$/.test(req.mime)
          )
            throw Error()
          pending = req.file
          mime = req.mime
        } else if (n > 16 * 1024 * 1024) throw Error()
        incoming = Buffer.alloc(n)
        digest = req.sha
        offset = 0
        return {}
      }
      if (action === "commit" && doc && typeof revision === "number") {
        const saved = this.save(scope, id, revision, doc, files)
        const sha = hash(doc)
        doc = ""
        files.clear()
        uploading = ""
        total = 0
        return { revision: saved, sha }
      }
      const row = this.row(scope, id)
      if (!row && action === "get") throw Error("Missing")
      if (!row || (revision !== undefined && row.revision !== revision)) throw Error("Conflict")
      if (action === "delete" && revision === row.revision) {
        if (
          !this.db
            .query("DELETE FROM transcripts WHERE scope=? AND id=? AND revision=?")
            .run(scope, id, revision).changes
        )
          throw Error("Conflict")
        return {}
      }
      if (action === "open") {
        open(id)
        return {}
      }
      if (action === "get") {
        offset = 0
        if (req.file !== undefined) {
          if (!uuid(req.file)) throw Error()
          const file = this.db
            .query<{ mime: string; bytes: Uint8Array }, [string, string, string]>(
              "SELECT mime,bytes FROM media WHERE scope=? AND id=? AND file=?",
            )
            .get(scope, id, req.file)
          if (!file) throw Error()
          output = Buffer.from(file.bytes)
          return { revision: row.revision, sha: hash(output), size: output.length, mime: file.mime }
        }
        output = Buffer.from(row.body)
        return { revision: row.revision, sha: row.digest, size: output.length }
      }
      throw Error("Unknown action")
    }
  }
}

export function openInKol(id: string) {
  if (!uuid(id)) throw Error()
  const app = join(dirname(process.execPath), process.platform === "win32" ? "kol.exe" : "kol")
  if (
    !Bun.spawnSync([app, "library", id], {
      stdin: "ignore",
      stdout: "ignore",
      stderr: "ignore",
      timeout: 15000,
    }).success
  )
    throw Error("Cannot open Kol")
}

// This surface is only reachable through Kol's local workbench, never a
// browser port. Native users can browse all imported profiles.
export function libraryAction(args: Request) {
  const db = new TranscriptLibrary()
  try {
    const { id, scope, search, revision } = args
    if (args.action === "list") {
      const query = typeof search === "string" ? search.trim().toLowerCase() : ""
      const start = Math.max(0, Number(args.offset) || 0)
      return db.db
        .query(
          `SELECT scope,id,revision,json_extract(body,'$.record.title') AS title,
        started,coalesce(json_extract(body,'$.record.workflow'),'meeting') AS workflow
        FROM transcripts WHERE ?='' OR instr(lower(json_extract(body,'$.record.title')),?) OR
        instr(lower(json_extract(body,'$.record.notes')),?) OR
        EXISTS(SELECT 1 FROM json_each(body,'$.parts') WHERE instr(lower(json_extract(value,'$.text')),?))
        ORDER BY started DESC,id,scope LIMIT 50 OFFSET ?`,
        )
        .all(query, query, query, query, start)
    }
    if (!uuid(id)) throw Error("Invalid record")
    if (args.action === "create") {
      const body = JSON.stringify(args.document)
      const doc = parse(body, id)
      const files = new Map<string, FileData>()
      if (
        typeof args.audio === "string" &&
        typeof args.mime === "string" &&
        /^audio\/[a-z0-9.+-]+$/.test(args.mime)
      ) {
        const part = doc.parts.find((p) => p.kind === "audio")
        const bytes = Buffer.from(args.audio, "base64")
        if (!part?.file || hash(bytes) !== args.sha) throw Error("Invalid recording")
        files.set(part.file, { mime: args.mime, bytes })
      }
      const scope = hash("desktop-mods")
      return { id, scope, revision: db.save(scope, id, 0, body, files) }
    }
    const row =
      typeof scope === "string"
        ? db.row(scope, id)
        : db.db.query<Row, [string]>("SELECT * FROM transcripts WHERE id=?").get(id)
    if (!row) throw Error("Transcript unavailable")
    const doc = parse(row.body, id)
    if (args.action === "get") return { ...doc, scope: row.scope, revision: row.revision }
    if (revision !== row.revision || scope !== row.scope)
      throw Error("Transcript changed. Reload it before editing.")
    if (args.action === "edit" && typeof args.title === "string" && args.title.trim()) {
      doc.record.title = args.title.trim()
      if (args.seq !== undefined) {
        const part = doc.parts.find((p) => p.seq === args.seq)
        if (!part || typeof args.text !== "string") throw Error("Invalid change")
        part.text = args.text
      }
      return { revision: db.save(scope, id, revision, JSON.stringify(doc), new Map()) }
    }
    if (args.action === "delete" && args.confirmed === true)
      return db.session(scope, openInKol)({ action: "delete", id, revision })
    throw Error("Invalid operation")
  } finally {
    db.close()
  }
}
