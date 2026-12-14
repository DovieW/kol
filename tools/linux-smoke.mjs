// Run via xvfb-run -a dbus-run-session -- node tools/linux-smoke.mjs build/kol
// Uses an explicit virtual device, private profile and the no-upload mic test.
import { spawn, execFileSync } from "node:child_process"
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { join, resolve } from "node:path"
import { tmpdir } from "node:os"
import { setTimeout as delay } from "node:timers/promises"
import assert from "node:assert/strict"

const executable = resolve(process.argv[2] || "build/kol")
const work = mkdtempSync(join(tmpdir(), "kol-smoke-"))
const profile = join(work, "profile")
const env = {
  // Do not let the production window or workbench see any real user state.
  ...process.env, KOL_HOME: profile, QT_AUDIO_BACKEND: "pulseaudio",
  TRANSCRIBE_STATE_DIR: join(work,"library"), TRANSCRIBE_CONFIG_DIR: join(work,"preferences"),
  QT_QUICK_BACKEND: "software",
  QT_QPA_PLATFORM: "xcb", XDG_RUNTIME_DIR: work, XDG_CACHE_HOME: join(work, "cache"),
  XDG_CONFIG_HOME: join(work, "config"), XDG_STATE_HOME: join(work, "state"),
  PULSE_SERVER: "unix:" + join(work, "sound"), PULSE_RUNTIME_PATH: join(work, "pa"),
  WAYLAND_DISPLAY: "", XDG_CURRENT_DESKTOP: "KolTest",
}
for (const key of Object.keys(env)) if (key.endsWith("_API_KEY") || key.startsWith("AZURE_SPEECH")) delete env[key]
const cli = (...args) => JSON.parse(execFileSync(executable, [...args, "--json"], { env, timeout: 4500 })).data
const until = async (predicate, what, timeout = 5000) => {
  const start = Date.now()
  while (!predicate()) {
    assert.ok(Date.now() - start < timeout, "Timed out: " + what)
    await delay(15)
  }
}
const processStats = pid => {
  const kb = Number(readFileSync("/proc/" + pid + "/smaps_rollup", "utf8").match(/^Pss:\s+(\d+)/m)[1])
  const stat = readFileSync("/proc/" + pid + "/stat", "utf8").split(" ")
  return { pssMiB: kb / 1024, ticks: Number(stat[13]) + Number(stat[14]) }
}
const terminate = async child => {
  if (!child || child.exitCode !== null || child.signalCode) return
  child.kill("SIGTERM")
  await until(() => child.exitCode !== null || child.signalCode, "cleanup")
}
const run = (file, args) => spawn(file, args, { env, stdio: ["ignore", "ignore", "inherit"] })
let sound, app, destination
try {
  assert.ok(/^:\d{2,}$/.test(env.DISPLAY) && env.DBUS_SESSION_BUS_ADDRESS && env.KOL_ISOLATED_X11 === "1",
    "Use xvfb-run -a dbus-run-session -- env KOL_ISOLATED_X11=1 node tools/linux-smoke.mjs")
  mkdirSync(profile, { mode: 0o700 })
  writeFileSync(join(profile, "settings.json"), JSON.stringify({
    onboarded: true, device: Buffer.from("kol_virtual_input0").toString("base64url"),
    appRules:[{app:"xmessage",provider:"groq",model:"whisper-large-v3",cleanup:true,cleanupPrompt:"Synthetic rewrite",autoEnter:true}],
  }))
  sound = run("pulseaudio", ["-n", ...(process.env.KOL_PULSE_MODULES ? ["--dl-search-path="+process.env.KOL_PULSE_MODULES] : []), "--daemonize=no", "--exit-idle-time=-1",
    "-L", "module-native-protocol-unix socket=" + join(work, "sound") + " auth-anonymous=1",
    "-L", "module-null-source source_name=kol_virtual_input0 rate=16000 channels=1 max_latency_msec=10"])
  await until(() => existsSync(join(work, "sound")), "virtual microphone")
  app = run(executable, ["desktop", "--tray"])
  const status = () => cli("recording", "status")
  await until(() => status().state === "Idle", "resident startup")
  execFileSync(executable, ["desktop", "--tray"], { env, timeout: 3500 })
  const data = { before: processStats(app.pid) }
  if (process.env.KOL_MAP) {
    const usage = {}
    let name
    for (const line of readFileSync("/proc/" + app.pid + "/smaps", "utf8").split("\n")) {
      if (/^[0-9a-f]+-/.test(line)) name = line.trimEnd().split(" ").at(-1).split("/").at(-1)
      if (line.startsWith("Pss:")) usage[name] = (usage[name] || 0) + Number(line.split(/\s+/)[1])
    }
    data.mappingKiB = Object.entries(usage).sort((a,b) => b[1]-a[1]).slice(0,20)
  }
  for (let i = 0; i < Number(process.env.KOL_SAMPLES || 5); i++) {
    assert.equal(cli("recording", "test").test, true)
    await until(() => status().state === "Recording", "first frame")
    assert.equal(cli("recording", "stop").busy, true)
    await until(() => status().state === "Idle", "mic test completion")
    assert.deepEqual(cli("history", "list"), [])
  }
  data.firstFrameMs = cli("diagnostics").events.filter(e => e.event === "FirstAudio").map(e => e.metric)
  assert.equal(data.firstFrameMs.length, Number(process.env.KOL_SAMPLES || 5))
  const sorted = [...data.firstFrameMs].sort((a,b) => a-b)
  data.p95Ms = sorted[Math.ceil(sorted.length * .95)-1]
  data.after = processStats(app.pid)
  assert.doesNotMatch(readFileSync("/proc/" + app.pid + "/maps","utf8"), /libffmpegmediaplugin|libQt6Quick\.so|WebKit/)
  if (process.env.KOL_INTEGRATION) {
    const { DatabaseSync } = await import("node:sqlite")
    const x = (...args) => execFileSync("xdotool", args.map(String), {
      env, timeout:3000, stdio:["ignore","pipe","ignore"]
    }).toString().trim()
    const children = () => {
      try {
        return execFileSync("ps", ["--ppid", String(app.pid), "-o", "pid=,comm="],{env}).toString()
      } catch { return "" }
    }
    const open = async () => {
      execFileSync(executable, ["desktop"], {env,timeout:4000})
      let window
      await until(() => {
        try { window = x("search","--onlyvisible","--name","^Kol$").split("\n")[0]; return !!window }
        catch { return false }
      },"window open")
      x("windowfocus",window)
      return window
    }
    const close = async () => {
      x("key","ctrl+w")
      await until(()=>!/(kol-window|transcribe)/.test(children()),"release UI and file engine")
      assert.equal(status().state,"Idle")
    }
    const id = await open()
    const click = (a,b)=>x("mousemove","--window",id,a,b,"click",1)
    assert.doesNotMatch(children(), /transcribe/)
    click(1020,90) // Dismiss the completed microphone test notice.
    click(306,34)
    const dbPath = join(work,"library","library.sqlite3")
    await until(()=>existsSync(dbPath),"workbench database")
    const db = new DatabaseSync(dbPath,{readOnly:true})
    try {
      await until(()=>db.prepare("SELECT 1 FROM sqlite_master WHERE name='run_owners'").get(),"database initialization")
      await delay(200)
      const fixture = join(work,"sample.wav")
      writeFileSync(fixture, "test draft; not a recording")
      click(450,178)
      x("type","--delay",1,fixture)
      click(887,669) // Save draft; never start a paid run.
      if (env.KOL_WINDOW_SHOTS) {
        await delay(250)
        execFileSync("import",["-window",id,join(env.KOL_WINDOW_SHOTS,"draft.png")],{env})
      }
      await until(()=>db.prepare("SELECT 1 FROM runs WHERE status='draft'").get(),"persist local GUI draft")
      assert.equal(db.prepare("SELECT locator FROM sources").get().locator,fixture)
      await delay(200)
      click(182,32)
      await until(()=>!children().includes("transcribe"),"release engine on leaving Transcribe")
      data.windowMiB = processStats(Number(children().match(/(\d+)\s+kol-window/)[1])).pssMiB
      await close()
      await open()
      await close()
      // A bare X server has no keyboard focus once the last top-level
      // window closes. Give it a destination as a window manager would.
      destination = run("xmessage",["-title","Kol test target","Synthetic keyboard destination"])
      let target
      await until(()=>{
        try { target=x("search","--onlyvisible","--name","^Kol test target$"); return !!target }
        catch { return false }
      },"destination window")
      x("windowfocus",target)
      // Some XKB layouts expose additional symbols on F3; xdotool by
      // name can inadvertently add Alt. Use the actual unmodified keycode.
      const keycode = key => {
        const map = execFileSync("xmodmap",["-pke"],{env}).toString()
        const line = map.split("\n").map(s=>s.trim().split(/\s+/)).find(parts=>parts[3] === key)
        assert.ok(line,key)
        return line[1]
      }
      x("key",keycode("F3"))
      await until(()=>status().state==="Recording","keyboard dictation")
      const history = new DatabaseSync(join(profile,"dictations.sqlite3"),{readOnly:true})
      try {
        const row=history.prepare("SELECT request FROM dictations WHERE id=?").get(status().id)
        const request=JSON.parse(Buffer.from(row.request).toString())
        assert.equal(request.provider,"groq")
        assert.equal(request.model,"whisper-large-v3")
        assert.equal(request.cleanupPrompt,"Synthetic rewrite")
        assert.equal(request.autoEnter,undefined)
        assert.equal(request.appRules,undefined)
      } finally { history.close() }
      const escape = "Escape"
      x("keydown",escape,"sleep","0.8","keyup",escape)
      await until(()=>status().state==="Idle","hold to cancel")
      assert.deepEqual(cli("history","list"),[])
      assert.doesNotMatch(children(),/kol-window|transcribe/)
      data.trayAfterUi = processStats(app.pid)
    } finally { db.close() }
  }
  if (process.env.KOL_IDLE_SECONDS) {
    const seconds = Number(process.env.KOL_IDLE_SECONDS)
    const hz = Number(execFileSync("getconf", ["CLK_TCK"]))
    const startIdle = processStats(app.pid)
    const started = performance.now()
    await delay(seconds * 1000)
    data.idle = processStats(app.pid)
    data.cpuPercent = 100000 * (data.idle.ticks - startIdle.ticks) / (hz * (performance.now()-started))
  }
  console.log(JSON.stringify(data))
} finally {
  await terminate(destination)
  await terminate(app)
  await terminate(sound)
  rmSync(work, { recursive: true, force: true })
}
