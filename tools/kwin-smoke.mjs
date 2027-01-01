// Exercise the *installed* launcher and KWin's restricted interfaces.
// Use a virtual output, a synthetic client, synthetic microphone and mock provider.
// No desktop or session-bus variables are inherited from the caller.
import assert from "node:assert/strict"
import { spawn, spawnSync } from "node:child_process"
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs"
import { tmpdir } from "node:os"
import { join, resolve } from "node:path"
import { setTimeout as delay } from "node:timers/promises"

assert.ok(process.argv[2], "Usage: node tools/kwin-smoke.mjs /path/to/installed/prefix [build/kwin_picker_test]")
const prefix = resolve(process.argv[2])
const input = process.argv[3]
const multi = input && process.env.KOL_TEST_MULTI === "1"
const executable = join(prefix, "bin", "kol")
const entry = "app.kol.dictation.desktop"
const launcher = readFileSync(join(prefix, "share/applications", entry), "utf8")
assert.ok(launcher.includes('Exec="' + executable + '" desktop'))
const work = mkdtempSync(join(tmpdir(), "kol-kwin-"))
const profile = join(work, "profile")
const env = {
  PATH: process.env.PATH, LD_LIBRARY_PATH: process.env.LD_LIBRARY_PATH, LANG: "C.UTF-8",
  XDG_RUNTIME_DIR: work, XDG_MENU_PREFIX: "plasma-", XDG_CURRENT_DESKTOP: "KDE",
  XDG_SESSION_TYPE: "wayland", XDG_CACHE_HOME: join(work, "cache"),
  XDG_CONFIG_HOME: join(work, "config"), XDG_DATA_HOME: join(work, "data"),
  XDG_STATE_HOME: join(work, "state"), PULSE_SERVER: "unix:" + join(work, "sound"),
  PULSE_RUNTIME_PATH: join(work, "pa"), QT_QPA_PLATFORM: "wayland",
  QT_QUICK_BACKEND: "software", QT_AUDIO_BACKEND: "pulseaudio", LIBGL_ALWAYS_SOFTWARE: "1",
  KOL_QUEUE_TEST: work, DESKTOP_MODS_BIN: join(work, "bridge.mjs"), KOL_HOME: profile,
}
const children = []
let failed
function run(exe, args, options = env) {
  const debug = process.env.KOL_DEBUG_VIRTUAL === "1"
  const child = spawn(exe, args, { env: options, stdio: ["ignore", "pipe", debug ? "inherit" : "ignore"] })
  child.on("error", error => { failed = error })
  children.unshift(child)
  return child
}
async function wait(condition, action) {
  const deadline = Date.now() + 8500
  do {
    if (failed) throw failed
    if (condition()) return
    await delay(50)
  } while (Date.now() < deadline)
  const status = cli("status")
  throw Error(action + " timed out (" + (status?.state || "unavailable") + ", " +
    (status?.jobs?.[0]?.issue || "no job") + ")")
}
function cli(cmd) {
  const r = spawnSync(executable, ["recording", cmd, "--json"], { env, timeout: 3000 })
  if (r.status !== 0) return null
  return JSON.parse(r.stdout).data
}
function stop(child) {
  if (!child.pid || child.exitCode !== null || child.signalCode) return
  return new Promise(resolve => {
    const timer = setTimeout(() => child.kill("SIGKILL"), 1800)
    child.once("exit", () => { clearTimeout(timer); resolve() })
    child.kill()
  })
}
try {
  mkdirSync(profile, { mode: 0o700 })
  mkdirSync(join(env.XDG_DATA_HOME, "applications"), { recursive: true })
  writeFileSync(join(env.XDG_DATA_HOME, "applications", entry), launcher)
  const helper = join(work, "kwin_picker_test")
  if (input) {
    writeFileSync(helper, readFileSync(input), { mode: 0o700 })
    writeFileSync(join(env.XDG_DATA_HOME, "applications", "kol.testinput.desktop"),
      '[Desktop Entry]\nType=Application\nName=Picker test\nExec="' + helper +
      '"\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\n')
  }
  const fixture = new URL("./fixture-bridge.mjs", import.meta.url)
  writeFileSync(env.DESKTOP_MODS_BIN, readFileSync(fixture), { mode: 0o700 })
  writeFileSync(join(work, "start-1"), "") // Skip the X11 fixture's retry barrier.
  const conf = join(work, "private-bus.conf")
  // No service activation: don't start the user's portal or wallet.
  writeFileSync(conf, '<busconfig><type>session</type><listen>unix:tmpdir=' + work +
    '</listen><policy context="default"><allow send_destination="*"/>' +
    '<allow receive_sender="*"/><allow own="*"/></policy></busconfig>')
  const bus = run("dbus-daemon", ["--config-file=" + conf, "--nofork", "--print-address=1"])
  bus.stdout.once("data", chunk => { env.DBUS_SESSION_BUS_ADDRESS = String(chunk).trim() })
  await wait(() => env.DBUS_SESSION_BUS_ADDRESS, "Private D-Bus")
  const act = gesture => {
    const result = spawnSync(helper, [gesture], { env, timeout: 4000 })
    assert.equal(result.status, 0, "Virtual KWin input: " + gesture)
  }
  run("kwin_wayland", ["--virtual", "--no-lockscreen", "--no-global-shortcuts", "--no-kactivities",
    ...(multi ? ["--output-count", "2"] : []),
    "--width", "800", "--height", "600", "--socket", "kol-virtual"])
  env.WAYLAND_DISPLAY = "kol-virtual"
  await wait(() => existsSync(join(work, env.WAYLAND_DISPLAY)), "Virtual KWin")
  run("pulseaudio", ["-n", ...(process.env.KOL_PULSE_MODULES ? ["--dl-search-path=" + process.env.KOL_PULSE_MODULES] : []),
    "--daemonize=no", "--exit-idle-time=-1",
    "-L", "module-native-protocol-unix socket=" + join(work, "sound") + " auth-anonymous=1",
    "-L", "module-sine-source source_name=kol_virtual_input0 rate=16000 frequency=440"])
  await wait(() => existsSync(join(work, "sound")), "Virtual audio")
  run("kdialog", ["--title", "Synthetic target", "--msgbox", "Example text"])
  const cases = [[2, "display"], [3, "window"]]
  if (input) {
    for (const i of [4, 5, 6]) writeFileSync(join(work, "start-" + i), "")
    cases.push([7, "areaAfter"], [8, "areaDuring", "escape"], [9, "areaDuring", "skip"])
    cases.push([10, "areaAfter", "overlap"])
    if (multi) cases.push([12, "areaAfter", "second"])
  }
  for (const [index, mode, gesture] of cases) {
    writeFileSync(join(profile, "settings.json"), JSON.stringify({
      minimumDictationMs: 0,
      onboarded: true, sourceChosen: true, openaiSource: "mods", paste: false, cleanup: true,
      screenEnabled: true, screenMode: mode, toggle: "", hold: "", send: "", open: "", pasteLast: "",
    }))
    const tray = run(executable, ["desktop", "--tray"])
    await wait(() => cli("status")?.state === "Idle", "Kol")
    await delay(500) // KWayland delivers the initial window asynchronously.
    assert.ok(cli("start")?.busy)
    if (mode === "areaAfter") {
      await wait(() => cli("status")?.state === "Recording", "Microphone")
      if (gesture === "second") {
        // Configure only the second output on the private virtual compositor.
        // The recording began on the first. The stop event must use the second.
        const result = spawnSync("/usr/bin/kscreen-doctor", ["output.Virtual-1.scale.1.25"], { env, timeout: 5000 })
        assert.equal(result.status, 0, "Scale the second virtual display")
        await delay(350)
        act("activate-second")
        const current = spawnSync("qdbus6", ["org.kde.KWin", "/KWin", "org.kde.KWin.activeOutputName"], { env, timeout: 3000 })
        assert.equal(String(current.stdout).trim(), "Virtual-1")
      }
      assert.ok(cli("stop"))
      if (gesture === "overlap") await wait(() => existsSync(join(work, "start-10")), "Deferred job")
      else await wait(() => cli("status")?.state === "Selecting", "Selection after recording")
      await delay(500)
      act(gesture === "second" ? "select-second" : "select")
      if (gesture === "overlap") {
        await wait(() => cli("status")?.jobs[0]?.hasImage, "First crop")
        assert.ok(cli("start")?.busy)
        await wait(() => cli("status")?.state === "Recording", "Second recording")
        assert.ok(cli("stop"))
        await wait(() => cli("status")?.jobs[1]?.state === "Selecting", "Second selection")
        await delay(500)
        act("skip")
        await wait(() => existsSync(join(work, "clean-11")), "Skip just the second crop")
      }
    } else {
      if (gesture) {
        await delay(900)
        act(gesture)
        await wait(() => cli("status")?.jobs[0]?.wantsImage === false, "Skip image only " + index)
        assert.equal(cli("status").state, "Recording")
      } else {
        await wait(() => cli("status")?.jobs[0]?.hasImage, mode + " image during recording")
        assert.match(cli("status").lastApp, /kdialog/i)
      }
      assert.ok(cli("stop"))
    }
    await wait(() => existsSync(join(work, "clean-" + index)), "Local cleanup " + index)
    await wait(() => cli("status")?.state === "Idle", "Saved result")
    await stop(tray)
    console.log(`KWin ${mode} (${gesture || "capture"}) and local cleanup passed`)
  }
} finally {
  for (const child of children) await stop(child)
  rmSync(work, { recursive: true, force: true })
}
