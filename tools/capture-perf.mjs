// Called by linux-smoke.mjs inside private X11/PulseAudio with a synthetic
// provider. KOL_PERF_SECONDS extends each measurement for local profiling.
import assert from "node:assert/strict"
import { execFileSync, spawnSync } from "node:child_process"
import { setTimeout as delay } from "node:timers/promises"

export async function capturePerformance({ env, cli, status, until, processStats, pid }) {
  assert.equal(env.KOL_ISOLATED_X11, "1")
  const seconds = Number(env.KOL_PERF_SECONDS || 1)
  const hz = Number(execFileSync("getconf", ["CLK_TCK"]))
  const pill = () => spawnSync("xdotool", ["search", "--onlyvisible", "--name", "^Kol dictation$"],
    { env, timeout: 3000 }).status === 0
  const measure = async (ms = seconds * 1000) => {
    const before = processStats(pid)
    const start = performance.now()
    await delay(ms)
    const after = processStats(pid)
    const elapsed = performance.now() - start
    return {
      ms: Math.round(elapsed),
      cpuPercent: 100000 * (after.ticks - before.ticks) / (hz * elapsed),
      pssMiB: after.pssMiB,
    }
  }
  const result = { starts: [] }
  for (let i = 0; i < 9; i++) {
    const quick = i % 2 === 1
    cli("recording", quick ? "quick" : "start")
    await until(() => status().state === "Recording", "dictation")
    const timing = status().startup
    assert.equal(timing.reused, i !== 0)
    assert.equal(pill(), !quick)
    const timeline = ["dispatch", "discovery", "opened", "buffer", "saved"].map(k => timing[k])
    assert.deepEqual(timeline, [...timeline].sort((a,b) => a - b))
    if (i === 0 || env.KOL_PREROLL !== "1") assert.equal(timing.preRollMs, 0)
    else {
      assert.ok(timing.preRollMs >= 0 && timing.preRollMs <= 500)
      if (i === 1) assert.ok(timing.preRollMs >= 400)
    }
    result.starts.push(timing)
    if (i < 2) result[quick ? "quick" : "overlay"] = await measure()
    else await delay(350)
    cli("recording", "stop")
    await until(() => status().state === "Idle", "completed transcription")
    assert.equal(status().warm, true)
    await until(() => !pill(), "dismissed overlay")
    if (i === 0) result.warm = await measure(Math.max(1000, Math.min(seconds * 1000, 5000)))
    else await delay(100)
  }
  // Cancelling a warm take preserves the original window and discards the take.
  for (const mode of ["start", "quick"]) {
    cli("recording", mode)
    await until(() => status().state === "Recording", "warm retry")
    assert.equal(status().startup.reused, true)
    await delay(200)
    cli("recording", "cancel")
    await until(() => status().state === "Idle", "warm cancel")
    assert.equal(status().warm, true)
  }
  cli("recording", "cool")
  await until(() => !status().warm, "microphone released")
  result.cooled = await measure(Math.min(2000, seconds * 1000))
  const rows = cli("history", "list")
  assert.equal(rows.length, 9)
  assert.ok(rows.every(row => row.status === "completed" && row.bytes > 0))
  // The next recording must open a new device. Cancelling may not keep it warm.
  cli("recording", "quick")
  await until(() => status().state === "Recording", "cold start after releasing mic")
  assert.equal(status().startup.reused, false)
  assert.equal(status().startup.preRollMs, 0)
  cli("recording", "cancel")
  await until(() => status().state === "Idle", "cancel")
  assert.equal(status().warm, false)
  return result
}
