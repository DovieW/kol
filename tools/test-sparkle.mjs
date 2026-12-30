// Only run in a disposable Mac runner. Exercise Kol's real updater on a
// writable copy with a loopback-only feed and a throwaway signing key.
import { strict as assert } from "node:assert"
import { execFileSync, spawn } from "node:child_process"
import { once } from "node:events"
import { createReadStream, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs"
import { createServer } from "node:http"
import { homedir, tmpdir } from "node:os"
import { basename, join } from "node:path"
import { setTimeout as delay } from "node:timers/promises"

export async function checkUpdate(source, publicKey, sign) {
  assert.equal(process.platform,"darwin")
  assert.equal(process.env.RUNNER_ENVIRONMENT,"github-hosted")
  assert.ok(process.env.RUNNER_TEMP && !process.env.KOL_HOME)
  const root = join(homedir(),"Library","Application Support","Kol")
  assert.ok(!existsSync(join(root,"settings.json")),"The updater fixture needs an empty runner profile")
  const temp = mkdtempSync(join(tmpdir(),"Kol update-"))
  const installed = join(temp,"Kol.app")
  const bin = join(installed,"Contents/MacOS")
  const imageDir = join(temp,"image")
  const target = join(imageDir,"Kol.app")
  const version = JSON.parse(readFileSync("package.json")).version
  const image = join(temp,"kol-"+version+"-macos-arm64.dmg")
  const requested = []
  const server = createServer((req,res)=>{
    requested.push(req.url)
    const feed = req.url==="/appcast.xml"
    if (!feed && req.url!=="/"+basename(image)) return res.writeHead(404).end()
    const path = feed ? join(temp,"appcast.xml") : image
    res.writeHead(200,{"content-length":statSync(path).size,
      "content-type":feed?"application/xml":"application/octet-stream"})
    createReadStream(path).pipe(res)
  })
  let app, output="", last
  const command=(program,...args)=>execFileSync(program,args,{encoding:"utf8",timeout:120000})
  const cli=(...args)=>{
    const packet = JSON.parse(execFileSync(join(bin,"kol-cli"),[...args,"--json"],{encoding:"utf8",timeout:6000}))
    assert.ok(packet.ok,packet.error)
    return packet.data
  }
  const revision = path=>command("plutil","-extract","CFBundleVersion","raw","-o","-",join(path,"Contents/Info.plist")).trim()
  try {
    server.listen(0,"127.0.0.1")
    await once(server,"listening")
    const origin="http://127.0.0.1:"+server.address().port
    mkdirSync(imageDir)
    // Only the test copies get a fixture key, an older bundle version and a
    // local feed. The packaged image retains its pinned production public key.
    for(const [path,v] of [[installed,"4.2.23"],[target,version]]) {
      command("ditto",source,path)
      const plist=join(path,"Contents/Info.plist")
      for(const [key,value] of Object.entries({CFBundleVersion:v,CFBundleShortVersionString:v,
        SUFeedURL:origin+"/appcast.xml",SUPublicEDKey:publicKey}))
        command("plutil","-replace",key,"-string",value,plist)
      command("codesign","--force","--sign","-",path)
      command("codesign","--verify","--strict","--deep",path)
    }
    command("hdiutil","create","-quiet","-volname","Kol Fixture","-srcfolder",imageDir,"-format","UDZO",image)
    sign(image,origin)
    mkdirSync(root,{recursive:true,mode:0o700})
    writeFileSync(join(root,"settings.json"),JSON.stringify({onboarded:false,paste:false,
      autoCatalog:false,featureRules:false,featureCli:true,autoUpdate:false}),{flag:"wx",mode:0o600})
    assert.equal(cli("recording","status").state,"Offline")
    app=spawn(join(bin,"Kol"),["desktop","--tray"],{stdio:["ignore","ignore","pipe"]})
    app.stderr.setEncoding("utf8").on("data",s=>output=(output+s).slice(-5000))
    for(let i=0;i<80 && cli("recording","status").state==="Offline";i++) await delay(150)
    assert.equal(cli("recording","status").state,"Idle")
    last=cli("update","status")
    assert.equal(last.installed,true)
    assert.equal(last.auto,false)
    assert.equal(revision(installed),"4.2.23")
    assert.equal(cli("update","check","--apply","--confirm").queued,"check")
    for(let i=0;i<240;i++) {
      await delay(500)
      if (app.exitCode!==null || app.signalCode) {
        if (existsSync(installed) && revision(installed)===version) break
        continue
      }
      if(i%4===0) {
        last=cli("update","status")
        if(["failed","current","deferred"].includes(last.lastResult) && !last.queued) break
      }
    }
    assert.ok(requested.includes("/appcast.xml"))
    assert.ok(requested.includes("/"+basename(image)))
    assert.equal(revision(installed),version,"Sparkle did not replace the disposable Kol bundle")
    command("codesign","--verify","--deep","--strict",installed)
    for(let i=0;i<80 && cli("recording","status").state==="Offline";i++) await delay(150)
    assert.equal(cli("recording","status").state,"Idle","Kol did not relaunch after the signed update")
    assert.ok(readFileSync(join(root,"updates.ini"),"utf8").includes("candidateSeal="))
    console.log("Sparkle downloaded, verified, installed and relaunched a signed Kol update.")
  } catch(error) {
    console.error({requested,last,output})
    throw error
  } finally {
    try { cli("app","quit","--apply","--confirm") } catch {}
    await delay(600)
    if(app && app.exitCode===null && !app.signalCode) app.kill()
    server.closeAllConnections()
    server.close()
    rmSync(temp,{recursive:true,force:true})
  }
}
