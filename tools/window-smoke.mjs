// Isolated Qt window test. The mock socket deliberately has no recording, provider or wallet access.
import { spawn, execFileSync } from "node:child_process"
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { join, resolve } from "node:path"
import { createServer } from "node:net"
import { randomUUID } from "node:crypto"
import { pathToFileURL } from "node:url"
import { tmpdir } from "node:os"
import { createInterface } from "node:readline"
import { setTimeout as delay } from "node:timers/promises"
import { once } from "node:events"
import assert from "node:assert/strict"

const packaged = process.env.KOL_TEST_WINDOW === "package"
if (!packaged) {
  assert.equal(process.env.KOL_TEST_WINDOW, "xvfb")
  assert.match(process.env.DISPLAY, /^:\d{2,}$/)
}
const screenshots = process.env.KOL_WINDOW_SHOTS
const work = mkdtempSync(join(tmpdir(), "kol-ui-"))
let sharedRevision = 1, fileRevision = 1
const env = { ...process.env, HOME:work, XDG_RUNTIME_DIR: work, XDG_STATE_HOME: work, XDG_CACHE_HOME: work, XDG_CONFIG_HOME: work,
  KOL_HOME: work, TRANSCRIBE_STATE_DIR: join(work, "transcribe"),
  QT_QUICK_BACKEND:"software", QT_QPA_PLATFORM:"xcb", WAYLAND_DISPLAY:"", QT_MEDIA_BACKEND:"ffmpeg", PULSE_SERVER:"unix:" + work + "/none" }
if (!packaged && process.platform === "linux") {
  // The Xvfb interaction sequence targets fixed coordinates. Pin the test
  // font so a user's larger default line spacing cannot move the controls.
  env.FONTCONFIG_FILE = join(work, "test-fonts.conf")
  writeFileSync(env.FONTCONFIG_FILE, `<fontconfig><include>/etc/fonts/fonts.conf</include>
    <match target="pattern"><test name="family" compare="eq"><string>sans-serif</string></test>
    <edit name="family" mode="assign" binding="strong"><string>DejaVu Sans</string></edit></match></fontconfig>`)
}
if (packaged) {
  // A build-machine Qt installation can mask missing plugins in the bundle.
  for (const key of ["QML2_IMPORT_PATH","QML_IMPORT_PATH","QT_PLUGIN_PATH","QT_QPA_PLATFORM_PLUGIN_PATH",
    "QT_QUICK_CONTROLS_STYLE","DYLD_FRAMEWORK_PATH","DYLD_LIBRARY_PATH"]) delete env[key]
  if (process.platform === "win32") {
    env.QT_QPA_PLATFORM = "windows"
    env.APPDATA = env.LOCALAPPDATA = work
    const path = Object.keys(env).find(key=>key.toLowerCase()==="path")
    if (path && env.QT_ROOT_DIR) env[path] = env[path].split(";").filter(folder=>
      !folder.toLowerCase().startsWith(env.QT_ROOT_DIR.toLowerCase())).join(";")
  } else if (process.platform === "darwin") env.QT_QPA_PLATFORM = "cocoa"
  else env.QT_QPA_PLATFORM = "offscreen"
  env.QT_FORCE_STDERR_LOGGING = "1"
}
for (const key of Object.keys(env)) if (key.endsWith("_API_KEY") || key.startsWith("AZURE_SPEECH")) delete env[key]
// Use the disposable profile on every platform, including macOS where HOME alone is insufficient.
writeFileSync(join(work, "microphones.ini"), "[General]\nsetupShown=true\n")
const settings = {
  featureCli:true, featureMeetings:true, featureFiles:true, featureYouTube:true, featureShared:true, featureCleanup:true, featureRules:true,
  screenEnabled:false, screenMode:"off", showDictate:false, micFallback:true, microphones:[], allowQueue:true,
  activeProfile:"",profiles:[],cleanupProfiles:[],overlayPresets:[],overlayHeight:0,overlaySpeed:100,linkOverlayStyle:false,linkOverlayColor:false,linkOverlayMotion:false,linkOverlayTimer:true,linkOverlayMeter:true,linkOverlayIndicator:true,
  loadingOverrides:{},loadingSpinner:false,loadingMeter:true,loadingTimer:true,recordingLoop:false,
  loadingReactive:false,recordingDot:false,overlayBackground:"",overlayBorder:"",overlayForeground:"",
  overlayOpacity:100,borderWidth:1,borderOpacity:20,overlayShadow:true,followSystemMotion:false,hoverControls:true,
  visualSmoothness:35,visualSensitivity:100,accentColor:"#48bc78",pillShape:"capsule",statusWords:true,
  statusStages:["Transcribing","Cleaning","Inserting"],recordingColor:"#23aa93,#56d778,#c0ec68",loadingColor:"#ef5468,#ff984d,#ffe064",
  appRules:[], siteRules:[], loadingStyle:"wave", onboarded: false, customProviders:[], timer:true,timerDelaySeconds:15,meter:true,style:"wave", provider:"openai", model:"gpt-transcribe", openaiSource:"mods",groqSource:"local", language:"auto", device:"",
  preview:false,autoCatalog:false,effort:"auto",serviceTier:"default",cleanup:false, cleanupProvider:"openai", cleanupModel:"gpt-6-luna", cleanupPrompt:"Correct spelling and punctuation.",
  vocabulary:[],keepAudio:true,keepText:true,audioDays:0,textDays:0,toggle:"F3",send:"F4",hold:"",open:"",pasteLast:"",
  theme:process.env.KOL_TEST_THEME === "dark" ? "dark" : "light",overlay:"bottom",scale:100,reduceMotion:false,paste:true,protectPasteFocus:false,startAtLogin:false
}
const models = JSON.parse(readFileSync("src/catalog.json")).filter(m=>["groq","openai"].includes(m.provider) && !m.diarization)
const loadingKeys = "overlay pillShape scale preview hoverControls statusWords visualSensitivity statusStages overlayShadow reduceMotion followSystemMotion overlayHeight overlaySpeed overlayBackground overlayBorder overlayForeground overlayOpacity borderOpacity borderWidth visualSmoothness".split(" ")
const overlayKeys = loadingKeys.concat("style loadingStyle meter loadingMeter recordingColor loadingColor recordingLoop loadingReactive linkOverlayStyle linkOverlayColor linkOverlayMotion linkOverlayMeter linkOverlayIndicator linkOverlayTimer loadingOverrides recordingDot loadingSpinner timer timerDelaySeconds loadingTimer".split(" "))
const init = {modsInstalled:true,overlayKeys,loadingKeys,
  overlayInitial:{...Object.fromEntries(overlayKeys.map(key=>[key,settings[key]])),preview:false,timer:false,loadingTimer:false,statusWords:false},
  overlayDefaults:[{id:"studio",name:"Studio"},{id:"orbit",name:"Orbit"},{id:"minimal",name:"Minimal"}],
  writing:JSON.parse(readFileSync("src/writing.json")),settings, models, page:"", notice:"",imageCapable:true,state:{state:"Idle",canStart:true,jobs:[],version:JSON.parse(readFileSync("package.json")).version,busy:false,recording:false},devices:[{id:"usb1",name:"Wireless #1",default:true},{id:"usb2",name:"Wireless #2",default:false}],
  shortcuts:{backend:"Wayland portal",requested:{toggle:"F3",send:"F4"},assigned:{toggle:"F3",send:"F4"},error:""},input:{backend:"Wayland",ready:true,pending:false,error:""}}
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
items[0].audio = pathToFileURL(join(work,"test.wav")).href
items[0].cleaned = items[0].text
items[2].status = "interrupted"
items[2].error = "Audio input was interrupted."
const windowsPipe = "kol-package-" + randomUUID()
const socket = process.platform === "win32" ? windowsPipe : join(work,"ui.sock")
const endpoint = process.platform === "win32" ? "\\\\.\\pipe\\" + windowsPipe : socket
let conn, child, stderr = "", ticketUsed = false
let holdSave = false, heldSave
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
    if(action === "record") assert.deepEqual(params,{command:"stop",dictationId:"test-recording"})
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
    if (action === "workbench.detail") data = {run, progress:{fraction:1}, source:{kind:"local",title:"Design review.wav"},content:text[0]+" (v"+fileRevision+")", revision:fileRevision, locked:false}
    if (action === "workbench.completed") data = [
      {...run,sourceTitle:"Design review.wav",locator:"/recordings/Design review.wav"},
      {...run,id:"run-7cf3e0b2",sourceTitle:"Design review.wav",locator:"/archive/Design review.wav"},
    ]
    if (action === "workbench.libraryFiles") data = params.kind === "file" ? [{id:run.id,title:"Design review",status:run.status,started:items[0].created-500}] : []
    if (action === "workbench.library") {
      const record = {id:"test-shared",scope:"local",title:"Design sync",started:items[0].created-1000,workflow:"meeting",
        notes:{summary:"Discussed next week’s design review.",decisions:["Move the review to Thursday."],actions:["Send the new invitation."]}}
      data = params.action==="list" ? [{...record,revision:sharedRevision}] : {record,scope:record.scope,revision:sharedRevision,parts:[{seq:1,at:2000,text:"Decisions from today."}]}
    }
    if (action==="history.get" || action==="workbench.detail" || action==="workbench.library" && params.action==="get") opened.push(params.id)
    if (action === "settings.save" && holdSave) {
      assert.equal(heldSave, undefined)
      heldSave = {id, params}
      return
    }
    if(action === "meeting.list") data = []
    if(action === "settings.save") { const {profileScope,...patch}=params; Object.assign(settings,patch); init.microphoneOrder=[settings.device || "usb1"]; data = init }
    if(action === "overlay.levels") data = [0,42,110,182,64,12,86,124,12,0]
    if(action === "history.usage") data={bytes:512000,audioDays:1,textDays:1}
    if(action === "history.page") {
      const before=params.before
      data=items.filter(x=>x.text.includes(params.search) && (!before || x.created<before.started ||
          x.created===before.started && x.id<before.id)).slice(0,50).map(x=>({...x,words:x.text.split(/\s+/).length,seconds:x.bytes/32000}))
    }
    if(action === "history.get") data = items.find(x=>x.id === params.id)
    if(action === "history.retryCurrent") {
      data = params.id
      Object.assign(items.find(x=>x.id === data),{status:"transcribing",error:""})
    }
    if(action === "history.edit") Object.assign(items.find(x=>x.id === params.id),{text:params.text,edited:params.text})
    send({id,ok:true,data})
  })
})
const x = (...args) => execFileSync("xdotool",args.map(String),{env,timeout:3000,stdio:["ignore","pipe","ignore"]}).toString().trim()
const until = async (predicate,what) => {
  const expires = Date.now()+(packaged ? 15000 : 5000)
  while (!predicate()) {
    if(child.exitCode !== null || child.signalCode) throw new Error("Kol window quit early")
    assert.ok(Date.now()<expires,"Timed out: "+what)
    await delay(20)
  }
}
let wid
// The row heights follow the platform font. Traverse the actual focus order
// after the first switch and verify that each write reaches the resident.
const setFeatures = async enabled => {
  const flags = ["featureFiles","featureYouTube","featureMeetings","featureShared","featureCleanup","featureRules","featureCli"]
  for (const [index, key] of flags.entries()) {
    if (index === 0) await click(896,202)
    else x("key","Tab","space")
    await until(()=>settings[key]===enabled, "setting " + key + " to " + enabled)
  }
}
const click = async (a,b) => { x("mousemove","--window",wid,a,b,"click",1); await delay(60) }
const shot = async name => {
  if (!screenshots) return
  await delay(130)
  execFileSync("import",["-window",wid,join(screenshots,name+".png")],{env,timeout:3500})
}
// Exercise the staged binaries through their normal private window protocol.
// No capture, user settings, real file engine, or OS-level input is involved.
async function exercisePackage() {
  await until(()=>events.includes("history.get"), "opening a dictation")
  if (process.platform === "win32" && process.argv[3]) {
    // Keep serving the mock resident while the installed library renders.
    const probe = spawn(resolve(process.argv[3]), [String(child.pid)], {env, stdio:"inherit", windowsHide:true, timeout:8000})
    const [code] = await once(probe, "exit")
    assert.equal(code, 0, "Windows did not paint the installed library on launch")
  }
  // Cold runners may still be loading the file form when another navigation arrives.
  await until(()=>events.includes("meeting.list"), "loading library meetings")
  send({event:"show",data:"file"})
  await until(()=>events.includes("workbench.providers"), "loading file providers")
  for (const page of ["appRules","siteRules:https://example.test/chat","meeting","history:example-1"]) {
    send({event:"show",data:page})
    await delay(240)
  }
  await until(()=>opened.at(-1)==="example-1", "returning to history")
  assert.ok(events.includes("workbench.providers") && events.includes("meeting.list"))
  assert.ok(!events.includes("record") && !events.includes("meeting.start"))
  const exited = once(child,"exit",{signal:AbortSignal.timeout(8000)})
  send({event:"exit"})
  const [code] = await exited
  assert.equal(code,0)
}
async function exerciseWindow() {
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
  x("key","End","Up","Return") // The final item opens microphone setup.
  await until(()=>settings.device==="usb2","select microphone from main window")
  await click(840,34)
  x("key","Home","Return")
  await until(()=>settings.device==="","follow system microphone")
  assert.doesNotMatch(stderr,/Input #0, wav/)
  await click(650,190) // Seek before opening the playback backend.
  await click(389,190)
  await delay(200)
  await shot("playback")
  await click(1023,30)
  await shot("dictation")
  for (const [i,name] of ["cleanup","providers","shortcuts","rules","appearance","features","data"].entries()) {
    await click(86,217+i*44)
    await shot(name)
    if (name === "appearance") {
      await click(841,391)
      await shot("styles")
      await click(959,556)
      await until(()=>settings.visualSmoothness===100,"smoothest simulated preview")
      x("key","Left")
      await until(()=>settings.visualSmoothness===95,"smoothness keyboard step")
      await click(839,556)
      await until(()=>settings.visualSmoothness===0,"raw recording preview")
      await click(165,398) // Open the style gallery only when editing.
      await click(370,258) // Local levels remain available inside the gallery.
      await until(()=>events.includes("overlay.levels"),"sample previous levels")
      await shot("raw-recording")
      await click(208,504) // Sine wave
      await click(880,102) // Loading
      await click(200,556) // Pulsing dots
      await shot("loading-links")
      await click(650,50) // Open the shared checklist from Loading.
      await shot("overlay-links")
      await click(268,555) // Uncheck just Animation speed.
      await shot("overlay-links-pending")
      await click(831,665) // Apply.
      await until(()=>settings.loadingOverrides.overlaySpeed===100,"unlink speed without changing its value")
      assert.deepEqual(settings.loadingOverrides,{overlaySpeed:100})
      // Close the motion picker and tab to Animation speed.
      await click(945,460)
      x("key","Escape","Tab","Right")
      await until(()=>settings.loadingOverrides.overlaySpeed===105,"custom loading speed")
      assert.equal(settings.overlaySpeed,100)
      await shot("style-gallery")
      await click(620,106)
      await click(935,412)
      await shot("palette")
      await click(842,682) // Mix colors.
      await click(983,451) // Remove one stop from Forest.
      await shot("custom")
      x("key","Escape")
      await click(877,106)
      await click(940,412)
      await click(950,580) // Aurora
      await click(1004,50) // Close immediately. Pending changes must be saved.
      await until(()=>settings.style === "sine" && settings.loadingStyle === "dots"
        && settings.recordingColor?.split(",").length===2
        && settings.loadingColor === "#77d9eb,#58a6ff,#aa9aff","independent overlay autosaves")
      assert.equal(settings.visualSmoothness,0)
      await click(841,391)
      await click(73,669)
      await shot("reset")
      await click(692,401) // Confirm Reset overlay in the centered dialog.
      await click(1004,50)
      await until(()=>settings.visualSmoothness===35,"reset recording smoothness")
      assert.deepEqual(settings.loadingOverrides,{})
    }
  }
  await click(85,437)
  await setFeatures(false)
  const before = events.length
  await click(36,31)
  await until(()=>events.slice(before).includes("history.page"),"refresh the retained dictation list")
  assert.ok(!events.slice(before).some(a=>a.startsWith("workbench.")))
  await shot("only-dictations")
  await click(93,215)
  await until(()=>opened.at(-1)==="example-1","no source filter for dictations alone")
  await click(1023,30)
  await click(86,349) // Cleanup & App rules no longer appear.
  await setFeatures(true)
  await click(36,31)
  await until(()=>events.slice(before).includes("workbench.libraryFiles"),"combined library")
  await click(151,30)
  await click(171,165)
  await until(()=>events.includes("workbench.providers"),"file form")
  await shot("file")
  await click(151,30)
  await click(166,202)
  await until(()=>events.filter(a=>a==="workbench.init").length>=2,"YouTube form")
  await shot("youtube")
  await click(92,284)
  await until(()=>opened.at(-1)==="test-shared","shared meeting")
  await shot("library-entry")
  // Emulate a separate writer, with no window activation or refresh message.
  const sharedDir = join(env.TRANSCRIBE_STATE_DIR, "speech")
  mkdirSync(sharedDir, {recursive:true})
  const updateMeeting = () => {
    ++sharedRevision
    writeFileSync(join(sharedDir, "library.sqlite"), "fixture".repeat(sharedRevision))
  }
  const initialOpens = opened.length
  updateMeeting()
  await until(()=>opened.length===initialOpens+1 && opened.at(-1)==="test-shared","external revision")
  await delay(100)
  await click(560,98)
  x("key","End","x")
  const beforeExternal = events.length
  updateMeeting()
  await until(()=>events.slice(beforeExternal).includes("history.page"),"refresh list during edit")
  await delay(180)
  assert.equal(opened.length, initialOpens+1, "do not replace an unsaved edit")
  x("key","BackSpace")
  await until(()=>opened.length===initialOpens+2,"resume external updates after undo")
  await click(92,215)
  await until(()=>opened.at(-1)==="draft","matching file editor")
  await shot("run")
  const updateFile = () => writeFileSync(join(env.TRANSCRIBE_STATE_DIR,"library.sqlite3"),"run".repeat(++fileRevision))
  const fileOpens = opened.length
  updateFile()
  await until(()=>opened.length===fileOpens+1,"file changed without a status change")
  await click(1015,181)
  x("key","End","x")
  const beforeWrite = events.length
  updateFile()
  await until(()=>events.slice(beforeWrite).includes("history.page"),"refresh file list during edit")
  await delay(180)
  assert.equal(opened.length, fileOpens+1, "do not replace an unsaved file")
  await click(914,675)
  await until(()=>opened.length===fileOpens+2,"apply file changes once editing ends")
  await click(981,677)
  await until(()=>events.includes("workbench.completed"),"compare transcripts")
  await shot("compare")
  await click(92,359)
  await until(()=>opened.at(-1)==="example-1","matching dictation editor")
  Object.assign(items[2],{audio:items[0].audio,provider:"groq",status:"failed",error:"Rate limit"})
  send({event:"show",data:"history:example-2"})
  await until(()=>opened.at(-1)==="example-2","open failed recording")
  await delay(140)
  await shot("retry")
  await click(425,670)
  await delay(180)
  assert.ok(!events.includes("history.retryCurrent"),"provider change needs confirmation")
  await click(600,411)
  await until(()=>events.includes("history.retryCurrent"),"confirmed retry")
  assert.equal(events.filter(action=>action==="history.retryCurrent").length,1)
  await until(()=>opened.filter(id=>id==="example-2").length>=2,"show retry progress")
  const pending = opened.length
  Object.assign(items[2],{status:"completed",text:"Retry succeeded."})
  send({event:"history"})
  await until(()=>opened.length>pending && opened.at(-1)==="example-2","refresh retried dictation")
  send({event:"workbench",data:{jobs:[{kind:"file",name:"Design review",id:"draft",message:"Transcribing 42%"}]}})
  await delay(200)
  await click(254,33)
  await shot("active-jobs")
  await click(275,92)
  await until(()=>opened.at(-1)==="draft","active job shortcut")
  const rule={app:"org.example.Editor",provider:"mods:custom:custom-"+"b".repeat(32),model:"speech-v2",autoEnter:true}
  settings.appRules=[rule]
  send({event:"settings",data:init})
  send({event:"show",data:"siteRules:https://example.test/chat"})
  await delay(290)
  await shot("open-site")
  await click(468,165)
  send({event:"show",data:"appRules"})
  await delay(200)
  await click(780,165)
  await shot("site-rules")
  await click(468,165)
  await shot("edit-rule")
  await click(767,276)
  const saves=events.filter(a=>a==="settings.save").length
  await click(860,604)
  x("key","Up","Return")
  await until(()=>events.filter(a=>a==="settings.save").length>saves,"autosave existing rule")
  assert.deepEqual(settings.appRules,[{...rule,autoEnter:false}])
  x("windowsize",wid,760,540)
  send({event:"show",data:"siteRules:https://example.test/chat"})
  await delay(300)
  await shot("compact-site")
  // Attaching during an import must show the transfer, not an idle
  // dictation. A transfer stop must leave the record command untouched.
  send({event:"settings",data:{...init,
    state:{...init.state,busy:true,canStart:false,importing:true},
    importProgress:{operation:"import.restore",done:770,total:1000,stage:"Returning recordings"}}})
  await delay(160)
  await shot("compact-import")
  await click(600,32)
  await until(()=>events.includes("import.cancel"),"stop the current transfer")
  assert.ok(!events.includes("record"))
  send({event:"import.progress",data:{}})
  send({event:"status",data:{busy:true,recording:true,state:"Recording",id:"test-recording"}})
  await delay(160)
  await shot("compact-recording")
  // A global shortcut can replace the recording before the pointer is released.
  // The button must send Stop for the original recording only.
  x("mousemove","--window",wid,"600","32","mousedown","1")
  await delay(100)
  send({event:"status",data:{busy:true,recording:true,state:"Recording",id:"replacement"}})
  await delay(100)
  x("mouseup","1")
  await until(()=>events.includes("record"),"visible stop at minimum size")
  // A window-close request must not drop the final settings write. A failed
  // save leaves the window open with the durable value and an actionable error.
  x("windowsize",wid,1060,720)
  send({event:"settings",data:init})
  await click(85,437)
  holdSave = true
  for (const succeed of [false,true]) {
    await click(896,202)
    await until(()=>!!heldSave, "pending preference write")
    assert.deepEqual(heldSave.params, {profileScope:"",featureFiles:false})
    x("key","ctrl+w")
    await delay(100)
    assert.equal(child.exitCode, null)
    if (!succeed) {
      const start = events.length
      send({event:"settings",data:init})
      send({id:heldSave.id, ok:false, error:"Test write error"})
      await delay(100)
      await click(1022,82)
      await until(()=>events.slice(start).includes("notice.clear"), "dismiss write error")
      heldSave=undefined
    }
  }
  Object.assign(settings,heldSave.params)
  send({id:heldSave.id,ok:true,data:init})
  const [code] = await once(child,"exit",{signal:AbortSignal.timeout(5000)})
  assert.equal(code,0)
  assert.ok(events.includes("mods.status") && events.includes("workbench.providers"), events.join(", "))
}
try {
  if (packaged) settings.onboarded = true
  else {
    // Match the shared feed in the mock socket so Features exposes its switch.
    const { DatabaseSync } = await import("node:sqlite")
    const folder = join(env.TRANSCRIBE_STATE_DIR, "speech")
    mkdirSync(folder, {recursive:true})
    const db = new DatabaseSync(join(folder,"library.sqlite"))
    db.exec("CREATE TABLE transcripts(id TEXT PRIMARY KEY); INSERT INTO transcripts VALUES ('test-shared')")
    db.close()
  }
  server.listen(endpoint)
  await once(server,"listening")
  child = spawn(resolve(process.argv[2] || "build/kol-window"),[(process.env.KOL_TEST_PREPARE ? "--prepare" : "--attach")],{env,stdio:["pipe","ignore","pipe"]})
  child.stderr.on("data",s=>{stderr+=s})
  child.stdin.end(JSON.stringify({socket,ticket:"test-ticket"})+"\n")
  if (packaged) await exercisePackage()
  else await exerciseWindow()
  assert.doesNotMatch(stderr,/qrc:|TypeError|ReferenceError|QQml|binding loop/i)
  console.log(JSON.stringify({events,ok:true}))
} finally {
  if (stderr) console.error(stderr.slice(0,4000))
  if (child?.exitCode === null) child.kill()
  conn?.destroy()
  server.close()
  rmSync(work,{recursive:true,force:true})
}
