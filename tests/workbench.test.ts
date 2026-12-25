import { afterEach, beforeEach, expect, spyOn, test } from "bun:test"
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { join } from "node:path"
import { tmpdir } from "node:os"
import { DEFAULT_SETTINGS, loadSettings, saveSettings } from "../src/config"
import { Library } from "../src/storage"
import { Workbench } from "../src/workbench"
import * as bridge from "../src/mods"
import * as tools from "../src/process"
import type { RunRecord } from "../src/types"

let work: string, db: Library, ui: Workbench
const original = process.env.TRANSCRIBE_CONFIG_DIR
beforeEach(() => {
  work = mkdtempSync(join(tmpdir(),"kol-workbench-"))
  process.env.TRANSCRIBE_CONFIG_DIR = work
  db = new Library(join(work,"state"))
  ui = new Workbench(db,()=>{})
})
afterEach(async () => {
  await ui.close()
  db.close()
  if (original) process.env.TRANSCRIBE_CONFIG_DIR = original
  else delete process.env.TRANSCRIBE_CONFIG_DIR
  rmSync(work,{recursive:true,force:true})
})
test("local comparison needs no provider and marks exact edits", async () => {
  const firstPath=join(work,"a.txt"), secondPath=join(work,"b.txt")
  writeFileSync(firstPath,"one red fox")
  writeFileSync(secondPath,"one blue fox")
  expect(await ui.dispatch("compare",{firstPath,secondPath,confirmed:true,local:true})).toBe("one [-red-]{+blue+} fox")
  await expect(ui.dispatch("create",{input:"https://example.test",settings:DEFAULT_SETTINGS,token:"expired"})).rejects.toThrow("Preview")
})
test("File and YouTube remember separate settings and reject the other form's input", async () => {
  saveSettings({...DEFAULT_SETTINGS,language:"en"})
  const initial = async (kind:string) => (await ui.dispatch("init",{detailOnly:true,kind}) as {settings:typeof DEFAULT_SETTINGS}).settings
  expect((await initial("file")).language).toBe("en")
  await ui.dispatch("settings",{kind:"youtube",settings:{...DEFAULT_SETTINGS,language:"he"}})
  const input = join(work,"http-voice-note.wav")
  writeFileSync(input,"media")
  await ui.dispatch("create",{kind:"file",input,settings:{...DEFAULT_SETTINGS,language:"es"}})
  expect((await initial("file")).language).toBe("es")
  expect((await initial("youtube")).language).toBe("he")
  expect(loadSettings().language).toBe("en")
  const id=db.listRuns()[0]!.id
  await expect(ui.dispatch("start",{id,confirmed:true,files:false})).rejects.toThrow("Features")
  await expect(ui.dispatch("preview",{input:"https://youtube.com.example.invalid/watch?v=1"})).rejects.toThrow("YouTube")
  await expect(ui.dispatch("create",{input,kind:"youtube"})).rejects.toThrow("source")
  await expect(ui.dispatch("create",{input:"https://youtu.be/a",kind:"file"})).rejects.toThrow("source")
  await expect(ui.dispatch("create",{input:"https://youtu.be/a",kind:"youtube"})).rejects.toThrow("Preview")
})
test("desktop drafts, alternate runs, original JSON, TXT edits, stale edits and explicit deletion", async () => {
  const input = join(work,"media.wav")
  writeFileSync(input,"local fixture")
  await ui.dispatch("create",{input,settings:DEFAULT_SETTINGS,name:"First"})
  const first = db.listRuns()[0]!
  expect(first.status).toBe("draft")
  const id = first.id
  await expect(ui.dispatch("start",{id})).rejects.toThrow("Confirm")
  await ui.dispatch("duplicate",{id,name:"Alt"})
  expect(db.listRuns().length).toBe(2)
  await ui.dispatch("rename",{id,name:"Renamed"})
  expect(db.requireRun(id).name).toBe("Renamed")
  writeFileSync(join(first.artifactDir,"transcript.txt"),"before")
  writeFileSync(join(first.artifactDir,"transcript.json"),"{}")
  db.updateRun(id,{status:"completed"})
  const before = await ui.dispatch("detail",{id}) as {revision:string}
  await ui.dispatch("edit",{id,content:"after",revision:before.revision})
  await expect(ui.dispatch("edit",{id,content:"lost update",revision:before.revision})).rejects.toThrow("changed elsewhere")
  for (const format of ["txt","json"]) {
    const output = join(work,"export." + format)
    await ui.dispatch("export",{id,format,output,confirmed:true})
    expect(readFileSync(output,"utf8")).toBe(format === "txt" ? "after" : "{}")
  }
  expect(await ui.dispatch("list",{search:"Renam"})).toMatchObject({count:1})
  await expect(ui.dispatch("delete",{id})).rejects.toThrow("Confirm")
  await ui.dispatch("delete",{id,confirmed:true})
  expect(db.listRuns().length).toBe(1)
  expect(readFileSync(input,"utf8")).toBe("local fixture")
})
test("limiting queued uploads, stopping and shutting down preserve unstarted drafts", async () => {
  const source = db.sourceFor("local",join(work,"file"))
  const runs = [1,2,3,4].map(i=>db.createRun(source,"job "+i,DEFAULT_SETTINGS))
  const started:string[] = []
  ui = new Workbench(db,()=>{},()=>{
    let done: (run:RunRecord)=>void
    let current: RunRecord
    const run = (id:string) => new Promise<RunRecord>(resolve=>{
      started.push(id)
      current = db.requireRun(id)
      done = resolve
    })
    return {run,restart:run,requestPause:()=>done(db.updateRun(current.id,{status:"paused"}))}
  })
  for (const run of runs) await ui.dispatch("start",{id:run.id,confirmed:true})
  expect(ui.active).toBe(4)
  expect(ui.jobs().map(j=>j.kind)).toEqual(["file","file","file","file"])
  expect(started).toHaveLength(2)
  await ui.dispatch("pauseAll",{})
  await ui.close()
  expect(started).toHaveLength(2)
  expect(db.listRuns().filter(r=>r.status === "draft")).toHaveLength(2)
  await expect(ui.dispatch("list",{})).rejects.toThrow("closing")
})

test("Library separates drafts and finished files from YouTube before paging, without exposing paths",async()=>{
  const source=db.sourceFor("local",join(work,"example.wav"))
  const run=db.createRun(source,"Public speaking",DEFAULT_SETTINGS)
  db.createRun(source,"Draft",DEFAULT_SETTINGS)
  db.setChunks(run.id,[{position:0,startSeconds:0,durationSeconds:2,status:"completed",path:"private"}])
  db.db.run("UPDATE chunks SET text=? WHERE run_id=?",["A beautiful evening",run.id])
  const youtube=db.sourceFor("youtube","https://www.youtube.com/watch?v=example","Example")
  const clip=db.createRun(youtube,"Example video",DEFAULT_SETTINGS)
  const files = (search="",offset=0) => ui.dispatch("libraryFiles",{kind:"file",search,offset})
  expect(await files()).toHaveLength(2)
  const feedArgs={kind:"file",feed:true,filters:{secondsMin:2,wordsMin:3,model:run.model.toUpperCase()}}
  const page=await ui.dispatch("libraryFiles",feedArgs)
  expect(page).toMatchObject([{id:run.id,seconds:2,words:3,provider:run.provider}])
  expect(JSON.stringify(page)).not.toContain(work)
  expect(await ui.dispatch("libraryFiles",{...feedArgs,before:{id:run.id,started:Date.parse(run.createdAt)}})).toEqual([])
  expect(await ui.dispatch("libraryFiles",{...feedArgs,filters:{wordsMin:4}})).toEqual([])
  expect(await ui.dispatch("libraryFiles",{kind:"youtube"})).toEqual([expect.objectContaining({id:clip.id,status:"draft"})])
  await expect(ui.dispatch("libraryFiles",{})).rejects.toThrow("Files or YouTube")
  db.updateRun(run.id,{status:"completed"})
  const found=await files("BEAUTIFUL")
  expect(found).toEqual([{id:run.id,status:"completed",title:expect.stringContaining("Public speaking"),started:Date.parse(run.createdAt)}])
  expect(JSON.stringify(found)).not.toContain(work)
  expect(await files("example",1)).toHaveLength(1)
  expect(await files("speaking")).toEqual(found)
  expect(await files("example")).toHaveLength(2)
  expect(await files("missing")).toEqual([])
  expect(await ui.dispatch("completed",{files:false})).toEqual([])
  expect(await ui.dispatch("completed",{files:true})).toMatchObject([{id:run.id,sourceTitle:"example.wav",locator:source.locator}])
})

test("search reads current file and caption TXT with Unicode case and paging", async () => {
  for (const kind of ["file","youtube"] as const) {
    const item = db.sourceFor(kind==="file"?"local":"youtube",kind)
    const run = db.createRun(item,"Review",DEFAULT_SETTINGS)
    if (kind==="file") {
      db.setChunks(run.id,[{position:0,startSeconds:0,durationSeconds:1,status:"completed",path:"sample"}])
      db.updateChunk(db.listChunks(run.id)[0]!.id, {text:"Surname"})
    }
    const file = join(run.artifactDir,"transcript.txt")
    writeFileSync(file,"ÉTÉ МИР ΑΘΗΝΑ Bridgework")
    db.updateRun(run.id,{status:"completed"})
    const find = (search:string,offset=0)=>ui.dispatch("libraryFiles",{kind,search,offset})
    for (const term of ["été","мир","αθηνα","bridgework"]) expect(await find(term)).toHaveLength(1)
    expect(await find("Surname")).toHaveLength(0)
    expect(await find("Bridgework",1)).toHaveLength(0)
    const byWords = (wordsMin:number)=>ui.dispatch("libraryFiles",{kind,feed:true,filters:{wordsMin}})
    expect(await byWords(4)).toHaveLength(1)
    expect(await byWords(4)).toHaveLength(1)
    writeFileSync(file,"x".repeat(65534)+"Replacement")
    expect(await byWords(2)).toHaveLength(0)
    expect(await find("Replacement")).toHaveLength(1)
    expect(await find("Bridgework")).toHaveLength(0)
  }
})

test("playlist preview preserves skipped positions and lists each original number", async () => {
  const input = "https://www.youtube.com/playlist?list=example"
  const cmd = spyOn(tools,"command").mockResolvedValue(JSON.stringify({
    title:"Demo",id:"playlist",entries:[{id:"one"},null,{id:"three"},{id:"four"}]
  }))
  try {
    const p = await ui.dispatch("preview",{input}) as {token:string}
    expect(p).toMatchObject({count:4,skipped:[2]})
    const create = (first:number,last:number)=>ui.dispatch("create",{kind:"youtube",input,token:p.token,first,last,settings:DEFAULT_SETTINGS})
    await expect(create(2,2)).rejects.toThrow("No available")
    expect(await create(3,4)).toMatchObject([{name:"003 — three"},{name:"004 — four"}])
    expect(db.db.query("SELECT position FROM playlist_items ORDER BY position").all()).toEqual([
      {position:2}, {position:3},
    ])
  } finally { cmd.mockRestore() }
})

test("file provider picker excludes live-only accounts", async () => {
  const account = (kind:string) => ({kind,configured:true,granted:true,name:kind,protocol:"chat",models:{transcribe:["demo"]}})
  const status = spyOn(bridge,"modsStatus").mockResolvedValue({version:2,
    providers:{deepgram:account("deepgram"),groq:account("groq")},
    defaults:{transcribe:{provider:"deepgram",model:"nova-3"}}})
  try {
    const result = await ui.dispatch("providers",{}) as Awaited<ReturnType<typeof bridge.modsStatus>>
    expect(Object.keys(result.providers)).toEqual(["groq"])
    expect(result.defaults.transcribe).toBeUndefined()
  } finally { status.mockRestore() }
})

test("agent form changes use the UI defaults, remain separate and never echo prompts by default", async () => {
  const command = (args: Record<string,unknown>) => ui.dispatch("forms", {kind:"file",...args})
  const changes = {language:"fa",prompt:"sensitive example",chunkSeconds:121}
  const schema=await command({kind:"schema"}) as {fields:Record<string,unknown>}
  expect(Object.keys(schema.fields)).toEqual(expect.arrayContaining(Object.keys(DEFAULT_SETTINGS)))
  expect(JSON.stringify(await command({changes}))).not.toContain("sensitive example")
  expect(loadSettings("file").language).toBe("auto")
  expect(await command({changes,apply:true})).toMatchObject({values:{language:"fa",prompt:{redacted:true}}})
  expect(loadSettings("file").prompt).toBe("sensitive example")
  expect(loadSettings("youtube").language).toBe("auto")
  expect(await ui.dispatch("init",{kind:"file"})).toMatchObject({settings:changes})
  await ui.dispatch("settings",{kind:"youtube",settings:{...DEFAULT_SETTINGS,language:"he"}})
  expect(await command({kind:"youtube"})).toMatchObject({values:{language:"he"}})
  expect(await command({content:true})).toMatchObject({values:changes})
  for(const bad of [{maxRetries:51},{chunkConcurrency:"3"},{newOption:true},{chunkOverlapSeconds:122},{access:"x"}])
    await expect(command({changes:bad,apply:true})).rejects.toThrow()
  expect(loadSettings("file").prompt).toBe("sensitive example")
  await command({reset:["prompt","language"],apply:true})
  expect(loadSettings("file")).toMatchObject({language:"auto",prompt:"",chunkSeconds:121})
  await command({kind:"terminal",changes:{language:"fr"},apply:true})
  expect(loadSettings().language).toBe("fr")
  expect(loadSettings("youtube").language).toBe("he")
})
test("saved artifact selections keep Unicode boundaries and refuse mixed revisions",async()=>{
  const input=join(work,"sample.wav")
  writeFileSync(input,"fixture")
  await ui.dispatch("create",{input,kind:"file",settings:DEFAULT_SETTINGS})
  const run = db.listRuns()[0]!
  const contents="a".repeat(1024*1024-1)+"🎉end"
  const file=join(run.artifactDir,"transcript.txt")
  writeFileSync(file,contents)
  db.updateRun(run.id,{status:"completed"})
  const read=(args:Record<string,unknown>)=>ui.dispatch("selection",{id:run.id,source:"file",...args})
  const first=await read({}) as {text:string,more:boolean,revision:string}
  expect(first.more).toBeTrue()
  expect(first.text.length).toBe(1024*1024-1)
  const next={offset:first.text.length,revision:first.revision}
  expect(await read(next)).toMatchObject({text:"🎉end",more:false})
  writeFileSync(file,"updated")
  await expect(read(next)).rejects.toThrow("changed")
  await expect(read({source:"youtube"})).rejects.toThrow("source")
})
