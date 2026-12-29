import { test } from "node:test"
import { strict as assert } from "node:assert"
import { readFileSync } from "node:fs"
import { action, eligible, goModules, lockedNpm, verifyNative } from "./dependency-policy.mjs"

const json = file => JSON.parse(readFileSync(file, "utf8"))
const since = "2026-01-01T01:00:00Z"
const limit = Date.parse("2026-01-08T01:00:00Z")

test("seven complete days, including transitive dependencies", () => {
  eligible("ok", since, limit)
  assert.throws(() => eligible("recent", since, limit - 1))
  assert.throws(() => eligible("missing", undefined))
  const dep = {Path:"public/module", Version:"v1.1.0", Time:since}
  assert.throws(() => goModules([dep], limit-1))
  assert.throws(() => goModules([{...dep,Replace:{}}], limit))
  assert.equal(goModules([{Main:true},dep], limit),1)
})
test("only reviewed action commits and registry integrity pins", () => {
  assert.throws(() => action("actions/checkout@main"))
  assert.throws(() => action("actions/checkout@" + "f".repeat(40)))
  const lock = json("package-lock.json")
  const manifest = json("package.json")
  assert(lockedNpm(manifest,lock).size > 0)
  const dep = Object.values(lock.packages)[1]
  dep.resolved = "https://untrusted.invalid/different.tgz"
  assert.throws(() => lockedNpm(manifest,lock))
})
test("all workflows, sources and build tools have reviewed pins", () => {
  verifyNative("all", Number.MAX_SAFE_INTEGER)
})
