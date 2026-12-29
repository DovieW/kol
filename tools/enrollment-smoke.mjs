// Loopback-only work enrollment. Use a disposable wallet and a fixture CA.
// No request or credential is sent to a real organization or provider.
import assert from "node:assert/strict"
import { execFile, execFileSync, spawn } from "node:child_process"
import { once } from "node:events"
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { createServer } from "node:https"
import { tmpdir } from "node:os"
import { join, resolve } from "node:path"
import { fileURLToPath } from "node:url"
import { setTimeout as delay } from "node:timers/promises"
import { promisify } from "node:util"

export async function checkEnrollment(executable, base=process.env, servicePort, adminPort) {
  const home=mkdtempSync(join(tmpdir(),"kol-enroll-"))
  const ca=join(home,"certs")
  mkdirSync(ca)
  const cert=join(ca,"test.crt")
  // Qt may ignore SSL_CERT_FILE. Make the fixture CA visible only to the
  // processes under test, never to the system or the user's real session.
  const prefix=["--die-with-parent","--ro-bind","/","/","--dev","/dev","--proc","/proc",
    "--bind",home,home,"--ro-bind",ca,"/etc/ssl/certs","--",executable]
  const key=join(home,"test.key")
  let app, server
  try {
    const env={...base, HOME:home, KOL_HOME:home, QT_QPA_PLATFORM:"xcb", WAYLAND_DISPLAY:"",
      PATH:home+":"+base.PATH, SSL_CERT_FILE:cert, SSL_CERT_DIR:home,
      XDG_RUNTIME_DIR:home, XDG_CURRENT_DESKTOP:"KolTest", XDG_STATE_HOME:home, XDG_CONFIG_HOME:home,
      XDG_CACHE_HOME:home, XDG_DATA_HOME:home, QT_QUICK_BACKEND:"software", QT_AUDIO_BACKEND:"pulseaudio",
      TRANSCRIBE_CONFIG_DIR:join(home,"forms"), TRANSCRIBE_STATE_DIR:join(home,"library")}
    for (const name of Object.keys(env)) if (name.endsWith("_KEY") || name.startsWith("AZURE_SPEECH")) delete env[name]
    execFileSync("openssl",["req","-x509","-newkey","rsa:2048","-keyout",key,"-out",cert,"-nodes",
      "-days","1","-subj","/CN=localhost","-addext","subjectAltName=IP:127.0.0.1"],{stdio:"ignore"})
    execFileSync("openssl",["rehash",ca],{stdio:"ignore"})
    writeFileSync(join(home,"secret-tool"),'#!/bin/sh\numask 077\nfile="$HOME/fixture"\n'+
      'case "$*" in *pending-custom-work-*) file="$HOME/pending" ;; esac\ncase "$1" in\n'+
      'lookup) test -f "$file" && cat "$file" ;;\n'+
      'store) cat > "$file" ;;\nclear) rm -f "$file" ;;\nesac\n',{mode:0o700})
    const prefs=join(home,"settings.json")
    writeFileSync(prefs,JSON.stringify({autoCatalog:false,cleanupPrompt:"private fixture prompt",
      paste:false,diagnosticsProvider:"off"}),{mode:0o600})
    const requests=[], reports=[]
    let ready=false, useService = Boolean(servicePort)
    const forward=async(req,res,body)=>{
      const headers={}
      if(req.url==="/v1/config") {
        headers["x-kol-features"]=req.headers["x-kol-features"] || ""
        headers["x-kol-user"]="tester"
        headers["x-kol-managed-key"]=req.headers["x-kol-managed-key"] || ""
        headers.authorization="Bearer 1234567890abcdefghijklmnopqrstuvwxyz"
      } else if(body) {
        headers.authorization="Bearer fixture-aggregate-test-authorization-only"
        headers["content-type"]=req.headers["content-type"]
      }
      const reply=await fetch("http://127.0.0.1:"+Number(servicePort)+req.url,
        {method:req.method, headers, body, redirect:"error"})
      if(body && reply.status===204) reports.push(JSON.parse(body))
      res.writeHead(reply.status,{"content-type":"application/json"}).end(await reply.text())
    }
    const config={version:1,name:"Work",gateway:"https://example.invalid/v1",speech:["voice-one","voice-two"],
      cleanup:["writer"],features:{featureCli:true,featureMeetings:false},gatewayKey:"private-fixture-credential"}
    const policy={schema:1,minimum:"99.0.0",recommended:"99.1.0",rollout:0,channel:"preview",paused:true}
    server=createServer({key:readFileSync(key),cert:readFileSync(cert)},async(req,res)=>{
      requests.push(req.url)
      assert.equal(req.headers.authorization,undefined)
      assert.equal(req.headers.cookie,undefined)
      if (req.url==="/v1/config" && !ready) return res.writeHead(403).end()
      if (useService && (req.url==="/v1/config" || req.url==="/v1/updates")) return forward(req,res)
      if (req.url==="/v1/config" || req.url==="/v1/updates")
        return res.writeHead(200,{"content-type":"application/json"}).end(JSON.stringify(req.url==="/v1/config"?config:policy))
      if (req.url==="/v1/health") {
        let bytes=""
        for await (const chunk of req) bytes+=chunk
        assert.ok(!bytes.includes("private") && !bytes.includes("example.invalid"))
        if (useService) return forward(req,res,bytes)
        reports.push(JSON.parse(bytes))
        return res.writeHead(204).end()
      }
      res.writeHead(404).end()
    })
    server.listen(0,"127.0.0.1")
    await once(server,"listening")
    const cli=async(...args)=>{
      const request=promisify(execFile)("bwrap",[...prefix,...args,"--json"],{env,cwd:home,timeout:15000})
      if(args.includes("--key-stdin")) request.child.stdin.end("fixture-replacement\n")
      const {stdout}=await request
      assert.ok(!stdout.includes(config.gatewayKey) && !stdout.includes("fixture-replacement"))
      const reply=JSON.parse(stdout)
      assert.ok(reply.ok,reply.error)
      return reply.data
    }
    const setup=["setup","--config-url","https://127.0.0.1:"+server.address().port,"--optional-config",
      "--organization","staff","--customer-id","demo","--diagnostics","auto","--network-proxy","direct",
      "--import","none","--apply"]
    const waiting=await cli(...setup)
    assert.ok(waiting.pendingEnrollment && waiting.sharing,waiting.configWarning)
    assert.ok(requests.includes("/v1/config"),waiting.configWarning)
    assert.equal(JSON.parse(readFileSync(prefs)).customProviders.length,0)
    assert.equal(JSON.parse(readFileSync(prefs)).featureCli,false)
    await assert.rejects(cli("history","list"))
    ready=true
    app=spawn("bwrap",[...prefix,"desktop","--tray"],{env,stdio:["ignore","ignore","inherit"]})
    for(let i=0;i<200 && !reports.some(r=>r.enrollment==="connected");i++) await delay(100)
    const state=await cli("organization","status")
    assert.ok(state.connected && !state.pending && state.managedKey,state.error || "Did not finish enrollment")
    const settings=JSON.parse(readFileSync(prefs))
    assert.equal(settings.model,"voice-one")
    assert.equal(settings.featureCli,true)
    assert.equal(settings.featureMeetings,false)
    assert.equal(settings.diagnosticsProvider,"off")
    assert.ok(!JSON.stringify(settings).includes(config.gatewayKey))
    assert.equal(JSON.parse(readFileSync(join(home,"fixture"),"utf8")).key,config.gatewayKey)
    const report=reports.find(r=>r.enrollment==="connected")
    assert.ok(report,"Missing connected health report "+JSON.stringify({state,requests,reports}))
    assert.equal(report.organization,"staff")
    assert.equal(report.account,"demo")
    assert.equal(report.credential,"ready")
    assert.deepEqual(report.usage,[])
    const release=await cli("update","status")
    assert.ok(release.belowMinimum && release.paused && release.managedChannel && !release.eligible)
    assert.equal(release.channel,"preview")
    const provider=state.providerId
    if (useService) {
      // Insert one synthetic, finished, shareable result into the disposable
      // library. Verify the same counts and latency reach the real Go service.
      const now=Date.now()
      const outcome={version:report.version,model:"voice-one",provider,sequence:1,created:now,
        finished:true,completed:true,firstTry:true,dispatched:true,dispatchMs:680,words:42,audioMs:12000}
      execFileSync("python3",["-c",`
import sqlite3,sys
with sqlite3.connect(sys.argv[1]) as db:
  db.execute("INSERT INTO outcomes(id,created,data,dirty,installation) VALUES ('fixture',?,?,1,?)",sys.argv[2:])
`,join(home,"dictations.sqlite3"),String(now),JSON.stringify(outcome),report.installation])
      await cli("organization","refresh")
      for(let i=0;i<120 && !reports.some(r=>r.usage.length);i++) await delay(100)
      const totals=reports.find(r=>r.usage.length)?.usage[0].totals
      assert.equal(totals?.words,42,JSON.stringify(reports))
      const admin="http://127.0.0.1:"+Number(adminPort)
      const people=await (await fetch(admin+"/api/people?days=7&q=demo")).json()
      assert.equal(people.People[0].Account,"demo")
      assert.equal(people.People[0].Totals.words,42)
      assert.equal(people.People[0].Totals.firstTry,1)
      assert.equal(people.Below,1)
      const publicUrl="http://127.0.0.1:"+Number(servicePort)
      assert.equal((await fetch(publicUrl+"/api/people")).status,404)
      console.log("Verified work enrollment, rollout and daily usage on the isolated Compose dashboard")
      useService=false
    }
    await cli("stats","sharing","--provider",provider,"--enabled","false","--apply")
    const count=reports.length
    config.gatewayKey="rotated-fixture-key"
    policy.paused=false
    const refresh=await cli("organization","refresh")
    assert.equal(refresh.sharing,false)
    await delay(800)
    assert.equal((await cli("update","status")).paused,false)
    assert.equal(JSON.parse(readFileSync(join(home,"fixture"),"utf8")).key,config.gatewayKey)
    assert.equal(reports.length,count)
    await cli("app","quit","--apply","--confirm")
    if(app.exitCode===null) await once(app,"exit")
    assert.equal(app.exitCode,0)
    const receipt=await cli("organization","reporting")
    assert.equal(receipt.sharing,false)
    assert.equal(receipt.lastHealth.state,"received")
    assert.equal(receipt.lastHealth.httpStatus,204)
    assert.equal(receipt.lastDiagnostics,null)
    const repeat=await cli(...setup)
    assert.equal(repeat.sharing,false)
    assert.equal(repeat.diagnosticsEnabled,false)
    const currentKey=()=>JSON.parse(readFileSync(join(home,"fixture"),"utf8")).key
    const stageReplacement=async()=>{
      ready=false
      const before=JSON.parse(readFileSync(prefs))
      const pending=await cli(...setup,"--key-stdin")
      assert.ok(pending.pendingEnrollment)
      assert.equal(currentKey(),config.gatewayKey)
      assert.ok(!readFileSync(prefs,"utf8").includes("fixture-replacement"))
      assert.equal(JSON.parse(readFileSync(join(home,"pending"),"utf8")).key,"fixture-replacement")
      assert.deepEqual(JSON.parse(readFileSync(prefs)).customProviders,before.customProviders)
      app=spawn("bwrap",[...prefix,"desktop","--tray"],{env,stdio:["ignore","ignore","inherit"]})
      for(let i=0;i<70;i++) {
        if((await cli("recording","status")).state==="Idle") break
        await delay(100)
      }
    }
    const close=async()=>{
      await cli("app","quit","--apply","--confirm")
      if(app.exitCode===null) await once(app,"exit")
      assert.equal(app.exitCode,0)
      assert.equal(existsSync(join(home,"pending")),false)
    }
    await stageReplacement()
    await cli("organization","cancel-pending","--apply")
    await close()
    assert.equal(currentKey(),config.gatewayKey)
    // A supplied replacement key cannot affect the old connection until
    // the configuration is available and accepted.
    await stageReplacement()
    ready=true
    delete config.gatewayKey
    const repaired=await cli("organization","refresh")
    assert.equal(repaired.pending,false)
    assert.equal(currentKey(),"fixture-replacement")
    await close()
    // The bootstrap itself can complete a deferred request on a later run.
    config.gatewayKey="fixture-before-rerun"
    await cli(...setup)
    await stageReplacement()
    await cli("app","quit","--apply","--confirm")
    if(app.exitCode===null) await once(app,"exit")
    ready=true
    delete config.gatewayKey
    assert.equal((await cli(...setup)).organizationSync,true)
    assert.equal(existsSync(join(home,"pending")),false)
    assert.equal(currentKey(),"fixture-replacement")
    // The old account must disappear immediately when a setup run opts
    // out, even while the service is unreachable and the old gateway works.
    ready=false
    const anonymous=[...setup.slice(0,4),"--no-identity","--sharing","on","--import","none","--apply"]
    const before=reports.length
    const anonymousPending=await cli(...anonymous)
    assert.equal(anonymousPending.pendingEnrollment,true)
    assert.equal(JSON.parse(readFileSync(prefs)).customProviders[0].litellm,undefined)
    app=spawn("bwrap",[...prefix,"desktop","--tray"],{env,stdio:["ignore","ignore","inherit"]})
    for(let i=0;i<120 && reports.length===before;i++) await delay(100)
    assert.ok(reports.length>before)
    assert.equal(reports.at(-1).enrollment,"pending")
    assert.equal(reports.at(-1).account,undefined)
    assert.equal(reports.at(-1).organization,undefined)
    assert.notEqual(reports.at(-1).installation,report.installation)
    await close()
    // Complete fresh setup even when the server has not supplied the
    // requested cleanup model yet.
    ready=true
    config.gatewayKey="fixture-voice-only"
    config.cleanup=[]
    writeFileSync(prefs,JSON.stringify({autoCatalog:false,autoUpdate:false}))
    const missingModel=await cli(...setup,"--cleanup","on")
    assert.equal(missingModel.pendingEnrollment,true)
    assert.match(missingModel.configWarning,/cleanup model/)
    assert.equal(currentKey(),"fixture-replacement")
    config.cleanup=["writer"]
    assert.equal((await cli(...setup,"--cleanup","on")).organizationSync,true)
    assert.equal(currentKey(),config.gatewayKey)
    assert.ok(requests.every(path=>["/v1/config","/v1/updates","/v1/health"].includes(path)))
    return "offline enrollment, idle recovery, health, policy, staged and managed key rotation, cancellation and identity opt-out"
  } finally {
    if (app && app.exitCode===null) app.kill()
    server?.closeAllConnections()
    server?.close()
    rmSync(home,{force:true,recursive:true})
  }
}
if (process.argv[1]===fileURLToPath(import.meta.url))
  console.log(await checkEnrollment(resolve(process.argv[2]||"build/kol"),process.env,process.argv[3],process.argv[4]))
