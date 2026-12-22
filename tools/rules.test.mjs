import assert from "node:assert/strict"
import { test } from "node:test"
import { readFileSync } from "node:fs"
import { writing, models, match, patternFor } from "../extension/rules.js"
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
