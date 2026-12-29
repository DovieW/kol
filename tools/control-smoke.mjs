// Offline and resident CLI with a private fixture. Run under Xvfb and a fresh D-Bus session.
import { spawn, spawnSync } from "node:child_process"
import { randomUUID } from "node:crypto"
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { tmpdir } from "node:os"
import { join, resolve } from "node:path"
import { fileURLToPath } from "node:url"
import { setTimeout as delay } from "node:timers/promises"
import assert from "node:assert/strict"
import { auditAgent } from "./agent-audit.mjs"

export async function checkControl(executable,base=process.env) {
  const work=mkdtempSync(join(tmpdir(),"kol-control-"))
  const env={...base, HOME:work, KOL_HOME:work, QT_QPA_PLATFORM:"xcb", WAYLAND_DISPLAY:"",
    XDG_RUNTIME_DIR:work, XDG_CURRENT_DESKTOP:"KolTest", XDG_STATE_HOME:work, XDG_CONFIG_HOME:work,
    XDG_CACHE_HOME:work, XDG_DATA_HOME:work, QT_QUICK_BACKEND:"software", QT_AUDIO_BACKEND:"pulseaudio",
    TRANSCRIBE_CONFIG_DIR:join(work,"forms"), TRANSCRIBE_STATE_DIR:join(work,"library")}
  for(const name of Object.keys(env)) if(name.endsWith("_API_KEY") || name.startsWith("AZURE_SPEECH")) delete env[name]
  const cli=(argv,input,expected=true)=>{
    const result=spawnSync(executable,[...argv,...(input?["--stdin"]:[]),"--json"],{env,cwd:work,encoding:"utf8",
      timeout:15000,maxBuffer:20*1024*1024,input:input?JSON.stringify(input):undefined})
    assert.ifError(result.error)
    const reply=JSON.parse(result.stdout)
    assert.equal(reply.ok,expected,argv.join(" ")+" "+(reply.error||""))
    assert.equal(result.status,expected?0:1)
    return reply.data
  }
  const until=async(test,stage)=>{
    for(let i=0;i<80;i++){
      if(test()) return
      await delay(75)
    }
    throw Error("Timed out at "+stage)
  }
  let app
  try{
    writeFileSync(join(work,"settings.json"),JSON.stringify({featureCli:true,onboarded:true,autoCatalog:false,featureShared:true,
      featureFiles:true,featureYouTube:true,featureMeetings:true,featureRules:true,paste:false,
      cleanupPrompt:"private fixture prompt",provider:"openai",model:"gpt-transcribe"}),{mode:0o600})
    const coverage=auditAgent(executable,env)
    const inspect=()=>cli(["settings","get","timerDelaySeconds"])
    assert.equal(inspect().live,false)
    assert.equal(cli(["doctor"]).running,false)
    const shortcuts=()=>cli(["settings","get","shortcutHoldMs","keepTranscriptOnClipboard"]).values
    assert.deepEqual(shortcuts(),{shortcutHoldMs:{},keepTranscriptOnClipboard:true})
    const timing={shortcutHoldMs:{F3:450},keepTranscriptOnClipboard:false}
    cli(["settings","patch","--apply"],timing)
    assert.deepEqual(shortcuts(),timing)
    assert.equal(cli(["settings","patch","--apply"],{timerDelaySeconds:12}).applied,true)
    assert.equal(inspect().values.timerDelaySeconds,12)
    assert.ok(!existsSync(join(work,"dictations.sqlite3")))
    app=spawn(executable,["desktop","--tray"],{env,stdio:["ignore","ignore","inherit"]})
    await until(()=>cli(["recording","status"]).state==="Idle","tray startup")
    const initial=inspect()
    assert.equal(initial.live,true)
    assert.equal(initial.values.timerDelaySeconds,12)
    const patch=["settings","patch","--if-revision",initial.revision]
    assert.equal(cli([...patch,"--preview"],{timerDelaySeconds:31}).applied,false)
    assert.equal(inspect().values.timerDelaySeconds,12)
    cli([...patch,"--apply"],{timerDelaySeconds:31})
    cli([...patch,"--apply"],{timerDelaySeconds:17},false)
    assert.equal(inspect().values.timerDelaySeconds,31)
    assert.equal(cli(["doctor"]).running,true)
    assert.deepEqual(shortcuts(),timing)
    cli(["settings","patch","--apply"],{shortcutHoldMs:{F3:-10}},false)
    assert.deepEqual(shortcuts(),timing)
    cli(["settings","reset","shortcutHoldMs","keepTranscriptOnClipboard","--apply"])
    assert.deepEqual(shortcuts(),{shortcutHoldMs:{},keepTranscriptOnClipboard:true})
    assert.ok(Array.isArray(cli(["settings","explain","device"]).resolution.microphoneOrder))
    assert.ok(Array.isArray(cli(["queue","status"]).recent))
    for(const cmd of ["doctor","queue status","recording trace","diagnostics recent","settings get",
      "stats reliability","stats saved","stats latency","organization reporting","migration status",
      "update status","devices list","shortcuts status","meeting status","paste status","providers list"]){
      assert.ok(!JSON.stringify(cli(cmd.split(" "))).includes("private fixture prompt"),cmd)
    }
    cli(["stats","typing-speed","--apply","--wpm","67"])
    assert.equal(cli(["stats","saved"]).wpm,67)
    cli(["forms","file","--apply"],{changes:{language:"es",prompt:"private fixture prompt"}})
    assert.equal(cli(["forms","file"]).values.language,"es")
    assert.ok(cli(["forms","file"]).values.prompt.redacted)
    assert.equal(cli(["forms","youtube"]).values.language,"auto")
    const id=randomUUID()
    const document={record:{id,started:Date.now()-2000,ended:Date.now(),profile:"p",title:"private fixture title",
      groups:[],count:1,archived:false},parts:[{meeting:id,seq:1,kind:"speech",text:"private fixture transcript"}]}
    const entry=cli(["shared","create","--apply"],{id,document})
    const page=cli(["library","list","--search","fixture"])
    assert.equal(page.items[0]?.id,id)
    assert.ok(!JSON.stringify(page).includes("private"))
    const read=["library","read",id,"--source","shared","--scope",entry.scope]
    cli(read,null,false)
    assert.equal(cli([...read,"--content","--search","transcript","--limit","5"]).text,"trans")
    cli(["library","export",id,"--source","shared","--output","fixture.txt","--content","--apply"])
    assert.equal(readFileSync(join(work,"fixture.txt"),"utf8"),"private fixture transcript")
    cli(["app","quit","--apply","--confirm"])
    await until(()=>app.exitCode!==null,"tray shutdown")
    assert.equal(app.exitCode,0)
    assert.equal(inspect().live,false)
    assert.equal(inspect().values.timerDelaySeconds,31)
    assert.equal(cli([...read,"--content"]).text,"private fixture transcript")
    return {coverage,verified:"offline and live settings, stats, forms, redaction and saved content"}
  } finally {
    if(app && app.exitCode===null) app.kill()
    rmSync(work,{recursive:true,force:true})
  }
}
if (process.argv[1]===fileURLToPath(import.meta.url))
  console.log(await checkControl(resolve(process.argv[2]||"build/kol")))
