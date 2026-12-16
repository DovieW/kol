import { expect, test } from "bun:test"
import { mkdtempSync, rmSync } from "node:fs"
import { join } from "node:path"
import { tmpdir } from "node:os"
import { createHash } from "node:crypto"
import { TranscriptLibrary } from "../src/transcript-library"

test("scoped commits verify media, reject interrupted writes and preserve concurrent changes", () => {
  const root = mkdtempSync(join(tmpdir(), "kol-test-")),
    scope = "a".repeat(64)
  const library = new TranscriptLibrary(root)
  const id = crypto.randomUUID(),
    file = crypto.randomUUID()
  const record = {
    id,
    started: 1,
    ended: 2,
    profile: "p",
    title: "Meeting",
    archived: false,
    groups: [],
    count: 1,
  }
  const bytes = Buffer.alloc(192000, 65)
  const body = JSON.stringify({
    record,
    parts: [{ meeting: id, seq: 1, text: "Recording", kind: "audio", file, size: bytes.length }],
  })
  const client = library.session(scope, () => {})
  const hash = (b: Buffer) => createHash("sha256").update(b).digest("hex")
  function upload(data: Buffer, attachment?: string) {
    client({ action: "begin", id, size: data.length, sha: hash(data), file: attachment, mime: "audio/webm" })
    for (let offset = 0; offset < data.length; offset += 96000)
      client({ action: "chunk", offset, data: data.subarray(offset, offset + 96000).toString("base64") })
  }
  try {
    expect(() => library.session("", () => {})).toThrow()
    upload(Buffer.from(body))
    expect(() => client({ action: "commit", id, revision: 0 })).toThrow("Missing attachment")
    expect(library.row(scope, id)).toBeNull()
    upload(bytes, file)
    expect(client({ action: "commit", id, revision: 0 }).revision).toBe(1)
    expect(client({ action: "get", id, file }).sha).toBe(hash(bytes))
    expect(library.session("b".repeat(64), () => {})({ action: "list", offset: 0 }).items).toEqual([])
    expect(client({ action: "list", offset: 0 }).items).toEqual([{ ...record, revision: 1 }])
    expect(library.save(scope, id, 0, body, new Map())).toBe(1)
    expect(library.save(scope, id, 1, body.replace("Meeting", "New name"), new Map())).toBe(2)
    expect(() => library.save(scope, id, 1, body, new Map())).toThrow("Conflict")
    expect(() => client({ action: "delete", id, revision: 1 })).toThrow("Conflict")
    client({ action: "delete", id, revision: 2 })
    expect(library.db.query("select * from media").all()).toEqual([])
    client({ action: "begin", id, size: 1, sha: "incorrect" })
    expect(() => client({ action: "chunk", data: "AQ==", offset: 0 })).toThrow("Invalid digest")
    expect(library.row(scope, id)).toBeNull()
  } finally {
    library.close()
    rmSync(root, { recursive: true, force: true })
  }
})

test("desktop search finds notes without granting another browser access", async () => {
  const root = mkdtempSync(join(tmpdir(), "kol-notes-"))
  const before = process.env.TRANSCRIBE_STATE_DIR
  const db = new TranscriptLibrary(root)
  try {
    process.env.TRANSCRIBE_STATE_DIR = root
    const { libraryAction } = await import("../src/transcript-library")
    const id = crypto.randomUUID()
    const record = {
      id, started: 1, ended: 2, profile: "p", title: "Review", archived: false,
      groups: [], count: 0, notes: { summary: "", decisions: ["Move to Thursday"], actions: [] },
    }
    db.save("a".repeat(64), id, 0, JSON.stringify({ record, parts: [] }), new Map())
    expect(libraryAction({ action: "list", search: "THURSDAY" })).toMatchObject([{ id }])
    expect(libraryAction({ action: "list", search: "Monday" })).toEqual([])
    const other = db.session("b".repeat(64), () => {})
    expect(other({ action: "search", offset: 0, query: "Thursday" }).matches).toEqual([])
  } finally {
    if (before === undefined) delete process.env.TRANSCRIBE_STATE_DIR
    else process.env.TRANSCRIBE_STATE_DIR = before
    db.close()
    rmSync(root, { recursive: true, force: true })
  }
})
