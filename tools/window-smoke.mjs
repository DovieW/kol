// Isolated Qt window test. The mock socket deliberately has no recording, provider or wallet access.
import { spawn, execFileSync } from "node:child_process"
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { join, resolve } from "node:path"
import { createServer } from "node:net"
import { tmpdir } from "node:os"
import { createInterface } from "node:readline"
import { setTimeout as delay } from "node:timers/promises"
import { once } from "node:events"
import assert from "node:assert/strict"

assert.equal(process.env.KOL_TEST_WINDOW, "xvfb")
assert.match(process.env.DISPLAY, /^:\d{2,}$/)
const screenshots = process.env.KOL_WINDOW_SHOTS
const work = mkdtempSync(join(tmpdir(), "kol-ui-"))
const env = { ...process.env, XDG_RUNTIME_DIR: work, XDG_STATE_HOME: work, XDG_CACHE_HOME: work, XDG_CONFIG_HOME: work,
  QT_QUICK_BACKEND:"software", QT_QPA_PLATFORM:"xcb", WAYLAND_DISPLAY:"", QT_MEDIA_BACKEND:"ffmpeg", PULSE_SERVER:"unix:" + work + "/none" }
for (const key of Object.keys(env)) if (key.endsWith("_API_KEY") || key.startsWith("AZURE_SPEECH")) delete env[key]
const settings = {
  onboarded: false, customProviders:[], timer:true,meter:true,style:"wave", provider:"openai", model:"gpt-transcribe", openaiSource:"mods",groqSource:"local", language:"auto", device:"",
  preview:true,autoCatalog:false,effort:"auto",serviceTier:"default",cleanup:false, cleanupProvider:"openai", cleanupModel:"gpt-6-luna", cleanupPrompt:"Correct spelling and punctuation.",
  vocabulary:[],keepAudio:true,keepText:true,audioDays:0,textDays:0,toggle:"F3",send:"F4",hold:"",open:"",pasteLast:"",
  theme:"light",overlay:"bottom",scale:100,reduceMotion:false,paste:true,startAtLogin:false
}
const models = JSON.parse(readFileSync("src/catalog.json")).filter(m=>["groq","openai"].includes(m.provider) && !m.diarization)
const init = {writing:JSON.parse(readFileSync("src/writing.json")),settings, models, page:"", notice:"",state:{state:"Idle",version:"3.0.1",busy:false,recording:false},devices:[{id:"usb1",name:"Wireless #1",default:true},{id:"usb2",name:"Wireless #2",default:false}],
  shortcuts:{backend:"Wayland portal",assigned:{toggle:"F3",send:"F4"},error:""},input:{backend:"Wayland",ready:false,pending:false,error:""}}
const text = [
  "We should move the design review to Thursday morning. That gives us a day to check the new shortcuts and make sure the export works on all three platforms.",
  "שלום עולם. This is a bilingual note about a train journey.",
  "A few more ideas for the recording indicator and keyboard shortcuts.",
  "Show a short preview of the latest draft."
]
const items = text.map((words,i)=>({id:"example-" + i,preview:words,text:words,raw:words,model:"gpt-transcribe",provider:"openai",keepText:1,
  bytes:32000 * (16 + 3*i), created:Date.UTC(2026,3,18,15,24) - i*2100000,status:"completed"}))
const wav = Buffer.alloc(44 + items[0].bytes)
wav.write("RIFF"); wav.writeUInt32LE(wav.length - 8,4); wav.write("WAVEfmt ",8); wav.writeUInt32LE(16,16)
wav.writeUInt16LE(1,20); wav.writeUInt16LE(1,22); wav.writeUInt32LE(16000,24); wav.writeUInt32LE(32000,28)
wav.writeUInt16LE(2,32); wav.writeUInt16LE(16,34); wav.write("data",36); wav.writeUInt32LE(wav.length - 44,40)
for(let i=44;i<wav.length;i+=2) wav.writeInt16LE(6000*Math.sin(i / 11)*Math.sin(i/6300)**4*Math.cos(i/3175)**4,i)
writeFileSync(join(work,"test.wav"),wav)
items[0].audio = "file://" + join(work,"test.wav")
items[0].cleaned = items[0].text
items[2].status = "interrupted"
items[2].error = "Audio input was interrupted."
const socket = join(work,"ui.sock")
let conn, child, stderr = "", ticketUsed = false
const events = []
const opened = []
const send = msg => conn.write(JSON.stringify(msg)+"\n")
const server = createServer(client=>{
  conn = client
  createInterface({input:client}).on("error",error=>{stderr+=error.message}).on("line",line=>{
    const {id, action, params, ticket} = JSON.parse(line)
    events.push(action)
    let data = true
    if(action === "window.attach") {
      assert.equal(ticket, "test-ticket")
      ticketUsed = true
    } else assert.ok(ticketUsed)
    if(action === "init") data = init
    if(action === "mods.status" || action === "workbench.providers") {
      const row = {configured:true,granted:true,protocol:"chat"}
      data = {version:2,providers:{
        openai:{...row,name:"OpenAI",kind:"openai",protocol:"responses",models:{text:["gpt-6-luna"],transcribe:["gpt-transcribe"]}},
        groq:{...row,name:"Groq",kind:"groq",models:{transcribe:["whisper-large-v3-turbo"]}},
        ["custom-"+"a".repeat(32)]:{...row,name:"<b>Test</b>",kind:"custom",models:{text:["write-v2"]}}
      }}
    }
    const run = {id:"draft", settings:{language:"auto"}, name:"Design review", provider:"groq", model:"whisper-large-v3-turbo",status:"completed"}
    if (action === "workbench.init" || action === "workbench.list") data = {
      jobs:[], models:JSON.parse(readFileSync("src/catalog.json")), runs:[run], sources:[], count:1,
      settings:{...run,access:"mods",language:"auto",prompt:"",cleanup:false,diarize:false,keepAudio:false,keepChunks:false}
    }
    if (action === "workbench.detail") data = {run, progress:{fraction:1}, source:{title:"Design review.wav"},content:text[0], locked:false}
    if (action === "workbench.completed") data = [run]
    if (action === "workbench.libraryFiles") data = [{id:run.id,title:"Design review",started:items[0].created+500}]
    if (action === "workbench.library") {
      const record = {id:"test-shared",scope:"local",title:"Design sync",started:items[0].created+1000,workflow:"meeting",
        notes:{summary:"Discussed next week’s design review.",decisions:["Move the review to Thursday."],actions:["Send the new invitation."]}}
      data = params.action==="list" ? [record] : {record,scope:record.scope,revision:1,parts:[{seq:1,at:2000,text:"Decisions from today."}]}
    }
    if (action==="history.get" || action==="workbench.detail" || action==="workbench.library" && params.action==="get") opened.push(params.id)
    if(action === "settings.save") { Object.assign(settings,params); data = init }
    if(action === "overlay.levels") data = [0,42,110,182,64,12,86,124,12,0]
    if(action === "history.page") data = items.filter(x=>x.text.includes(params.search))
    if(action === "history.get") data = items.find(x=>x.id === params.id)
    if(action === "history.edit") Object.assign(items.find(x=>x.id === params.id),{text:params.text,edited:params.text})
    send({id,ok:true,data})
  })
})
const x = (...args) => execFileSync("xdotool",args.map(String),{env,timeout:3000,stdio:["ignore","pipe","ignore"]}).toString().trim()
const until = async (predicate,what) => {
  const expires = Date.now()+5000
  while (!predicate()) {
    if(child.exitCode !== null || child.signalCode) throw new Error("Kol window quit early")
    assert.ok(Date.now()<expires,"Timed out: "+what)
    await delay(20)
  }
}
let wid
const click = async (a,b) => { x("mousemove","--window",wid,a,b,"click",1); await delay(60) }
const shot = async name => {
  if (!screenshots) return
  await delay(130)
  execFileSync("import",["-window",wid,join(screenshots,name+".png")],{env,timeout:3500})
}
try {
  server.listen(socket)
  await once(server,"listening")
  child = spawn(resolve(process.argv[2] || "build/kol-window"),["--attach"],{env,stdio:["pipe","ignore","pipe"]})
  child.stderr.on("data",s=>{stderr+=s})
  child.stdin.end(JSON.stringify({socket,ticket:"test-ticket"})+"\n")
  await until(()=>{
    try { wid=x("search","--onlyvisible","--pid",child.pid,"--name","^Kol$").split("\n")[0] } catch { return false }
    return !!wid
  },"visible Kol window")
  x("windowfocus",wid)
  await shot("setup")
  await click(780,682)
  await until(()=>events.includes("history.get"),"setup and history")
  assert.ok(settings.onboarded)
  await shot("history")
  await click(840,34)
  x("key","End","Return")
  await until(()=>settings.device==="usb2","select microphone from main window")
  await click(840,34)
  x("key","Home","Return")
  await until(()=>settings.device==="","follow system microphone")
  assert.doesNotMatch(stderr,/Input #0, wav/)
  await click(650,198) // Seek before opening the playback backend.
  await click(402,198)
  await delay(200)
  await shot("playback")
  await click(1019,34)
  await shot("dictation")
  for (const [i,name] of ["cleanup","vocabulary","shortcuts","appearance","data","rules","providers"].entries()) {
    await click(88,193+i*44)
    await shot(name)
    if (name === "appearance") {
      await click(855,285)
      await shot("styles")
      await click(924,70)
      await until(()=>events.includes("overlay.levels"),"sample previous levels")
      await click(894,210)
      await shot("palette")
      await click(486,310)
      await click(274,396)
      await click(476,448)
      await shot("custom")
      await click(893,650)
      assert.equal(settings.style,"wave")
      assert.equal(settings.recordingColor,undefined)
      await click(855,285)
      await click(894,210)
      await click(486,310)
      await click(274,396)
      await click(476,448)
      await click(976,651)
      await until(()=>settings.style === "sine" && settings.loadingStyle === "dots"
        && settings.recordingColor === "#25b5ae","apply overlay preferences")
    }
  }
  send({event:"show",data:"history"})
  await delay(100)
  await shot("again")
  send({event:"show",data:"transcribe"})
  await delay(100)
  await shot("transcribe")
  await click(98,290)
  await shot("run")
  await click(164,101)
  await shot("compare")
  send({event:"show", data:"library"})
  await until(()=>events.includes("workbench.libraryFiles"),"combined library")
  await delay(150)
  await shot("library")
  opened.length=0
  await click(90,151)
  await until(()=>opened.at(-1)==="test-shared","shared meeting")
  await shot("library-entry")
  await click(90,215)
  await until(()=>opened.at(-1)==="draft","matching file editor")
  send({event:"show",data:"library"})
  await until(()=>events.filter(action=>action==="workbench.libraryFiles").length===2,"return to library")
  await delay(150)
  await click(90,340)
  await until(()=>opened.at(-1)==="example-1","matching dictation editor")
  Object.assign(items[2],{audio:items[0].audio,provider:"groq",status:"failed",error:"Rate limit"})
  send({event:"show",data:"history:example-2"})
  await until(()=>opened.at(-1)==="example-2","open failed recording")
  await delay(140)
  await shot("retry")
  await click(425,660)
  await until(()=>events.includes("history.retryCurrent"),"one-click retry")
  assert.equal(events.filter(action=>action==="history.retryCurrent").length,1)
  send({event:"exit"})
  const [code] = await once(child,"exit")
  assert.equal(code,0)
  assert.ok(events.includes("mods.status") && events.includes("workbench.providers"), events.join(", "))
  assert.doesNotMatch(stderr,/qrc:|TypeError|ReferenceError|QQml|binding loop/i)
  console.log(JSON.stringify({events,ok:true}))
} finally {
  if (stderr) console.error(stderr.slice(0,4000))
  if (child?.exitCode === null) child.kill()
  conn?.destroy()
  server.close()
  rmSync(work,{recursive:true,force:true})
}
