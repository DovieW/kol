#!/usr/bin/env node
// Fake provider only for the isolated Xvfb and KWin integration tests. Never
// persist requests, audio, screenshots, or text. Numbered files are barriers.
import assert from "node:assert/strict"
import { existsSync, readFileSync, writeFileSync } from "node:fs"
import { join } from "node:path"
import { setTimeout as delay } from "node:timers/promises"

const dir = process.env.KOL_QUEUE_TEST
assert.ok(process.env.KOL_ISOLATED_X11 === "1" ||
  (process.env.WAYLAND_DISPLAY === "kol-virtual" && process.env.XDG_RUNTIME_DIR === dir))
assert.equal(process.argv[1], join(dir, "bridge.mjs"))
assert.deepEqual(process.argv.slice(2), ["provider-bridge", "--stdio"])
const request = JSON.parse(readFileSync(0, "utf8"))
assert.equal(request.v, 2)
assert.equal(request.client, "kol")
function respond(data) {
  process.stdout.write(JSON.stringify({ v: 2, ok: true, data }))
}
if (request.op === "status") {
  respond({ providers: { openai: {
    kind: "openai", name: "Test account", protocol: "responses",
    models: { transcribe: ["gpt-transcribe"], text: ["gpt-6-luna"] },
    configured: true, granted: true, imageInputModels: ["gpt-6-luna"],
  }, groq: {
    kind: "groq", name: "Test speech", protocol: "openai",
    models: { transcribe: ["whisper-large-v3"] }, configured: true, granted: true,
  } } })
} else if (request.op === "transcribe") {
  assert.equal(request.model, request.provider === "groq" ? "whisper-large-v3" : "gpt-transcribe")
  assert.equal(Buffer.from(request.data.audio, "base64").toString("ascii", 0, 4), "RIFF")
  if (process.env.KOL_TEST_CAPTURE === "1") {
    assert.equal(process.env.KOL_ISOLATED_X11, "1")
    assert.equal(request.data.image, undefined)
    assert.ok(Buffer.byteLength(request.data.audio, "base64") > 44)
    // Simulate one ambiguous submission and one explicit rate rejection.
    // A successful retry must still use the destination model.
    const fault = request.provider === "groq" ? "unconfirmed" : "provider_429"
    const marker = join(dir, "fail-once-" + fault)
    if (existsSync(marker) && !existsSync(marker + "-sent")) {
      writeFileSync(marker + "-sent", "", { flag: "wx" })
      process.stdout.write(JSON.stringify({v:2,ok:false,code:fault}))
    } else respond({text:"Synthetic dictation"})
  } else if (existsSync(join(dir,"meeting-mode"))) {
    assert.equal(request.data.image,undefined)
    assert.ok(Buffer.byteLength(request.data.audio,"base64")<=12*32000+44)
    respond({text:"Synthetic meeting captions"})
  } else if (existsSync(join(dir, "repeat-rate-limit")) && !existsSync(join(dir, "rate-retried"))) {
    // The first job remains rate-limited on its one automatic retry.
    writeFileSync(join(dir, "rate-retried"), "", {flag:"wx"})
    process.stdout.write(JSON.stringify({v:2,ok:false,code:"provider_429"}))
  } else {
    let index = 1
    while (existsSync(join(dir, "start-" + index))) index++
    writeFileSync(join(dir, "start-" + index), "", { flag: "wx" })
    if (process.env.KOL_ISOLATED_X11 === "1" && index === 10) {
      for (let i = 0; i < 400 && !existsSync(join(dir,"changed-target")); i++) await delay(20)
      assert.ok(existsSync(join(dir,"changed-target")))
      respond({ text:"do not submit" })
    } else if (process.env.KOL_ISOLATED_X11 === "1" && index === 11) {
      process.stdout.write(JSON.stringify({v:2,ok:false,code:"provider_400"}))
    } else if (process.env.KOL_ISOLATED_X11 === "1" && index === 12) {
      respond({ text:"recovered" })
    } else if (process.env.KOL_ISOLATED_X11 === "1" && index === 13) {
      respond({ text:"same destination" })
    } else if (index === 1) {
      // Fail the lead job after four more clips have reached cleanup.
      for (let i = 0; i < 1500 && !existsSync(join(dir, "clean-5")); i++) await delay(20)
      writeFileSync(join(dir, "repeat-rate-limit"), "", {flag:"wx"})
      process.stdout.write(JSON.stringify({ v: 2, ok: false, code: "provider_429" }))
    } else {
      if (index === 10) {
        // Keep the earlier crop waiting on transcription until the second
        // area picker has been dismissed and its request was really text-only.
        for (let i = 0; i < 750 && !existsSync(join(dir, "clean-11")); i++) await delay(20)
        assert.ok(existsSync(join(dir, "clean-11")))
      }
      respond({ text: String(index === 6 ? 1 : index) })
    }
  }
} else if (process.env.KOL_TEST_CAPTURE === "1") {
  assert.equal(request.op, "text")
  assert.equal(request.data.input, "Synthetic dictation")
  const title = request.data.instructions.includes("Photo notes") ? "Photo notes" : "Text notes"
  respond({ text: title + (request.data.image ? " with image" : " without image") })
} else {
  assert.equal(request.op, "text")
  assert.equal(request.model, "gpt-6-luna")
  const { input, image } = request.data
  assert.match(input, /^(?:[1-5789]|10|11|12)$/)
  if (["8", "9", "11"].includes(input)) {
    assert.equal(image, undefined)
  } else {
    assert.match(image, /^(iVBORw0KGgo|\/9j\/)/)
    assert.ok(Buffer.byteLength(image, "base64") <= 4 * 1024 * 1024)
    if (input === "7" || input === "10" || input === "12") {
      const png = Buffer.from(image, "base64")
      assert.equal(png.readUInt32BE(16), input === "12" ? 125 : 100)
      assert.equal(png.readUInt32BE(20), input === "12" ? 100 : 80)
    }
  }
  writeFileSync(join(dir, "clean-" + input), "", { flag: "wx" })
  respond({ text: input })
}
