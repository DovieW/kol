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
