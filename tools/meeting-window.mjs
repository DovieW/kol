// Real resident + Qt window, connected only to the private PulseAudio instance
// and local fixture in linux-smoke.mjs. Screenshots contain synthetic Xvfb data.
import { execFileSync, spawnSync } from "node:child_process"
import { existsSync, writeFileSync, rmSync, statSync } from "node:fs"
import { join } from "node:path"
import { DatabaseSync } from "node:sqlite"
import assert from "node:assert/strict"
import { setTimeout as delay } from "node:timers/promises"

export async function meetingWindow({env,profile,work,executable,until,x,id,click,shot,status,processStats,children,pid}) {
  assert.equal(env.PULSE_SERVER,"unix:"+join(work,"sound"))
  assert.equal(env.KOL_ISOLATED_X11,"1")
  const pulse=(...args)=>execFileSync("pactl",["--server="+env.PULSE_SERVER,...args],{env}).toString().trim()
  const marker=join(work,"meeting-mode")
  writeFileSync(marker,"")
  const sink=pulse("load-module","module-null-sink","sink_name=kol_output","rate=16000","channels=1")
  pulse("set-default-sink","kol_output")
  const tone=pulse("load-module","module-sine","sink=kol_output","frequency=440")
  let db
  try {
    click(153,30)
    click(172,121)
    await delay(200)
    await shot(id,"meeting-setup")
    click(798,312)
    click(750,561)
    await until(()=>status().meetingRecording,"meeting recording")
    assert.equal(status().canStart,false)
    const recording=spawnSync(executable,["recording","start","--json"],{env,timeout:3000})
    assert.notEqual(recording.status,0)
    assert.match(JSON.parse(recording.stdout).error,/meeting/i)
    const path=join(profile,"meetings","meetings.sqlite3")
    db=new DatabaseSync(path,{readOnly:true,timeout:1500})
    const state=()=>db.prepare("SELECT * FROM meetings LIMIT 1").get()
    assert.equal(state().computer,1)
    assert.equal(state().captions,1)
    await delay(300)
    await shot(id,"meeting-recording")
    click(812,222)
    x("type","--delay",1,"Synthetic notes")
    await until(()=>state().notes==="Synthetic notes","meeting autosave")
    x("key","ctrl+w")
    let mini
    await until(()=>{
      try { mini=x("search","--onlyvisible","--name","^Kol meeting controls$").split("\n")[0]; return !!mini }
      catch {return false}
    },"floating controls while minimized")
    await shot(mini,"meeting-mini")
    const miniClick=(a,b)=>x("mousemove","--window",mini,a,b,"click",1)
    miniClick(166,25) // Mute just the mic.
    miniClick(249,25) // Capture the virtual display.
    await until(()=>db.prepare("SELECT count(*) AS n FROM pictures").get().n===1,"save screenshot")
    const active=processStats(pid)
    // Stop the tone after a phrase. Silence should commit captions without
    // having to wait for Finish or for the next maximum-length chunk.
    const samples = []
    const duration = Number(env.KOL_MEETING_SECONDS)
    if (duration > 5) {
      const wav = join(profile, "meetings", state().id, "audio-001.wav")
      const start = performance.now()
      const sample = () => {
        const stats = { resident: processStats(pid) }
        for (const match of children().matchAll(/(\d+)\s+(parec|kol-window|transcribe)\b/g)) {
          try { stats[match[2]] = processStats(Number(match[1])) }
          catch { /* A short-lived helper can exit during sampling. */ }
        }
        // The database only advances at phrase boundaries, up to 10 s apart.
        const { bytes: checkpoint, words } = state()
        const bytes = statSync(wav).size - 44
        samples.push({ ms: Math.round(performance.now() - start), bytes, checkpoint, words, stats })
      }
      sample()
      while (performance.now() - start < duration * 1000) {
        await delay(5000)
        sample()
        assert.ok(samples.at(-1).bytes > samples.at(-2).bytes, "meeting input stalled")
      }
      assert.ok(samples.at(-1).bytes - samples[0].bytes >= duration * 32000 * .9, "meeting audio missing")
    } else await delay(4900)
    pulse("unload-module",tone)
    await until(()=>state().words>0,"live captions from the local fixture",11000)
    assert.equal(state().status,"recording")
    const after=processStats(pid)
    miniClick(99,28)
    x("windowfocus",id)
    await delay(300)
    await shot(id,"meeting-captions")
    click(881,681) // Pause, keeping a durable draft.
    await until(()=>state().status==="draft" && !status().meetingRecording,"meeting draft")
    assert.ok(state().bytes>32000)
    await delay(350)
    await shot(id,"meeting-draft")
    click(879,682) // Review resume options.
    await shot(id,"meeting-resume")
    click(735,535)
    await until(()=>status().meetingRecording,"resume meeting")
    assert.equal(state().computer,0)
    await delay(480)
    click(995,683)
    await until(()=>state().status==="completed" && !status().meetingRecording,"finish meeting")
    await until(()=>!db.prepare("SELECT 1 FROM spans WHERE text IS NULL").get(),"last captions")
    assert.equal(db.prepare("SELECT count(*) AS n FROM takes WHERE closed").get().n,2)
    assert.equal(state().notes,"Synthetic notes")
    const words=state().words
    await delay(250)
    await shot(id,"meeting-finished")
    click(1020,31)
    await shot(id,"meeting-delete")
    assert.ok(existsSync(join(profile,"meetings",state().id)))
    click(627,405)
    await until(()=>!state(),"discard with explicit confirmation")
    await delay(300)
    return {words,active,after,...(samples.length && {samples})}
  } finally {
    db?.close()
    rmSync(marker,{force:true})
    pulse("unload-module",sink)
  }
}
