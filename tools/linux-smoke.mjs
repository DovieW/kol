// Run via xvfb-run -a dbus-run-session -- node tools/linux-smoke.mjs build/kol
// Uses an explicit virtual device, private profile and the no-upload mic test.
import { spawn, spawnSync, execFile, execFileSync } from "node:child_process"
import { promisify } from "node:util"
import { createServer } from "node:net"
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
  ...process.env, HOME: work, KOL_HOME: profile, QT_AUDIO_BACKEND: "pulseaudio",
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
const shot = async (id,name)=>{
  if (!env.KOL_WINDOW_SHOTS) return
  await delay(110)
  execFileSync("import",["-window",id,join(env.KOL_WINDOW_SHOTS,name+".png")],{env,timeout:3000})
}
const run = (file, args) => spawn(file, args, { env, stdio: ["ignore", "ignore", "inherit"] })
let sound, app, destination, alternate
try {
  assert.ok(/^:\d{2,}$/.test(env.DISPLAY) && env.DBUS_SESSION_BUS_ADDRESS && env.KOL_ISOLATED_X11 === "1",
    "Use xvfb-run -a dbus-run-session -- env KOL_ISOLATED_X11=1 node tools/linux-smoke.mjs")
  mkdirSync(profile, { mode: 0o700 })
  const queue = env.KOL_TEST_QUEUE_EDITOR
  const capture = env.KOL_TEST_CAPTURE === "1"
  if (capture) assert.ok(!queue && !env.KOL_INTEGRATION, "Use a separate process for the capture fixture")
  if (queue || capture) {
    env.KOL_QUEUE_TEST = work
    env.DESKTOP_MODS_BIN = join(work, "bridge.mjs")
    writeFileSync(env.DESKTOP_MODS_BIN, readFileSync(new URL("./fixture-bridge.mjs", import.meta.url)), { mode: 0o700 })
  }
  // Exercise an already configured profile with discard-on-cancel enabled.
  writeFileSync(join(profile, "microphones.ini"), "[General]\nsetupShown=true\n")
  writeFileSync(join(profile, "settings.json"), JSON.stringify({
    minimumDictationMs: 0,
    featureCli:true, featureMeetings:true, featureFiles:true, featureYouTube:true,
    shortcutBindings:{start:["F3"],stop:["F3"],send:["F4"],cancel:["Esc"]}, shortcutHoldMs:{Esc:600},
    onboarded: true, keepCanceledAudio: false, device: Buffer.from("kol_virtual_input0").toString("base64url"),
    ...(capture && { sourceChosen:true, openaiSource:"mods", groqSource:"mods", keepAudio:true, keepText:true,
      warmSeconds:15, preRoll:env.KOL_PREROLL==="1", paste:false, cleanup:false, screenEnabled:true,
      siteRules:[
        {pattern:"https://example.test/photo",provider:"groq",model:"whisper-large-v3",
          cleanup:true,cleanupPrompt:"Photo notes",screenMode:"display"},
        {pattern:"https://example.test/text",cleanup:true,cleanupPrompt:"Text notes"},
      ],
      style:env.KOL_PILL || "studio", scale:Number(env.KOL_SIZE || 100) }),
    // This fixture exercises the explicit retry and copy prompt. The default
    // silently retains the result in history while Kol has focus.
    ...(queue && { allowCrossAppEnter:false, pauseOnKolFocus:true, sourceChosen:true, openaiSource:"mods", groqSource:"mods", cleanup:true,
      shortcutBindings:{start:["F3","F5"],stop:["F3"],ruleStop:["F5"],send:["F4"],cancel:["Esc"]},
      microphones:[1,2].map(i=>({id:Buffer.from("kol_virtual_input"+i).toString("base64url"),
        name:"Studio "+i,enabled:i===2})),
      screenEnabled:true, screenMode:"display" }),
    appRules:[{app:"xmessage",provider:"groq",model:"whisper-large-v3",cleanup:true,cleanupPrompt:"Synthetic rewrite",autoEnter:true},
      {app:"KolAuto",autoEnter:true,screenMode:"off",cleanup:false},
      {app:"KolOff",autoEnter:false,screenMode:"off",cleanup:false},
      {app:"KolCrop",screenMode:"areaAfter"}, {app:"KolEsc",screenMode:"areaDuring"}, {app:"KolNoImage",screenMode:"off"}],
  }))
  sound = run("pulseaudio", ["-n", ...(process.env.KOL_PULSE_MODULES ? ["--dl-search-path="+process.env.KOL_PULSE_MODULES] : []), "--daemonize=no", "--exit-idle-time=-1",
    "-L", "module-native-protocol-unix socket=" + join(work, "sound") + " auth-anonymous=1",
    ...(capture
      ? ["-L", "module-null-sink sink_name=kol_signal rate=16000 channels=1",
         "-L", "module-remap-source source_name=kol_virtual_input0 master=kol_signal.monitor",
         "-L", "module-sine sink=kol_signal frequency=440"]
      : ["-L", "module-null-source source_name=kol_virtual_input0 rate=16000 channels=1 max_latency_msec=10"])])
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
    if (i === 0) {
      const stop = spawnSync(executable, ["setup", "--stop", "--json"], { env, timeout: 4500 })
      assert.equal(stop.status, 1)
      assert.match(JSON.parse(stop.stdout).error, /Kol is busy/)
      assert.equal(status().state, "Recording", "Setup interrupted an active recording")
    }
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
  // Measure the running tray before integration closes it with Ctrl+Q.
  if (process.env.KOL_IDLE_SECONDS) {
    const seconds = Number(process.env.KOL_IDLE_SECONDS)
    const hz = Number(execFileSync("getconf", ["CLK_TCK"]))
    const startIdle = processStats(app.pid)
    const started = performance.now()
    await delay(seconds * 1000)
    data.idle = processStats(app.pid)
    data.cpuPercent = 100000 * (data.idle.ticks - startIdle.ticks) / (hz * (performance.now()-started))
  }
  if (capture) {
    const { capturePerformance } = await import("./capture-perf.mjs")
    data.capture = await capturePerformance({ env, cli, status, until, processStats, pid:app.pid })
    // Simulate two tabs in one focused X11 window. The virtual display, audio,
    // rule bridge and provider all live inside this isolated test.
    const { DatabaseSync } = await import("node:sqlite")
    const history = new DatabaseSync(join(profile, "dictations.sqlite3"), { readOnly:true })
    const x = (...args) => execFileSync("xdotool", args, { env, timeout:3000 }).toString().trim()
    destination = run("xmessage", ["-title", "Kol test tabs", "Synthetic destination"])
    let window, tab
    await until(() => {
      try { window = x("search", "--onlyvisible", "--name", "^Kol test tabs$"); return !!window }
      catch { return false }
    }, "simulated browser")
    x("set_window", "--class", "Chromium", window, "windowfocus", "--sync", window)
    const browser = createServer(socket => {
      socket.end(JSON.stringify({ token:tab, rule:{}, matches:["https://example.test/" + tab] }) + "\n")
    })
    await new Promise(resolve => browser.listen(join(profile, "session.sock.web"), resolve))
    const recording = async op => JSON.parse((await promisify(execFile)(executable,
      ["recording", op, "--json"], { env, timeout:4500 })).stdout).data
    try {
      for (const [from, to] of [["text","photo"], ["photo","text"]]) {
        const fault = to === "photo" ? "unconfirmed" : "provider_429"
        writeFileSync(join(work, "fail-once-" + fault), "")
        tab = from
        await recording("start")
        await until(() => status().state === "Recording", "site recording")
        const id = status().id
        if (from === "photo") await until(() => status().jobs[0]?.hasImage, "original image")
        await delay(350)
        tab = to
        await recording("stop")
        // Keep the socket responsive through the focus checks around capture.
        for (let i = 0; i < 150; ++i) {
          const snapshot = await recording("status")
          assert.notEqual(snapshot.state, "NeedsAttention", "recover without prompting")
          if (snapshot.state === "Idle") break
          await delay(30)
        }
        assert.ok(existsSync(join(work, "fail-once-" + fault + "-sent")))
        const row = history.prepare("SELECT model,raw,cleaned,request FROM dictations WHERE id=?").get(id)
        assert.equal(row.model, to === "photo" ? "whisper-large-v3" : "gpt-transcribe")
        const audio = join(profile, "audio", id)
        await until(() => existsSync(audio+".opus") && !existsSync(audio+".wav"), "retained Opus recording")
        assert.equal(readFileSync(audio+".opus").toString("ascii",0,4),"OggS")
        assert.equal(row.raw, "Synthetic dictation")
        assert.equal(row.cleaned, to === "photo" ? "Photo notes with image" : "Text notes without image")
        assert.doesNotMatch(Buffer.from(row.request).toString(), /example\.test|iVBORw0KGgo|\/9j\/|"image"/)
      }
      const attempts = cli("diagnostics").events.filter(e => e.event.startsWith("Transcription"))
      assert.deepEqual(attempts.map(e=>e.reason || e.event),
        ["Unconfirmed", "TranscriptionAutoRetry", "RateLimited", "TranscriptionAutoRetry"])
      // Send the lock signal only on this test's isolated session bus.
      assert.equal(status().warm, true)
      await recording("start")
      await until(() => status().state === "Recording", "recording before lock")
      assert.equal(status().startup.reused, true)
      // PulseAudio also lists the permanent remap module (no client ID).
      const capturing = () => execFileSync("pactl",["--server="+env.PULSE_SERVER,"list","short","source-outputs"],{env})
        .toString().split("\n").some(line=>/^\d+\t\d+\t\d+\t/.test(line))
      assert.ok(capturing())
      const interrupted = status().id
      execFileSync("dbus-send", ["--session","--type=signal","/org/freedesktop/ScreenSaver",
        "org.freedesktop.ScreenSaver.ActiveChanged","boolean:true"], {env, timeout:3000})
      await until(() => status().state === "Idle" && !status().warm, "release microphone on lock")
      assert.equal(history.prepare("SELECT id FROM dictations WHERE id=?").get(interrupted),undefined)
      await until(() => !capturing(), "release all audio clients")
      data.lock = "active capture and warm input released"
      data.routing = "new tab transcription and cleanup, explicit image only"
      data.recovery = "unconfirmed and rate-limited submissions retried once"
    } finally {
      browser.close()
      history.close()
    }
  }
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
        try {
          const pid = children().match(/(\d+)\s+kol-window/)?.[1]
          if (!pid) return false
          window = x("search","--all","--onlyvisible","--pid",pid,"--name","^Kol$").split("\n")[0]
          return !!window
        }
        catch { return false }
      },"window open")
      x("windowfocus","--sync",window)
      assert.equal(x("getwindowfocus"),window)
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
    await delay(270)
    await shot(id,"library")
    click(1020,90) // Dismiss the completed microphone test notice.
    if (queue) {
      const { meetingWindow }=await import("./meeting-window.mjs")
      data.meeting=await meetingWindow({env,profile,work,executable,until,x,id,click,shot,status,processStats,children,pid:app.pid})
    }
    click(153,30) // New → Transcribe a file.
    await shot(id,"new")
    click(171,165)
    await shot(id,"file-form")
    const dbPath = join(work,"library","library.sqlite3")
    await until(()=>existsSync(dbPath),"workbench database")
    const db = new DatabaseSync(dbPath,{readOnly:true,timeout:1500})
    try {
      await until(()=>db.prepare("SELECT 1 FROM sqlite_master WHERE name='run_owners'").get(),"database initialization")
      await delay(200)
      const fixture = join(work,"sample.wav")
      writeFileSync(fixture, "test draft; not a recording")
      click(450,178)
      x("type","--delay",1,fixture)
      click(901,685) // Save draft; never start a paid run.
      if (env.KOL_WINDOW_SHOTS) {
        await delay(250)
        execFileSync("import",["-window",id,join(env.KOL_WINDOW_SHOTS,"draft.png")],{env})
      }
      await until(()=>db.prepare("SELECT 1 FROM runs WHERE status='draft'").get(),"persist local GUI draft")
      assert.equal(db.prepare("SELECT locator FROM sources").get().locator,fixture)
      await delay(200)
      click(1024,32)
      await until(()=>!children().includes("transcribe"),"release engine on opening Settings")
      data.windowMiB = processStats(Number(children().match(/(\d+)\s+kol-window/)[1])).pssMiB

      // Exercise the real recording pill and settings IPC on the private microphone.
      const prefs = () => JSON.parse(readFileSync(join(profile,"settings.json"),"utf8"))
      const pillVisible = () => {
        try {
          return x("search","--onlyvisible","--pid",app.pid).split("\n").some(w =>
            x("getwindowgeometry","--shell",w).includes("WIDTH=242"))
        } catch { return false }
      }
      await shot(id,"settings")
      // Go through Settings and the resident. A successful worker probe or
      // a mocked test.formats reply alone misses rejected settings at launch.
      click(70,125)
      x("type","benchmark")
      x("key","Return")
      await delay(440)
      click(900,302) // Give the current configuration one difference from all off.
      await until(()=>prefs().nativeInput,"use native input for the benchmark")
      const benchmarkPrefs = prefs()
      click(843,384)
      await until(()=>status().comparing,"start microphone benchmark")
      assert.deepEqual(cli("history","list"),[])
      await shot(id,"benchmark")
      await until(()=>!status().busy && !status().comparing,"finish microphone benchmark",65000)
      assert.deepEqual(prefs(),benchmarkPrefs)
      assert.deepEqual(cli("history","list"),[])
      await shot(id,"benchmark-done")
      click(900,302)
      await until(()=>!prefs().nativeInput,"restore microphone format")
      click(166,126) // Clear the search.
      click(86,393) // Appearance.
      await shot(id,"appearance")
      click(841,400) // Style overlay.
      await shot(id,"overlays")
      cli("recording","test")
      await until(()=>status().state==="Recording" && pillVisible(),"live recording pill")
      click(959,556)
      await until(()=>prefs().visualSmoothness===100,"change smoothness while recording")
      click(944,186)
      x("key","End","Return")
      await until(()=>prefs().overlay==="off" && !pillVisible(),"hide recording pill")
      click(900,556)
      await until(()=>prefs().visualSmoothness===50,"adjust hidden recording pill")
      assert.ok(!pillVisible())
      click(944,186)
      x("key","Up","Up","Return")
      await until(()=>prefs().overlay==="bottom" && pillVisible(),"restore recording pill")
      assert.equal(status().state,"Recording")
      click(1004,50)
      cli("recording","stop")
      await until(()=>status().state==="Idle","end the same mic test")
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
      if (queue) {
        const pulse = (...args) => execFileSync("pactl", ["--server=" + env.PULSE_SERVER,...args], {env}).toString().trim()
        const list = what => pulse("list","short",what).split("\n").map(line => line.split("\t"))
        // The meeting uses silence to end a phrase. Supply real samples for
        // the transcription queue after the meeting and cancellation tests.
        const silent = list("modules").find(([,name]) => name === "module-null-source")
        pulse("unload-module",silent[0])
        pulse("load-module","module-null-sink","sink_name=kol_signal","rate=16000","channels=1")
        pulse("load-module","module-sine","sink=kol_signal","frequency=440")
        pulse("load-module","module-remap-source","source_name=kol_virtual_input0","master=kol_signal.monitor")
        await terminate(destination)
        destination = spawn(resolve(queue), ["--editor"], {
          env: { ...env, KOL_TEST_X11: "1" }, stdio: ["ignore", "pipe", "inherit"],
        })
        let events = ""
        destination.stdout.on("data", chunk => { events += chunk })
        await until(() => events.includes("READY"), "queue destination")
        const editor = x("search","--onlyvisible","--name","^Kol test editor$")
        x("windowfocus",editor)
        const f3 = keycode("F3")
        const ruleKey = keycode("F5")
        for (let i = 1; i <= 5; i++) {
          x("key",f3)
          await until(() => status().state === "Recording", "recording " + i)
          await until(() => status().jobs[i-1]?.hasImage, "capture " + i)
          x("key",f3)
          await until(() => existsSync(join(work,"start-" + i)), "submit " + i)
        }
        await until(() => {
          const snapshot = status()
          return snapshot.jobs[0]?.issue === "Transcription" &&
            snapshot.jobs.slice(1).every(job => job.state === "Waiting")
        }, "hold completed jobs for first retry", 10000)
        const blocked = status()
        assert.ok(existsSync(join(work, "rate-retried")))
        assert.equal(blocked.jobs[0].failure, "RateLimited")
        assert.equal(blocked.jobs.length, 5)
        assert.equal(blocked.capacity, 5)
        assert.equal(blocked.canStart, false)
        assert.equal(blocked.id, blocked.jobs[0].id)
        const reject = (...args) => {
          const result = spawnSync(executable, ["recording", ...args, "--json"], { env, timeout: 4500 })
          assert.equal(result.status, 1)
          return JSON.parse(result.stdout).error
        }
        assert.match(reject("start"), /Five dictations pending/)
        assert.match(reject("skip", blocked.jobs[1].id), /not first in line/)
        assert.match(reject("use-original", blocked.id), /available recovery action/)
        x("key", f3)
        await delay(90)
        assert.deepEqual(status().jobs, blocked.jobs)
        assert.equal(events.trim(), "READY")
        const overlay = x("search","--onlyvisible","--pid",app.pid).split("\n").find(window =>
          /^WIDTH=368$/m.test(x("getwindowgeometry","--shell",window)))
        assert.ok(overlay, "visible queue prompt")
        if (env.KOL_WINDOW_SHOTS)
          execFileSync("import",["-window",overlay,join(env.KOL_WINDOW_SHOTS,"queue.png")],{env})
        x("mousemove","--window",overlay,164,4*22+22,"click",1)
        await until(() => status().state === "Idle", "ordered queue drain", 10000)
        await until(() => events.includes("ORDERED"), "ordered paste into editor")
        assert.equal(cli("history","list").length, 5)
        assert.equal(status().jobs.length, 0)
        const historyDb = new DatabaseSync(join(profile,"dictations.sqlite3"),{readOnly:true})
        try {
          for (const row of historyDb.prepare("SELECT request FROM dictations").all())
            assert.doesNotMatch(Buffer.from(row.request).toString(), /iVBORw0KGgo|\/9j\/|"image"/)
        } finally { historyDb.close() }
        const attempts = cli("diagnostics").events.filter(e => e.event.startsWith("Transcription"))
        assert.deepEqual(attempts.map(e=>e.reason || e.event),
          ["RateLimited", "TranscriptionAutoRetry", "RateLimited", "TranscriptionManualRetry"])
        data.queue = "5 screenshots, automatic then manual retry, ordered paste"
        const begin = async className => {
          x("set_window","--class",className,editor,"windowfocus","--sync",editor)
          // Let the accessibility bus catch up with X focus before the shortcut.
          if (className === "KolAuto") await delay(300)
          x("key",className === "KolAuto" ? ruleKey : f3)
          await until(() => status().state === "Recording", className + " recording")
          assert.equal(status().lastApp, className)
        }
        const picker = () => {
          try {
            const root = x("getdisplaygeometry").split(" ")
            return x("search","--onlyvisible","--pid",app.pid).split("\n").find(window =>
              x("getwindowgeometry","--shell",window).includes("WIDTH="+root[0]+"\nHEIGHT="+root[1]))
          } catch { return null }
        }
        const expectClean = async i => {
          try { await until(() => existsSync(join(work,"clean-" + i)), "validated cleanup " + i) }
          catch (error) { console.error("Synthetic queue state", status()); throw error }
          await until(() => status().state === "Idle", "completed " + i)
        }
        await begin("KolCrop")
        assert.equal(status().jobs[0].hasImage, false)
        x("key",f3)
        await until(() => picker() && status().state === "Selecting", "select after recording")
        assert.equal(status().jobs[0].issue, "None")
        assert.equal(existsSync(join(work,"clean-7")),false)
        const prompt = x("search","--onlyvisible","--pid",app.pid).split("\n").find(window =>
          /^WIDTH=242$/m.test(x("getwindowgeometry","--shell",window)))
        assert.ok(prompt, "screenshot prompt")
        x("mousemove","--window",prompt,205,30)
        assert.ok(x("getmouselocation","--shell").includes("WINDOW="+prompt), "pill above the selector")
        if (env.KOL_WINDOW_SHOTS)
          execFileSync("import",["-window","root",join(env.KOL_WINDOW_SHOTS,"area.png")],{env})
        x("mousemove",100,300,"mousedown",1,"mousemove",200,380,"mouseup",1,"windowfocus",editor)
        await expectClean(7)
        await begin("KolEsc")
        await until(picker,"select during recording")
        x("windowfocus",picker(),"key","Escape")
        await until(() => !picker() && status().jobs[0]?.wantsImage === false, "cancel only the image")
        assert.equal(status().state, "Recording")
        x("windowfocus",editor,"key",f3)
        await expectClean(8)
        await begin("KolNoImage")
        assert.equal(status().jobs[0].wantsImage, false)
        x("key",f3)
        await expectClean(9)
        data.area = "crop, Esc during capture, per-app exclusion"
        // Move to a second application after stopping an auto-enter recording.
        // Unprotected paste follows focus, but the first app's Enter must not.
        alternate = spawn(resolve(queue), ["--editor"], {
          env: { ...env, KOL_TEST_X11:"1" }, stdio:["ignore","pipe","inherit"],
        })
        let second = ""
        alternate.stdout.on("data", chunk=>{ second += chunk })
        await until(()=>second.includes("READY"),"second editor")
        const other = x("search","--all","--onlyvisible","--pid",alternate.pid,"--name","^Kol test editor$").split("\n")[0]
        assert.notEqual(editor,other)
        x("set_window","--class","KolOff",other)
        await begin("KolAuto")
        x("key",ruleKey)
        await until(()=>existsSync(join(work,"start-10")),"first editor upload")
        x("windowfocus","--sync",other)
        writeFileSync(join(work,"changed-target"),"")
        await until(()=>status().state==="Idle" && second.includes("EDIT"),"paste in second editor")
        assert.ok(!second.includes("SENT"))
        data.autoEnter = "suppressed on destination change"

        await begin("KolOff")
        x("key",f3)
        await until(()=>status().jobs[0]?.issue==="Transcription","waiting for retry")
        const retryId = status().id
        await open()
        await delay(200)
        cli("recording","retry",retryId)
        await until(()=>status().jobs[0]?.issue==="Paste","block paste into Kol")
        assert.match(status().jobs[0].message,/Kol has focus/)
        // Let the library close before asking the resident for clipboard
        // delivery. That action also respects the active-window guard.
        x("key","ctrl+w")
        await until(()=>!status().windowOpen && !children().includes("kol-window"),"close recovery window")
        x("windowfocus","--sync",other)
        cli("recording","copy",retryId)
        await until(()=>status().state==="Idle","explicit copy instead")
        x("windowfocus",other,"key","ctrl+a","key","ctrl+v")
        await until(()=>second.includes("RECOVERED"),"recover result from clipboard")
        assert.ok(!second.includes("SENT"))
        data.recovery = "blocked self-paste and copied instead"

        // Control: staying in the original opted-in app must still request
        // Enter, even on desktops where AT-SPI cannot confirm the paste.
        await begin("KolAuto")
        x("key",ruleKey)
        await until(()=>events.includes("SENT") || status().jobs[0]?.issue==="Enter","auto-enter attempted")
        data.autoEnterControl = events.includes("SENT") ? "sent" : "awaiting manual verification"
        if (!events.includes("SENT")) cli("recording","skip",status().id)
        await until(()=>status().state==="Idle","finish auto-enter control")
        const entries = cli("history","list")
        assert.equal(entries.length,11)
        assert.deepEqual(cli("history","list","--offset","2","--limit","3"),entries.slice(2,5))
        // Only change the null devices of this test's private PulseAudio server.
        const primary = list("modules").find(([,name,params]) =>
          name === "module-remap-source" && params.includes("source_name=kol_virtual_input0 "))
        assert.ok(primary)
        for (const i of [1,2])
          pulse("load-module","module-null-source","source_name=kol_virtual_input"+i,"rate=16000","channels=1","max_latency_msec=10")
        const connected = i => {
          const source = list("sources").find(([,name])=>name==="kol_virtual_input"+i)
          return source && list("source-outputs").some(([,id])=>id===source[0])
        }
        cli("recording","test")
        await until(()=>connected(0) && status().state==="Recording","pinned virtual mic")
        const {id:sameId,startup} = status()
        assert.ok(startup.rate > 0)
        pulse("unload-module",primary[0])
        await until(()=>connected(2) && !connected(1),"switch past disabled mic")
        // Allow the backup input to deliver audio. Its first block belongs
        // to the same recording and must not replace the startup timings.
        await delay(350)
        assert.deepEqual(status().startup,startup)
        assert.equal(status().id, sameId)
        assert.equal(status().state, "Recording")
        cli("recording","stop")
        await until(()=>status().state==="Idle","mic fallback test completed")
        assert.equal(cli("history","list").length,entries.length)
        data.micFallback = "continued same recording on enabled backup"
      }
      data.trayAfterUi = processStats(app.pid)
      // Exercise normal window -> tray -> workbench shutdown, not only
      // the emergency signal path in the test cleanup.
      await open()
      x("key","ctrl+q")
      await until(()=>app.exitCode!==null || app.signalCode,"graceful shutdown")
      assert.equal(app.signalCode,null)
      assert.equal(app.exitCode,0)
      data.shutdown="clean"
      const { checkControl } = await import("./control-smoke.mjs")
      data.agent = await checkControl(executable,env)
    } finally { db.close() }
  }
  console.log(JSON.stringify(data))
} finally {
  await terminate(alternate)
  await terminate(destination)
  await terminate(app)
  await terminate(sound)
  rmSync(work, { recursive: true, force: true })
}
