import { expect, test } from "bun:test"
import { mkdtempSync, readFileSync, rmSync } from "node:fs"
import { join } from "node:path"
import { tmpdir } from "node:os"
import { createHash } from "node:crypto"
import { TranscriptLibrary, desktopCommand, libraryAction } from "../src/transcript-library"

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
    const revision = body.replace("Meeting", "Revised")
    upload(Buffer.from(revision))
    upload(bytes, file)
    expect(client({ action: "commit", id, revision: 1 }).revision).toBe(2)
    const changed = new Map([[file, { mime: "audio/webm", bytes: Buffer.alloc(bytes.length, 99) }]])
    expect(() => library.save(scope, id, 2, body, changed)).toThrow("Attachment changed")
    expect(library.row(scope, id)?.body).toBe(revision)
    expect(client({ action: "get", id, file }).sha).toBe(hash(bytes))
    expect(library.save(scope, id, 2, body.replace("Meeting", "New name"), new Map())).toBe(3)
    expect(() => library.save(scope, id, 1, body, new Map())).toThrow("Conflict")
    expect(() => client({ action: "delete", id, revision: 1 })).toThrow("Conflict")
    client({ action: "delete", id, revision: 3 })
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
    const id = crypto.randomUUID()
    const record = {
      id,
      started: 1,
      ended: 2,
      profile: "p",
      title: "Review",
      archived: false,
      groups: [],
      count: 0,
      notes: { summary: "", decisions: ["Move to Thursday"], actions: [] },
    }
    db.save("a".repeat(64), id, 0, JSON.stringify({ record, parts: [] }), new Map())
    expect(libraryAction({ action: "list", search: "THURSDAY" })).toMatchObject([{ id }])
    expect(libraryAction({ action: "list", search: "Monday" })).toEqual([])
    const feed={action:"list",feed:true,search:"Thursday",filters:{from:1,until:2,status:"completed",hasAudio:false}}
    expect(libraryAction(feed,true)).toMatchObject([{id,scope:"a".repeat(64),seconds:.001,words:0}])
    expect(libraryAction({...feed,before:{started:1,id,scope:"a".repeat(64)}},true)).toEqual([])
    expect(libraryAction({...feed,filters:{from:2}},true)).toEqual([])
    const own = db.session("a".repeat(64), () => {})
    for (const [query, n] of [
      ["Review", 1],
      ["decisions", 0],
      ["Thursday", 1],
    ] as const) {
      expect(own({ action: "search", query, offset: 0 }).matches).toHaveLength(n)
      expect(libraryAction({ action: "list", search: query })).toHaveLength(n)
    }
    record.title = "ÉTÉ МИР ΑΘΗΝΑ"
    db.save("a".repeat(64), id, 1, JSON.stringify({ record, parts: [] }), new Map())
    for (const query of ["été", "мир", "αθηνα"]) {
      expect(own({ action: "search", query, offset: 0 }).matches).toHaveLength(1)
      expect(libraryAction({ action: "list", search: query })).toHaveLength(1)
    }
    const other = db.session("b".repeat(64), () => {})
    expect(other({ action: "search", offset: 0, query: "Thursday" }).matches).toEqual([])
  } finally {
    if (before === undefined) delete process.env.TRANSCRIBE_STATE_DIR
    else process.env.TRANSCRIBE_STATE_DIR = before
    db.close()
    rmSync(root, { recursive: true, force: true })
  }
})

test("Open in Kol preserves the collection and desktop exports media and full large documents", () => {
  const root = mkdtempSync(join(tmpdir(), "kol-shared-"))
  const before = process.env.TRANSCRIBE_STATE_DIR
  const db = new TranscriptLibrary(root)
  try {
    process.env.TRANSCRIBE_STATE_DIR = root
    expect(desktopCommand("darwin")).toBe("kol-cli")
    expect(desktopCommand("win32")).toBe("kol.exe")
    expect(desktopCommand("linux")).toBe("kol")
    const scope = "1".repeat(64),
      other = "2".repeat(64),
      id = crypto.randomUUID(),
      file = crypto.randomUUID()
    const record = {
      id,
      started: 100,
      ended: 101,
      profile: "p",
      title: "First",
      archived: false,
      groups: [],
      count: 202,
    }
    db.save(other, id, 0, JSON.stringify({ record, parts: [] }), new Map())
    const bytes = Buffer.from("fixture")
    const body = JSON.stringify({
      record: { ...record, title: "Second" },
      parts: [
        { meeting: id, seq: 1, kind: "audio", file, size: bytes.length, text: "Original recording" },
        ...Array.from({ length: 201 }, (_, n) => ({
          meeting: id,
          seq: n + 2,
          text: n ? "x".repeat(81000) : "x".repeat(4095) + "😀 near cutoff",
          kind: "speech",
        })),
      ],
    })
    db.save(scope, id, 0, body, new Map([[file, { mime: "audio/wav", bytes }]]))
    const opens: string[][] = []
    db.session(scope, (id, s) => opens.push([id, s]))({ action: "open", id })
    expect(opens).toEqual([[id, scope]])
    expect(() => libraryAction({ action: "get", id }, true)).toThrow("multiple collections")
    expect(() => libraryAction({ action: "get", id, scope: null }, true)).toThrow("Invalid collection")
    const get = { action: "get", id, scope }
    const page = libraryAction(get, true) as any
    expect(page.preview).toBeTrue()
    expect(page.record.title).toBe("Second")
    expect(page.parts[0].suffix).toBe("wav")
    expect(page.parts).toHaveLength(200)
    expect(page.parts[1].text).toBe("x".repeat(4095) + "…")
    expect((libraryAction({ ...get, offset: 1000 }, true) as any).offset).toBe(200)
    expect((libraryAction({ ...get, offset: 200 }, true) as any).parts).toHaveLength(2)
    expect((libraryAction(get) as any).parts[201].text.length).toBe(81000)
    const output = join(root, "export.json")
    const save = { id, scope, revision: 1, action: "export", confirmed: true, output }
    libraryAction(save, true)
    expect(readFileSync(output, "utf8") === body).toBeTrue()
    expect(() => libraryAction({ ...save, file }, true)).toThrow("confirm")
    expect(() => libraryAction({ ...save, file, replace: true, revision: 0 }, true)).toThrow("changed")
    expect(() => libraryAction({ ...save, file, replace: true, scope: other }, true)).toThrow("unavailable")
    expect(() => libraryAction({ ...save, replace: true })).toThrow("Invalid operation")
    libraryAction({ ...save, file, replace: true }, true)
    expect(readFileSync(output)).toEqual(bytes)
  } finally {
    if (before === undefined) delete process.env.TRANSCRIBE_STATE_DIR
    else process.env.TRANSCRIBE_STATE_DIR = before
    db.close()
    rmSync(root, { recursive: true, force: true })
  }
})
