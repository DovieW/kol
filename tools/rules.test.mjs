import assert from "node:assert/strict"
import { test } from "node:test"
import { createHash } from "node:crypto"
import { readFileSync } from "node:fs"
import { writing, models, match, matchDesktop, patternFor } from "../extension/rules.js"
test("managed browser hosts only authorize the packaged site rules extension", () => {
  const json = path => JSON.parse(readFileSync(new URL("../" + path, import.meta.url)))
  const ext = json("extension/manifest.json")
  assert.equal(ext.manifest_version, 3)
  assert.deepEqual(ext.permissions.slice().sort(), ["nativeMessaging","storage","tabs"])
  assert.equal(ext.incognito, "not_allowed")
  const hex = createHash("sha256").update(Buffer.from(ext.key, "base64")).digest("hex").slice(0,32)
  const id = Array.from(hex, digit => "abcdefghijklmnop"[parseInt(digit,16)]).join("")
  const origin = "chrome-extension://" + id + "/"
  for (const [platform,path] of [["windows","kol.exe"],["macos","/Applications/Kol.app/Contents/MacOS/kol-cli"]]) {
    const host = json("packaging/" + platform + "/app.kol.rules.json")
    assert.deepEqual(host.allowed_origins, [origin])
    assert.equal(host.type, "stdio")
    assert.equal(host.name, "app.kol.rules")
    assert.equal(host.path, path)
  }
  assert(readFileSync(new URL("../native/ipc/browser.cpp", import.meta.url),"utf8").includes(origin))
})
test("extension ships the same offline rewrite tiers and reasoning levels",()=>{
  assert.deepEqual(writing,JSON.parse(readFileSync(new URL("../src/writing.json",import.meta.url))))
})
test("browser has exactly the native dictation catalog", () => {
  const catalog = JSON.parse(readFileSync(new URL("../src/catalog.json", import.meta.url)))
  assert.deepEqual(
    models,
    catalog
      .filter((m) => ["groq", "openai"].includes(m.provider) && !m.diarization)
      .map(({ provider, id, label }) => ({ provider, id, label })),
  )
})
test("site rules require exact origin and path segments", () => {
  const pattern = patternFor("https://EXAMPLE.test:443/chat///")
  assert.equal(pattern, "https://example.test/chat")
  const rules = [{ pattern, autoEnter: true }]
  for (const url of [
    "http://example.test/chat",
    "https://example.test:8080/chat",
    "https://example.test.evil/chat",
    "https://example.test/chatty",
    "https://example.test/chat/../other",
  ])
    assert.deepEqual(match(url, rules), {})
  assert.equal(match("chrome://settings", rules), null)
  for (const bad of [
    "https://u:p@example.test",
    "https://example.test?a",
    "https://example.test#b",
    "file:///tmp",
  ])
    assert.throws(() => patternFor(bad))
  assert.throws(() => match(pattern, [{ pattern, openaiSource: "mods" }]))
})
test("narrower paths inherit unspecified fields and can disable Enter", () => {
  const deep = { pattern: "https://example.test/chat", autoEnter: false }
  const wide = { pattern: "https://example.test", autoEnter: true, cleanup: true }
  for (const rules of [
    [wide, deep],
    [deep, wide],
  ])
    assert.deepEqual(match(deep.pattern + "/abc?secret=1#tab", rules), {
      autoEnter: false,
      cleanup: true,
    })
})

test("desktop patterns return only matching indexes for the active origin and path", () => {
  const patterns = [
    "https://EXAMPLE.test:443/",
    "https://example.test/chat/",
    "https://example.test/chatty",
    "https://example.test:9443",
    "http://example.test",
    "file:///tmp",
    "https://example.test/chat/Room",
  ]
  assert.deepEqual(matchDesktop("https://example.test/chat/room?token=x#last", patterns), [0, 1])
  assert.deepEqual(matchDesktop("https://example.test/chat/Room", patterns), [0, 1, 6])
  assert.deepEqual(matchDesktop("https://example.test/chatty", patterns), [0, 2])
  assert.deepEqual(matchDesktop("https://example.test:9443/a", patterns), [3])
  assert.deepEqual(matchDesktop("http://example.test/chat", patterns), [4])
  assert.deepEqual(matchDesktop("https://example.test.evil/chat", patterns), [])
  assert.deepEqual(matchDesktop("chrome://extensions", patterns), [])
  assert.deepEqual(matchDesktop("https://example.test/chat"), [])
})

test("desktop adds normalized rules to the active browser store without overwriting", async (t) => {
  const { addSiteRule } = await import("../extension/store.js")
  const storage = { shared: false }
  const shared = { revision: 0, rules: [] }
  const oldChrome = globalThis.chrome
  const oldLocks = Object.getOwnPropertyDescriptor(navigator, "locks")
  t.after(() => {
    if (oldChrome) globalThis.chrome = oldChrome
    else delete globalThis.chrome
    if (oldLocks) Object.defineProperty(navigator, "locks", oldLocks)
    else delete navigator.locks
  })
  Object.defineProperty(navigator, "locks", { configurable: true, value: { request: (_, fn) => fn() } })
  globalThis.chrome = {
    storage: { local: { get: async () => storage, set: async (data) => Object.assign(storage, data) } },
    runtime: { sendMessage: async (_, update) => {
      if (update.rules) Object.assign(shared, { rules: update.rules, revision: update.revision + 1 })
      return shared
    } },
  }
  const pattern = "https://example.test/chat"
  await addSiteRule({ pattern: pattern + "/", autoEnter: false })
  await assert.rejects(addSiteRule({ pattern, autoEnter: true }), /Already saved/)
  await assert.rejects(addSiteRule({ pattern, model: "missing" }), /supported/)
  await assert.rejects(addSiteRule({ pattern, delivery: "paste" }), /override/)
  storage.shared = true
  assert.deepEqual(await addSiteRule({ pattern, cleanup: true }), { saved: true, shared: true })
  assert.deepEqual(shared.rules, [{ pattern, cleanup: true }])
  assert.deepEqual(storage.collection.rules, [{ pattern, autoEnter: false }])
})
