import { afterEach, beforeEach, expect, test } from "bun:test"
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { join } from "node:path"
import { tmpdir } from "node:os"
import { DEFAULT_SETTINGS } from "../src/config"
import { Library } from "../src/storage"
import { Workbench } from "../src/workbench"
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
  expect(started).toHaveLength(2)
  await ui.dispatch("pauseAll",{})
  await ui.close()
  expect(started).toHaveLength(2)
  expect(db.listRuns().filter(r=>r.status === "draft")).toHaveLength(2)
  await expect(ui.dispatch("list",{})).rejects.toThrow("closing")
})

test("Library searches completed files without copying their transcript or disclosing paths",async()=>{
  const source=db.sourceFor("local",join(work,"example.wav"))
  const run=db.createRun(source,"Public speaking",DEFAULT_SETTINGS)
  db.createRun(source,"Draft",DEFAULT_SETTINGS)
  db.setChunks(run.id,[{position:0,startSeconds:0,durationSeconds:2,status:"completed",path:"private"}])
  db.db.run("UPDATE chunks SET text=? WHERE run_id=?",["A beautiful evening",run.id])
  expect(await ui.dispatch("libraryFiles",{})).toEqual([])
  db.updateRun(run.id,{status:"completed"})
  const found=await ui.dispatch("libraryFiles",{search:"BEAUTIFUL"})
  expect(found).toEqual([{id:run.id,title:expect.stringContaining("Public speaking"),started:Date.parse(run.createdAt)}])
  expect(JSON.stringify(found)).not.toContain(work)
  expect(await ui.dispatch("libraryFiles",{search:"example",offset:1})).toEqual([])
  expect(await ui.dispatch("libraryFiles",{search:"speaking"})).toEqual(found)
  expect(await ui.dispatch("libraryFiles",{search:"example"})).toEqual(found)
  expect(await ui.dispatch("libraryFiles",{search:"missing"})).toEqual([])
})
