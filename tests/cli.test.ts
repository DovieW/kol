import { beforeEach, afterEach, expect, spyOn, test } from "bun:test"
import { mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { tmpdir } from "node:os"
import { join } from "node:path"
import { runCli } from "../src/cli"
import { loadSettings, normalizeSettings, saveSettings } from "../src/config"
import { Library } from "../src/storage"
import { JobRunner } from "../src/job"
import * as providers from "../src/providers"
import { createRuns } from "../src/service"

let work: string, db: Library
const previous = process.env.TRANSCRIBE_CONFIG_DIR
beforeEach(() => {
  work = mkdtempSync(join(tmpdir(), "kol-cli-test-"))
  process.env.TRANSCRIBE_CONFIG_DIR = work
  db = new Library(join(work, "state"))
})
afterEach(() => {
  db.close()
  if (previous === undefined) delete process.env.TRANSCRIBE_CONFIG_DIR
  else process.env.TRANSCRIBE_CONFIG_DIR = previous
  rmSync(work, { recursive: true, force: true })
})

test("restart and resume validate all arguments before altering an edited run", async () => {
  const run = db.createRun(db.sourceFor("local", join(work, "missing.wav")), "test", normalizeSettings())
  const path = join(run.artifactDir, "transcript.txt")
  writeFileSync(path, "Edited")
  db.updateRun(run.id, { status: "completed" })
  const log = spyOn(console, "log").mockImplementation(() => {})
  try {
    for (const cmd of ["restart", "resume"]) {
      expect(await runCli([cmd, run.id, "--help"], db)).toBe(0)
      expect(log.mock.calls.at(-1)?.[0]).toContain("Microsoft MAI-Transcribe-2 speaker labels")
      await expect(runCli([cmd, run.id, "--provider", "openai"], db)).rejects.toThrow("no options")
      expect(db.requireRun(run.id).status).toBe("completed")
      expect(readFileSync(path, "utf8")).toBe("Edited")
    }
  } finally {
    log.mockRestore()
  }
})

test("comparison refuses ambiguous paths and old results, ignoring the saved caption account", async () => {
  const left = join(work, "left.txt"),
    right = join(work, "right.txt")
  writeFileSync(left, "left")
  writeFileSync(right, "right")
  const run = db.createRun(db.sourceFor("local", join(work, "missing.wav")), left, normalizeSettings())
  writeFileSync(join(run.artifactDir, "transcript.txt"), "Old report")
  db.updateRun(run.id, { status: "completed" })
  saveSettings(
    normalizeSettings({
      provider: "youtube-transcript",
      access: "mods",
      cleanup: true,
      rewriteProvider: "groq",
      rewriteModel: "writer",
    }),
  )
  const send = spyOn(providers, "compareTranscripts").mockResolvedValue("ok")
  try {
    await expect(runCli(["compare", left, right], db)).rejects.toThrow("Ambiguous")
    db.updateRun(run.id, { status: "failed" })
    await expect(runCli(["compare", run.id, right], db)).rejects.toThrow("completed")
    expect(send).not.toHaveBeenCalled()
    const other = join(work, "other.txt")
    writeFileSync(other, "other")
    expect(await runCli(["compare", other, right], db)).toBe(0)
    expect(send.mock.calls[0]?.[1]).toBe("other")
    expect(send.mock.calls[0]?.[5]?.rewriteModel).toBe("gpt-6-luna")
    expect(send.mock.calls[0]?.[5]?.rewriteProvider).toBeUndefined()
  } finally {
    send.mockRestore()
  }
})

test("a failed run preserves defaults and prompts stay with their task and provider", async () => {
  const input = join(work, "recording.wav")
  const original = normalizeSettings({
    access: "mods",
    provider: "youtube-transcript",
    cleanup: true,
    rewriteProvider: "groq",
    rewriteModel: "writer",
    prompt: "Caption instructions",
  })
  saveSettings(original)
  const processRun = spyOn(JobRunner.prototype, "run").mockImplementation(async (id) =>
    db.updateRun(id, { status: "completed" }),
  )
  try {
    await expect(
      runCli(["run", input, "--provider", "groq", "--access", "local", "--no-cleanup"], db),
    ).rejects.toThrow("not found")
    writeFileSync(input, "media")
    await expect(runCli(["run", input, "--cleanup"], db)).rejects.toThrow("YouTube URL")
    expect(loadSettings()).toEqual(original)
    expect(db.listRuns()).toHaveLength(0)
    expect(await runCli(["run", input, "--provider", "groq", "--access", "local", "--no-cleanup"], db)).toBe(
      0,
    )
    expect(db.listRuns()[0]?.settings).toMatchObject({ prompt: "", cleanup: false, access: "local" })
    saveSettings({ ...loadSettings(), prompt: "old prompt" })
    await runCli(["run", input, "--name", "fresh", "--no-prompt"], db)
    expect(db.requireRun("fresh").settings.prompt).toBe("")
  } finally {
    processRun.mockRestore()
  }
})

test("a changed playlist with a later conflict publishes no partial drafts or duplicate rows", async () => {
  const url = "https://example.invalid/list"
  const playlist = (names: string[]) => ({
    kind: "playlist" as const,
    locator: url,
    title: "show",
    fingerprint: "1",
    playlistId: "1",
    entries: names.map((title, position) => ({
      title,
      position,
      videoId: title,
      locator: url + "/" + title,
    })),
  })
  const sample = playlist(["one", "two", "three"])
  const create = (name: string, inspected = sample) =>
    createRuns(db, url, name, normalizeSettings(), { inspected })
  await create("A")
  const folders = () => readdirSync(join(db.root, "sources")).sort()
  const before = folders()
  await expect(create("A", playlist(["new", "two", "three"]))).rejects.toThrow("already exists")
  expect(folders()).toEqual(before)
  expect(db.listRuns()).toHaveLength(3)
  await create("B")
  const source = db.listSources().find((v) => v.kind === "playlist")!
  expect(db.listRunsForSource(source.id)).toHaveLength(6)
  expect(db.listSources().some((v) => v.title === "new")).toBeFalse()
})
