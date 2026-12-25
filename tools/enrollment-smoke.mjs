// Loopback-only work enrollment. Use a disposable wallet and a fixture CA.
// No request or credential is sent to a real organization or provider.
import assert from "node:assert/strict"
import { execFile, execFileSync, spawn } from "node:child_process"
import { once } from "node:events"
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { createServer } from "node:https"
import { tmpdir } from "node:os"
import { join, resolve } from "node:path"
import { fileURLToPath } from "node:url"
import { setTimeout as delay } from "node:timers/promises"
import { promisify } from "node:util"

export async function checkEnrollment(executable, base=process.env) {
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
    writeFileSync(join(home,"secret-tool"),'#!/bin/sh\numask 077\ncase "$1" in\n'+
      'lookup) test -f "$HOME/fixture" && cat "$HOME/fixture" ;;\n'+
      'store) cat > "$HOME/fixture" ;;\nclear) rm -f "$HOME/fixture" ;;\nesac\n',{mode:0o700})
    const prefs=join(home,"settings.json")
    writeFileSync(prefs,JSON.stringify({autoCatalog:false,cleanupPrompt:"private fixture prompt",
      paste:false,diagnosticsProvider:"off"}),{mode:0o600})
    const requests=[], reports=[]
    let ready=false
    const config={version:1,name:"Work",gateway:"https://example.invalid/v1",speech:["voice-one","voice-two"],
      cleanup:["writer"],gatewayKey:"private-fixture-credential"}
    const policy={schema:1,minimum:"99.0.0",recommended:"99.1.0",rollout:0,channel:"preview",paused:true}
    server=createServer({key:readFileSync(key),cert:readFileSync(cert)},async(req,res)=>{
      requests.push(req.url)
      assert.equal(req.headers.authorization,undefined)
      assert.equal(req.headers.cookie,undefined)
      if (req.url==="/v1/config" && !ready) return res.writeHead(403).end()
      if (req.url==="/v1/config" || req.url==="/v1/updates")
        return res.writeHead(200,{"content-type":"application/json"}).end(JSON.stringify(req.url==="/v1/config"?config:policy))
      if (req.url==="/v1/health") {
        let bytes=""
        for await (const chunk of req) bytes+=chunk
        assert.ok(!bytes.includes("private") && !bytes.includes("example.invalid"))
        reports.push(JSON.parse(bytes))
        return res.writeHead(204).end()
      }
      res.writeHead(404).end()
    })
    server.listen(0,"127.0.0.1")
    await once(server,"listening")
    const cli=async(...args)=>{
      const {stdout}=await promisify(execFile)("bwrap",[...prefix,...args,"--json"],{env,cwd:home,timeout:15000})
      assert.ok(!stdout.includes(config.gatewayKey))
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
    assert.equal((await cli("organization","reporting")).pending,true)
    ready=true
    app=spawn("bwrap",[...prefix,"desktop","--tray"],{env,stdio:["ignore","ignore","inherit"]})
    for(let i=0;i<200 && !reports.some(r=>r.enrollment==="connected");i++) await delay(100)
    const state=await cli("organization","status")
    assert.ok(state.connected && !state.pending && state.managedKey,state.error || "Did not finish enrollment")
    const settings=JSON.parse(readFileSync(prefs))
    assert.equal(settings.model,"voice-one")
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
    assert.ok(requests.every(path=>["/v1/config","/v1/updates","/v1/health"].includes(path)))
    return "offline enrollment, idle recovery, health, policy, key rotation and preserved opt-out"
  } finally {
    if (app && app.exitCode===null) app.kill()
    server?.closeAllConnections()
    server?.close()
    rmSync(home,{force:true,recursive:true})
  }
}
if (process.argv[1]===fileURLToPath(import.meta.url))
  console.log(await checkEnrollment(resolve(process.argv[2]||"build/kol")))
