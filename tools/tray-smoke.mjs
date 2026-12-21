// Run a packaged resident with a disposable profile. No shortcuts, recording,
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
const env = { ...process.env, KOL_HOME: root, QT_LOGGING_RULES: "qt.multimedia.plugin.debug=true" }
for (const key of Object.keys(env)) {
  if (key.endsWith("_API_KEY") || key.startsWith("AZURE_SPEECH") ||
      ["QML_IMPORT_PATH", "QML2_IMPORT_PATH", "QT_PLUGIN_PATH", "QT_MEDIA_BACKEND"].includes(key)) delete env[key]
}
const run = (...args) => {
  const packet = JSON.parse(execFileSync(cli, [...args, "--json"], { env, timeout: 6000, windowsHide: true }))
  assert.ok(packet.ok)
  return packet.data
}
let child, logs = ""
try {
  writeFileSync(join(root, "settings.json"), JSON.stringify({
    onboarded: false, paste: false, autoCatalog: false, sourceChosen: true, featureRules: false,
  }))
  assert.equal(run("recording", "status").state, "Offline")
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
  console.log("Packaged tray and CLI OK", JSON.stringify(report))
} catch (error) {
  console.error(logs)
  throw error
} finally {
  if (child && child.pid && child.exitCode === null && child.signalCode === null) {
    const closed = once(child, "exit")
    child.kill()
    await closed
  }
  rmSync(root, { recursive: true, force: true, maxRetries: 8 })
}
