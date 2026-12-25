// Compare the installed schema with the actions the user interfaces actually
// use. Run from the repository, even when the test app lives in an AppImage.
import assert from "node:assert/strict"
import { execFileSync } from "node:child_process"
import { readFileSync, readdirSync } from "node:fs"
import { resolve } from "node:path"
import { fileURLToPath } from "node:url"

function read(file) {
  return readFileSync(new URL("../"+file,import.meta.url),"utf8")
}
const matching=(text,pattern)=>[...text.matchAll(pattern)].map(match=>match[1])
export function auditAgent(executable,env=process.env) {
  const schema=JSON.parse(execFileSync(executable,["schema"],{env,encoding:"utf8",maxBuffer:4*1024*1024}))
  assert.equal(schema.control.schemaVersion,1)
  const actions=schema.control.operations
  const methods=new Set(Object.values(actions).map(a=>a.method))
  const missing=new Set()
  const requireAction=action=>{ if (!actions[action]) missing.add(action) }
  // Earlier public commands and higher-level equivalents of UI-only calls.
  const equivalents={
    diagnostics:"diagnostics.recent", "organization.status":"organization status",
    "organization.refresh":"organization refresh", "history.retry":"history retry",
    "history.retryCurrent":"history retry", "history.page":"library.list", "history.get":"history show",
    "setup.status":"setup", "setup.stop":"setup", "settings.save":"settings.patch",
    "workbench.init":"forms.schema", "workbench.settings":"forms.file",
    "workbench.libraryFiles":"library.list", "workbench.selection":"library.read",
    "shared.selection":"library.read", "shortcuts.editing":"settings.patch",
    "workbench.shutdown":"app.quit", "workbench.detach":"app.quit", init:"doctor.status",
  }
  // Window focus, timing and socket framing have no agent-editable state.
  const internal=new Set(["window.active","window.timing","control","workbench.","auth."])
  const check=method=>{
    if (methods.has(method) || internal.has(method)) return
    const equivalent=equivalents[method]
    if (equivalent && (actions[equivalent] || schema.desktop.includes(equivalent))) return
    missing.add(method)
  }
  const commands=/\b(?:cmd|command)\s*==\s*"([\w.]+)"/g
  for(const method of matching(read("native/desktop/desktop.cpp"),commands))
    if(method.includes(".") || ["diagnostics","init","control","show","record","quit","status"].includes(method)) check(method)
  for(const method of matching(read("native/desktop/desktop_meeting.cpp"),commands)) check("meeting."+method)
  const qml=readdirSync(new URL("../native/window",import.meta.url)).filter(file=>file.endsWith(".qml"))
  for (const file of qml) {
    for(const method of matching(read("native/window/"+file),/\b(?:call|request|act|action|send)\(\s*"([\w.]+)"/g)){
      if (method.includes(".") || ["diagnostics","init","record","quit","status"].includes(method)) check(method)
      else if (file==="SharedDetail.qml") requireAction("shared."+method)
      else if (!methods.has("workbench."+method) && !equivalents["workbench."+method]) check(method)
    }
  }
  for(const action of matching(read("src/workbench.ts"),/\bcase "(\w+)":/g)) check("workbench."+action)
  for(const action of matching(read("src/transcript-library.ts"),/args\.action\s*===\s*"(\w+)"/g)){
    if(action==="selection") check("shared.selection")
    else requireAction("shared."+action)
  }
  const tabs=JSON.parse(/property var tabs:\s*(\[.*\])/.exec(read("native/window/Stats.qml"))[1])
  for(const tab of tabs) requireAction("stats."+tab.split(" ")[0].toLowerCase())
  assert.deepEqual([...missing],[],"Unclassified actions: "+[...missing].join(", "))
  return {actions:Object.keys(actions).length,preferences:Object.keys(schema.control.settings.keys).length,tabs:tabs.length}
}
if (process.argv[1]===fileURLToPath(import.meta.url))
  console.log(auditAgent(resolve(process.argv[2]||"build/kol")))
