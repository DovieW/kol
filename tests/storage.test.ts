import { afterEach, describe, expect, test } from "bun:test"
import { existsSync, mkdirSync, readFileSync, renameSync, rmSync, statSync, symlinkSync, writeFileSync } from "node:fs"
import { join } from "node:path"
import { normalizeSettings } from "../src/config"
import { nextAvailableRunName } from "../src/service"
import { expandUserPath } from "../src/paths"
import { tmpdir } from "node:os"
import { Library } from "../src/storage"

const roots: string[] = []
function temporary(): string { const path = join(tmpdir(), `transcribe-test-${crypto.randomUUID()}`); mkdirSync(path, { recursive: true, mode:0o700 }); roots.push(path); return path }
afterEach(() => { for (const root of roots.splice(0)) rmSync(root, { recursive: true, force: true }) })

describe("library", () => {
  test("reopening a file job preserves opaque Mods IDs and model selection", () => {
    const root = temporary()
    const settings = normalizeSettings({
      access:"mods", provider:"custom-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", model:"vendor/קול",
      rewriteProvider:"custom-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", rewriteModel:"custom/text",
    })
    const initial = new Library(root)
    const run = initial.createRun(initial.sourceFor("local","media.wav"),"sample",settings)
    initial.close()
    const reopened = new Library(root)
    try {
      expect(reopened.requireRun(run.id).settings).toEqual(settings)
    } finally { reopened.close() }
  })
  test("automatic manifest import runs once; explicit migration can rescan later", () => {
    const library = new Library(temporary())
    const seed = (id:string) => {
      const dir = join(library.root,"sources",id)
      mkdirSync(dir,{recursive:true})
      writeFileSync(join(dir,"run.json"),JSON.stringify({source:id,provider:"groq"}))
    }
    try {
      seed("first")
      library.discoverLegacy()
      expect(library.listRuns().map(r=>r.name)).toEqual(["first"])
      seed("second")
      library.discoverLegacy()
      expect(library.listRuns()).toHaveLength(1)
      expect(library.migrateLegacy().runs).toBe(1)
      expect(library.listRuns().map(r=>r.name).sort()).toEqual(["first","second"])
    } finally { library.close() }
  })
  test("first upgrade of a stopped v2 job installs ownership tracking before recovery", () => {
    const root = temporary()
    const old = new Library(root)
    const run = old.createRun(old.sourceFor("local","media.wav"),"unfinished",normalizeSettings())
    old.updateRun(run.id,{status:"preparing"})
    old.db.run("DROP TABLE run_owners")
    old.close()
    const current = new Library(root)
    try {
      expect(current.requireRun(run.id).status).toBe("paused")
      const release = current.claim(run.id)
      expect(current.isOwned(run.id)).toBe(true)
      release()
    } finally { current.close() }
  })
  test.if(process.platform !== "win32")("refuses to write through or delete a linked run directory", () => {
    const root = temporary(), other = temporary()
    const library = new Library(root)
    try {
      const run = library.createRun(library.sourceFor("local","media.wav"),"guarded",normalizeSettings())
      const folder = join(root,"sources",run.sourceId,"runs")
      const moved = join(other,"runs")
      renameSync(folder,moved)
      symlinkSync(moved,folder,"dir")
      expect(() => library.writableRun(run.id)).toThrow(/link/)
      expect(() => library.deleteRun(run.id)).toThrow(/link/)
      expect(existsSync(join(moved,run.id,"run.json"))).toBe(true)
      expect(library.requireRun(run.id).status).toBe("draft")
    } finally { library.close() }
  })
  test("a second client leaves live runs alone, but a lost owner requires deliberate resume", () => {
    const root = temporary()
    const gui = new Library(root)
    try {
      const run = gui.createRun(gui.sourceFor("local","/tmp/draft.wav"),"draft",normalizeSettings())
      const release = gui.claim(run.id)
      gui.updateRun(run.id,{status:"transcribing"})
      gui.setChunks(run.id,[{path:"test",position:0,startSeconds:0,durationSeconds:2,status:"active"}])
      expect(gui.progressGroups(run.id)).toEqual([{status:"active",count:1,durationSeconds:2}])
      const cli = new Library(root)
      try { expect(cli.requireRun(run.id).status).toBe("transcribing") } finally { cli.close() }
      release()
      const reopened = new Library(root)
      try {
        expect(reopened.requireRun(run.id).status).toBe("paused")
        expect(reopened.requireRun(run.id).error).toContain("billed")
        expect(reopened.listChunks(run.id)[0]?.status).toBe("failed")
      } finally { reopened.close() }
    } finally { gui.close() }
  })
  test("references treat SQL wildcards as literal names", () => {
    const library = new Library(temporary())
    try {
      const source = library.sourceFor("local","/tmp/named.wav")
      const run = library.createRun(source,"normal",normalizeSettings())
      expect(library.runByReference("%")).toBeNull()
      expect(library.sourceById("_")).toBeNull()
      expect(library.runByReference(run.id.slice(0,12))?.id).toBe(run.id)
    } finally { library.close() }
  })
  test("GUI and terminal cannot charge for or delete the same job at once", () => {
    const root = temporary()
    const gui = new Library(root), cli = new Library(root)
    try {
      const run = gui.createRun(gui.sourceFor("local", "/tmp/source.wav"), "single owner", normalizeSettings())
      const release = gui.claim(run.id)
      expect(() => cli.claim(run.id)).toThrow("already active")
      expect(() => cli.deleteRun(run.id)).toThrow("already active")
      expect(existsSync(run.artifactDir)).toBe(true)
      release()
      const next = cli.claim(run.id)
      release()
      expect(gui.isOwned(run.id)).toBe(true)
      next()
      expect(gui.isOwned(run.id)).toBe(false)
    } finally { gui.close(); cli.close() }
  })

  test("exports TXT and JSON to home paths and rejects empty paths or directories", () => {
    const root = temporary(), home = join(root,"home")
    const library = new Library(join(root, "state"))
    const source = library.sourceFor("local", "/tmp/example.m4a", "Example")
    const run = library.createRun(source, "export", normalizeSettings())
    library.updateRun(run.id, { status: "completed" })
    writeFileSync(join(run.artifactDir, "transcript.txt"), "hello\n")
    writeFileSync(join(run.artifactDir, "transcript.json"), JSON.stringify({ text: "hello" }))
    try {
      for (const format of ["txt", "json"] as const) {
        const destination = join(root, "home", "Downloads", `one.${format}`)
        const expanded = expandUserPath(`~/Downloads/one.${format}`, home)
        expect(expanded).toBe(destination)
        expect(library.exportRun(run.id, format, " " + expanded + " ")).toBe(destination)
        writeFileSync(destination, "keep me")
        expect(() => library.exportRun(run.id, format, expanded)).toThrow("already exists")
        expect(readFileSync(destination,"utf8")).toBe("keep me")
        expect(library.exportRun(run.id, format, expanded, true)).toBe(destination)
        expect(readFileSync(destination, "utf8")).toBe(readFileSync(join(run.artifactDir, `transcript.${format}`), "utf8"))
      }
      expect(existsSync(join(root, "~"))).toBe(false)
      expect(() => library.exportRun(run.id, "txt", "  ")).toThrow("Enter an export file path.")
      expect(() => library.exportRun(run.id, "txt", join(home,"Downloads"))).toThrow("not a directory")
    } finally { library.close() }
  })

  test("chooses a stable suffix for repeated quick runs", () => {
    expect(nextAvailableRunName("meeting — gpt-4o-transcribe", ["meeting — gpt-4o-transcribe", "meeting — gpt-4o-transcribe (2)"])).toBe("meeting — gpt-4o-transcribe (3)")
  })

  test("creates, resolves, renames, duplicates, and deletes runs", () => {
    const library = new Library(temporary())
    expect(statSync(join(library.root, "library.sqlite3")).mode & 0o777).toBe(0o600)
    const source = library.sourceFor("local", "/tmp/example.m4a", "Example")
    const run = library.createRun(source, "first", normalizeSettings())
    expect(library.runByReference(run.id.slice(0, 12))?.name).toBe("first")
    expect(library.updateRun(run.id, { name: "renamed" }).name).toBe("renamed")
    const duplicate = library.duplicateRun(run.id, "second")
    expect(duplicate.settings).toEqual(run.settings)
    library.deleteRun(duplicate.id)
    expect(library.runByReference(duplicate.id)).toBeNull()
    library.close()
  })

  test("imports legacy manifests idempotently", () => {
    const root = temporary(), legacy = join(root, "legacy", "source", "runs", "groq-v3")
    mkdirSync(legacy, { recursive: true })
    writeFileSync(join(legacy, "run.json"), JSON.stringify({ source: "/tmp/source.m4a", provider: "groq", model: "whisper-large-v3", language: "en", chunk_seconds: 200 }))
    writeFileSync(join(legacy, "transcript.txt"), "hello\n")
    const library = new Library(join(root, "state"))
    expect(library.migrateLegacy([join(root, "legacy")])).toEqual({ sources: 1, runs: 1 })
    expect(library.migrateLegacy([join(root, "legacy")])).toEqual({ sources: 0, runs: 0 })
    expect(library.listRuns()[0]?.status).toBe("completed")
    expect(library.listRuns()[0]?.model).toBe("whisper-large-v3")
    const restored = library.listRuns()[0]!
    expect(restored.artifactDir).not.toBe(legacy)
    expect(readFileSync(join(restored.artifactDir, "transcript.txt"), "utf8")).toBe("hello\n")
    library.updateRun(restored.id,{name:"renamed"})
    library.deleteRun(restored.id)
    expect(readFileSync(join(legacy, "transcript.txt"), "utf8")).toBe("hello\n")
    expect(JSON.parse(readFileSync(join(legacy, "run.json"),"utf8")).name).toBeUndefined()
    expect(library.migrateLegacy([join(root, "legacy")]).runs).toBe(0)
    library.close()
  })
})
