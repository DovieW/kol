import { afterEach, beforeEach, expect, spyOn, test } from "bun:test"
import { existsSync, linkSync, mkdirSync, rmSync, writeFileSync } from "node:fs"
import { join } from "node:path"
import { execFileSync } from "node:child_process"
import * as processTools from "../src/process"
import * as media from "../src/media"
import * as providers from "../src/providers"
import { JobRunner } from "../src/job"
import { inspectInput, prepareAudio } from "../src/media"
import { createRuns, suggestedRunName } from "../src/service"
import { Library } from "../src/storage"
import { loadSettings, normalizeSettings } from "../src/config"
import { runCli } from "../src/cli"

const root = join("/tmp", `transcribe-media-${crypto.randomUUID()}`)
beforeEach(() => { mkdirSync(root, { recursive: true }) })
afterEach(() => rmSync(root, { recursive: true, force: true }))

test("conflicting CLI options cannot substitute a different provider or overwrite defaults", async () => {
  const saved = process.env.TRANSCRIBE_CONFIG_DIR
  const config = join(root,"config")
  process.env.TRANSCRIBE_CONFIG_DIR = config
  const library = new Library(join(root,"work"))
  try {
    for (const flags of [
      ["--provider","groq","--diarize"], ["--diarize","--provider","groq"],
      ["--provider","groq","--cleanup"], ["--cleanup","--provider","groq"],
      ["--provider","openai","--model","gpt-transcribe","--diarize"],
    ]) {
      await expect(runCli(["run",join(root,"unavailable.wav"),...flags],library)).rejects.toThrow(/diariz|cleanup/i)
    }
    expect(existsSync(config)).toBeFalse()
    expect(library.listRuns()).toHaveLength(0)
    const incompatible = normalizeSettings({provider:"groq",diarize:true})
    expect(incompatible.provider).toBe("groq")
    for (const [provider, model] of [["microsoft","MAI-Transcribe-2"]] as const) {
      await expect(runCli(["run",join(root,"unavailable.wav"),"--diarize","--provider",provider],library))
        .rejects.toThrow("Media file not found")
      expect(existsSync(config)).toBeFalse()
      expect(loadSettings().diarize).toBeFalse()
      const settings = normalizeSettings({provider,model,diarize:true})
      expect(suggestedRunName("source.wav",settings)).toBe(`source — ${model}`)
    }
  } finally {
    library.close()
    if (saved === undefined) delete process.env.TRANSCRIBE_CONFIG_DIR
    else process.env.TRANSCRIBE_CONFIG_DIR = saved
  }
})

test("pausing a playlist stops after the current item without reporting a nonexistent export", async () => {
  const saved = process.env.TRANSCRIBE_CONFIG_DIR
  process.env.TRANSCRIBE_CONFIG_DIR = join(root,"config")
  const library = new Library(join(root,"work"))
  const output = spyOn(console,"log").mockImplementation(() => {})
  const status = spyOn(console,"error").mockImplementation(() => {})
  const command = spyOn(processTools,"command").mockImplementation(async (args,options) => {
    if (args.includes("--flat-playlist")) return JSON.stringify({id:"set",entries:[{id:"first"},{id:"second"}]})
    if (!args.includes("--write-subs")) throw new Error("Unexpected media command")
    process.emit("SIGINT","SIGINT")
    expect(options?.signal?.aborted).toBe(true)
    throw new Error("download paused")
  })
  try {
    const code = await runCli(["run","https://example.invalid/list","--provider","youtube-transcript","--no-cleanup"],library)
    expect(code).toBe(130)
    expect(command).toHaveBeenCalledTimes(2)
    expect(output).not.toHaveBeenCalled()
    expect(status.mock.calls.at(-1)?.[0]).toContain("Resume with transcribe resume")
    expect(library.listRuns().map(r=>r.status).sort()).toEqual(["draft","paused"])
    const paused = library.listRuns().find(run=>run.status==="paused")!
    for (const action of ["resume","restart"])
      expect(await runCli([action,paused.id],library)).toBe(130)
  } finally {
    command.mockRestore(); output.mockRestore(); status.mockRestore(); library.close()
    if (saved === undefined) delete process.env.TRANSCRIBE_CONFIG_DIR
    else process.env.TRANSCRIBE_CONFIG_DIR = saved
  }
})

test("subtitle attempts never reuse stale captions", async () => {
  writeFileSync(join(root,"subtitle.en.vtt"),"old content")
  const cmd = spyOn(processTools,"command").mockResolvedValue("")
  try {
    await expect(media.downloadYoutubeSubtitles("https://example.invalid/",root)).rejects.toThrow("No English")
    cmd.mockImplementation(async args => {
      writeFileSync(args[args.indexOf("-o")+1]+".en.vtt","WEBVTT\n\nnew content\n")
      return ""
    })
    expect(await media.downloadYoutubeSubtitles("https://example.invalid/",root)).toBe("new content")
  } finally { cmd.mockRestore() }
})

test.if(Boolean(Bun.which("ffmpeg") && Bun.which("ffprobe")))("real encoder, private audio retention, and restart without stale chunks", async () => {
  const library = new Library(join(root,"state"))
  const path = join(root,"generated.wav")
  function generate(seconds:number) {
    execFileSync("ffmpeg",["-nostdin","-y","-v","error","-f","lavfi","-i","sine=frequency=500:duration="+seconds,path])
  }
  const upload = spyOn(providers,"transcribeChunk").mockResolvedValue({text:"test",segments:[],usage:{},raw:{}})
  try {
    generate(11)
    const run = library.createRun(library.sourceFor("local",path),"recording",normalizeSettings({chunkSeconds:10}))
    const runner = new JobRunner(library,undefined,{handleSignals:false})
    expect((await runner.run(run.id)).status).toBe("completed")
    expect(upload).toHaveBeenCalledTimes(2)
    expect(existsSync(join(run.artifactDir,"prepared"))).toBeFalse()
    expect(existsSync(join(run.artifactDir,"chunks"))).toBeFalse()
    generate(1)
    expect((await runner.restart(run.id)).status).toBe("completed")
    expect(upload).toHaveBeenCalledTimes(3)
    expect(library.listChunks(run.id)).toHaveLength(1)
    expect(existsSync(path)).toBeTrue()
  } finally { upload.mockRestore(); library.close() }
})

test("directories are rejected before runs, cache files, or ffmpeg preparation", async () => {
  await expect(inspectInput(root)).rejects.toThrow("Choose a media file")
  const library = new Library(join(root, "state"))
  try {
    await expect(createRuns(library, root, undefined, normalizeSettings())).rejects.toThrow("not a directory")
    expect(library.listRuns()).toEqual([])
    expect(library.listSources()).toEqual([])
    await expect(prepareAudio(root, "local", join(root, "audio-cache"))).rejects.toThrow("Choose a media file")
    expect(existsSync(join(root, "audio-cache"))).toBeFalse()
    const path = join(root, "recording.m4a")
    writeFileSync(path, "media")
    expect((await inspectInput(path)).locator).toBe(path)
  } finally { library.close() }
})


test("linked files cannot be reused as prepared audio", async () => {
  const input = join(root,"input.wav"), cache = join(root,"cache")
  mkdirSync(cache)
  writeFileSync(input,"fixture")
  linkSync(input,join(cache,"source.mp3"))
  await expect(prepareAudio(input,"local",cache)).rejects.toThrow("Invalid prepared audio file")
  expect(await Bun.file(input).text()).toBe("fixture")
})

test("concurrent runs share preparation and only publish complete audio", async () => {
  mkdirSync(root, { recursive: true })
  const input = join(root, "input.wav"), cache = join(root, "cache")
  writeFileSync(input, "audio")
  let finish!: () => void, calls = 0
  const command = spyOn(processTools, "command").mockImplementation(async (args) => {
    calls++
    const target = args.at(-1)!
    writeFileSync(target, "partial")
    await new Promise<void>((resolve) => { finish = resolve })
    writeFileSync(target, "completed audio")
    return ""
  })
  try {
    const first = prepareAudio(input, "local", cache), second = prepareAudio(input, "local", cache)
    expect(calls).toBe(1)
    expect(existsSync(join(cache, "source.mp3"))).toBe(false)
    finish()
    const paths = await Promise.all([first, second])
    expect(paths[0]).toBe(paths[1])
    expect(await Bun.file(paths[0]!).text()).toBe("completed audio")
  } finally { command.mockRestore() }
})

test("pausing during preparation prevents chunk uploads and keeps the run resumable", async () => {
  mkdirSync(root, { recursive: true })
  const library = new Library(join(root, "state"))
  const source = library.sourceFor("local", "/tmp/input.wav", "Example")
  const run = library.createRun(source, "pause test", normalizeSettings())
  let finish!: (value: string) => void
  const prepare = spyOn(media, "prepareAudio").mockImplementation(() => new Promise<string>((resolve) => { finish = resolve }))
  const chunks = spyOn(media, "createChunks").mockResolvedValue([])
  try {
    const runner = new JobRunner(library, () => {}, { handleSignals: false })
    const result = runner.run(run.id)
    runner.requestPause(); finish("/tmp/prepared.mp3")
    expect((await result).status).toBe("paused")
    expect(chunks).not.toHaveBeenCalled()
    expect(library.requireRun(run.id).status).toBe("paused")
  } finally { prepare.mockRestore(); chunks.mockRestore(); library.close() }
})

test("an interrupted encoder cannot leave a partial, reusable chunk", async () => {
  const chunks = join(root, "chunks")
  const cmd = spyOn(processTools, "command").mockImplementation(async args => {
    if (args[0] === "ffprobe") return "12"
    writeFileSync(args.at(-1)!, "partial")
    throw new Error("interrupted")
  })
  try {
    await expect(media.createChunks("test.wav",chunks,normalizeSettings())).rejects.toThrow("interrupted")
    expect(existsSync(join(chunks,"chunk-00001.mp3"))).toBe(false)
  } finally { cmd.mockRestore() }
})

test("a stale chunk path blocks the entire resumed run before any upload", async () => {
  const library = new Library(join(root, "work"))
  const run = library.createRun(library.sourceFor("local", join(root,"source.wav")), "paused", normalizeSettings())
  const chunks = join(run.artifactDir,"chunks")
  mkdirSync(chunks)
  const paths = [join(chunks,"chunk-00001.mp3"),join(root,"chunk-00002.mp3")]
  for (const path of paths) writeFileSync(path,"fixture")
  library.setChunks(run.id,paths.map((path,position) => ({
    position, path, startSeconds:position*5,durationSeconds:5,status:"pending",
  })))
  const upload = spyOn(providers,"transcribeChunk").mockRejectedValue(new Error("unexpected upload"))
  try {
    const runner = new JobRunner(library,undefined,{handleSignals:false})
    await expect(runner.run(run.id)).rejects.toThrow("Chunk 2 is missing or invalid")
    expect(upload).not.toHaveBeenCalled()
    expect(library.requireRun(run.id).status).toBe("failed")
    expect(paths.every(path => existsSync(path))).toBeTrue()
  } finally { upload.mockRestore(); library.close() }
})

test("resuming uses pending chunks without re-reading the source or re-paying for successes", async () => {
  const library = new Library(join(root, "work"))
  const run = library.createRun(library.sourceFor("local", join(root,"unavailable.wav")), "suspended", normalizeSettings())
  const chunks = join(run.artifactDir,"chunks")
  mkdirSync(chunks)
  const pending = join(chunks,"chunk-00002.mp3")
  writeFileSync(pending,"second")
  library.setChunks(run.id,[0,1].map(position => ({
    position, path:position ? pending : join(chunks,"chunk-00001.mp3"),
    startSeconds:position*5,durationSeconds:5,status:"pending",
  })))
  library.updateChunk(library.listChunks(run.id)[0]!.id,{status:"completed",text:"first"})
  const upload = spyOn(providers,"transcribeChunk").mockResolvedValue({text:"second",segments:[],usage:{},raw:{}})
  try {
    const runner = new JobRunner(library,undefined,{handleSignals:false})
    expect((await runner.run(run.id)).status).toBe("completed")
    expect(upload).toHaveBeenCalledTimes(1)
    expect(upload.mock.calls[0]![0]).toBe(pending)
    expect((await Bun.file(join(run.artifactDir,"transcript.txt")).text()).trim()).toBe("first\n\nsecond")
    expect(existsSync(pending)).toBeFalse()
  } finally { upload.mockRestore(); library.close() }
})

test("subtitle blocks retain numeric and NOTE-prefixed speech and exclude metadata", () => {
  const raw = "WEBVTT\nKind: captions\nLanguage: en\n\nNOTE test\nnot speech\n\n5\n00:00:01.000 --> 00:00:03.000\n2026\n\n00:00:04.000 --> 00:00:05.000 align:start\nNOTES for <b>Tom</b> &amp; Sue"
  expect(media.captionText(raw)).toBe("2026\nNOTES for Tom & Sue")
})

test("overlap never adds a wholly redundant tail, and a shared word is merged", async () => {
  let length = 9.2
  const cmd = spyOn(processTools,"command").mockImplementation(async args => {
    if (args[0] === "ffprobe") return String(length)
    writeFileSync(args.at(-1)!, "encoded")
    return ""
  })
  const db = new Library(join(root,"state"))
  const settings = normalizeSettings({chunkSeconds:10, chunkOverlapSeconds:2})
  const upload = spyOn(providers,"transcribeChunk").mockImplementation(async path => ({
    text:path.endsWith("00001.mp3") ? "Opening remarks" : "remarks continue",
    segments:path.endsWith("00001.mp3")
      ? [{start:0,end:10,speaker:"A",text:"Opening remarks"}]
      : [{start:0,end:2,speaker:"A",text:"remarks"}, {start:2,end:5,speaker:"B",text:"continue"}],
    usage:{seconds:9}, raw:{},
  }))
  try {
    expect(await media.createChunks("sample",join(root,"chunks"),settings)).toHaveLength(1)
    length = 17
    const path = join(root,"speech.wav")
    writeFileSync(path,"local")
    const run = db.createRun(db.sourceFor("local",path),"speech",settings)
    await new JobRunner(db).run(run.id)
    expect(upload).toHaveBeenCalledTimes(2)
    expect(await Bun.file(join(run.artifactDir,"transcript.txt")).text()).toBe("Opening remarks\n\ncontinue\n")
    const doc = await Bun.file(join(run.artifactDir, "transcript.json")).json()
    expect(doc.segments).toEqual([{start:0,end:10,speaker:"A",text:"Opening remarks"},
      {start:10,end:13,speaker:"B",text:"continue"}])
    expect(doc.usage.seconds).toBe(18)
  } finally { cmd.mockRestore(); upload.mockRestore(); db.close() }
})

test("silent audio cannot create a completed, empty transcript or silently retry a paid upload", async () => {
  const db = new Library(join(root,"state"))
  const run = db.createRun(db.sourceFor("local",join(root,"input.wav")),"silence",normalizeSettings())
  db.setChunks(run.id,[{path:"none",position:0,durationSeconds:2,startSeconds:0,status:"completed"}])
  db.updateChunk(db.listChunks(run.id)[0]!.id, {text:"  "})
  try {
    await expect(new JobRunner(db).run(run.id)).rejects.toThrow("No speech")
    expect(db.requireRun(run.id).status).toBe("failed")
    expect(() => db.exportRun(run.id,"txt",join(root,"copy"))).toThrow("not completed")
  } finally {db.close()}
})
