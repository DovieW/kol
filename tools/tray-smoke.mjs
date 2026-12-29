// Run a packaged resident and its window with a disposable profile. No shortcuts, recording,
// Accessibility prompt, provider calls or writes to an installed profile.
import assert from "node:assert/strict"
import { execFileSync, spawn } from "node:child_process"
import { once } from "node:events"
import { mkdtempSync, rmSync, writeFileSync } from "node:fs"
import { tmpdir } from "node:os"
import { join, resolve } from "node:path"
import { setTimeout as delay } from "node:timers/promises"

const [desktop, cli] = process.argv.slice(2).map(path => resolve(path))
assert.ok(desktop && cli)
const root = mkdtempSync(join(tmpdir(), "Kol tray-"))
const env = { ...process.env, KOL_HOME: root, TRANSCRIBE_STATE_DIR: join(root, "workbench"),
  QT_LOGGING_RULES: "qt.multimedia.plugin.debug=true" }
for (const key of Object.keys(env)) {
  if (key.endsWith("_API_KEY") || key.startsWith("AZURE_SPEECH") ||
      ["QML_IMPORT_PATH", "QML2_IMPORT_PATH", "QT_PLUGIN_PATH", "QT_MEDIA_BACKEND", "QT_QPA_PLATFORM_PLUGIN_PATH",
       "DYLD_FRAMEWORK_PATH", "DYLD_LIBRARY_PATH"].includes(key)) delete env[key]
}
if (process.platform === "win32") {
  const path = Object.keys(env).find(key => key.toLowerCase() === "path")
  if (path && env.QT_ROOT_DIR) env[path] = env[path].split(";").filter(folder =>
    !folder.toLowerCase().startsWith(env.QT_ROOT_DIR.toLowerCase())).join(";")
}
const run = (...args) => {
  const packet = JSON.parse(execFileSync(cli, [...args, "--json"], { env, timeout: 6000, windowsHide: true }))
  assert.ok(packet.ok)
  return packet.data
}
let child, windowPid, logs = ""
try {
  writeFileSync(join(root, "settings.json"), JSON.stringify({
    featureCli:true, featureMeetings:true, featureFiles:true, featureYouTube:true,
    onboarded: false, paste: false, autoCatalog: false, sourceChosen: true, featureRules: false,
  }))
  const offline = run("recording", "status")
  assert.equal(offline.state, "Offline")
  assert.equal(offline.windowOpen, false)
  const start = performance.now()
  child = spawn(desktop, ["desktop", "--tray"], { env, windowsHide: true, stdio: ["ignore", "ignore", "pipe"] })
  child.stderr.setEncoding("utf8").on("data", chunk => { logs = (logs + chunk).slice(-8192) })
  let status
  do {
    await delay(40)
    assert.equal(child.exitCode, null, "Resident exited on launch")
    assert.ok(performance.now() - start < 12000, "Resident did not accept commands")
    status = run("recording", "status")
  } while (status.state === "Offline")
  const readyMs = Math.round(performance.now() - start)
  assert.equal(status.state, "Idle")
  assert.equal(status.windowOpen, false)
  assert.equal(status.recording, false)
  assert.equal(status.warm, false)
  assert.deepEqual(run("history", "list"), [])
  assert.doesNotMatch(logs, /loading.*ffmpeg|using.*ffmpeg/i)
  const report = { readyMs }
  if (process.platform === "win32") {
    const script = `$p = Get-Process -Id ${child.pid} -ErrorAction Stop
      if ($p.Modules.ModuleName -match 'ffmpegmediaplugin|avcodec-') { throw 'Unexpected FFmpeg dependency in the tray' }
      $p.PrivateMemorySize64`
    report.privateMiB = Math.round(Number(execFileSync("pwsh", ["-NoProfile", "-NonInteractive", "-Command", script],
      { env, encoding: "utf8", timeout: 10000 })) / 1048576)
  } else {
    report.residentMiB = Math.round(Number(execFileSync("ps", ["-o", "rss=", "-p", String(child.pid)],
      { env, encoding: "utf8", timeout: 4000 })) / 1024)
  }
  // Normal second-instance activation must attach the real window over the
  // resident's socket. The isolated QML fixture uses a different pipe server.
  if (process.platform === "win32") {
    await delay(2200) // Let the tray prepare the QML cache without opening a window.
    assert.equal(run("recording","status").windowOpen,false)
  }
  const opening = performance.now()
  execFileSync(desktop, ["desktop"], { env, timeout: 10000, windowsHide: true })
  do {
    await delay(80)
    assert.equal(child.exitCode, null, "Resident exited while opening the window")
    status = run("recording", "status")
    assert.ok(performance.now() - opening < 15000, "Installed window never initialized")
  } while (!status.windowOpen)
  report.windowMs = Math.round(performance.now() - opening)
  const activation = () => execFileSync(desktop, ["desktop"], {env, timeout:10000, windowsHide:true})
  activation()
  activation()
  await delay(700)
  status = run("recording", "status")
  assert.equal(status.windowOpen, true, "Installed window disconnected during startup")
  assert.equal(status.state, "Idle")
  assert.equal(status.warm, false)
  // Confirm the process belongs to this instance and exits before an
  // installer upgrade or disk-image detach can race its shutdown.
  const opts = { env, encoding: "utf8", timeout: 10000 }
  const id = process.platform === "win32"
    ? execFileSync("pwsh", ["-NoProfile", "-NonInteractive", "-Command",
        `(Get-Process -Name kol-window | Where-Object { $_.Parent.Id -eq ${child.pid} }).Id`], opts)
    : execFileSync("pgrep", ["-P", String(child.pid), "-x", "kol-window"], opts)
  assert.match(id.trim(), /^\d+$/)
  windowPid = Number(id)
  report.timings = run("diagnostics").events.filter(e=>e.event.startsWith("Window")).map(e=>[e.event,e.metric])
  assert.ok(report.timings.some(([event])=>event==="WindowReactivated"))
  if (process.platform === "win32") {
    assert.ok(report.timings.some(([event])=>event==="WindowPrepared"))
    assert.ok(report.timings.some(([event])=>event==="WindowResponsive"))
  }
  console.log("Packaged tray, CLI and window OK", JSON.stringify(report))
} catch (error) {
  console.error(logs)
  throw error
} finally {
  if (child && child.pid && child.exitCode === null && child.signalCode === null) {
    const closed = once(child, "exit")
    child.kill()
    await closed
  }
  if (windowPid) {
    const deadline = performance.now() + 6000
    for (;;) {
      try { process.kill(windowPid, 0) } catch (error) {
        if (error.code === "ESRCH") break
        throw error
      }
      assert.ok(performance.now() < deadline, "Installed window outlived its tray")
      await delay(60)
    }
  }
  rmSync(root, { recursive: true, force: true, maxRetries: 8 })
}
