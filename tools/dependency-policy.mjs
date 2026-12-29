// This check runs with the built-in Node modules only, before installing packages.
import assert from "node:assert/strict"
import { execFileSync } from "node:child_process"
import { appendFileSync, readFileSync, readdirSync } from "node:fs"
import { pathToFileURL } from "node:url"

const read = path => readFileSync(path, "utf8")
const pins = JSON.parse(read("packaging/dependencies.json"))
const week = 7 * 24 * 60 * 60 * 1000
export function eligible(name, published, now = Date.now()) {
  const time = Date.parse(published)
  assert(Number.isFinite(time) && /Z$/.test(published), name + " has no verified UTC date")
  const ready = time + week
  assert(now >= ready, name + " is on hold until " + new Date(ready).toISOString())
}
export function action(ref, now) {
  if (ref.startsWith("./")) return
  assert.match(ref, /^[\w.-]+\/[\w./-]+@[a-f0-9]{40}$/, "Pin the action to its full commit")
  eligible(ref, pins.actions[ref], now)
}
export function verifyNative(platform, now) {
  assert(["Windows","macOS","Linux","all"].includes(platform))
  const ci = read(".github/workflows/platform.yml").replaceAll("\r\n", "\n")
  const linux = read("tools/package-linux.mjs")
  const docker = read("service/Dockerfile")
  for (const file of readdirSync(".github/workflows").filter(f => /\.ya?ml$/.test(f))) {
    const workflow = read(".github/workflows/" + file)
    for (const [, ref] of workflow.matchAll(/^\s*(?:-\s+)?uses:\s*(\S+)/gm)) action(ref, now)
  }
  for (const [name, dep] of Object.entries(pins.native)) {
    if (name === "Sparkle" && platform !== "macOS" && platform !== "all") continue
    eligible(name + " " + dep.version, dep.published || dep.observed, now)
    if (name === "Qt") assert(ci.includes("version: '" + dep.version + "'"))
    else assert.match(dep.sha256, /^[a-f0-9]{64}$/)
  }
  for (const [name, dep] of Object.entries(pins.bundled))
    eligible(name + " " + dep.version, dep.published, now)
  for (const [name, [version, published, hash]] of Object.entries(pins.tools)) {
    if (name === "sccache") continue
    eligible(name + " " + version, published, now)
    if (name === "appimage-runtime") {
      assert(linux.includes("/download/" + version + "/") && linux.includes(hash))
    } else if (name === "service-builder") {
      assert(docker.startsWith("FROM golang:" + version + "@sha256:" + hash + " AS build"))
    } else if (name === "pip") {
      assert.match(hash, /^[a-f0-9]{64}$/)
      assert(ci.includes("node tools/prepare-qt-python.mjs") && ci.includes("PIP_UPLOADED_PRIOR_TO: P7D"))
    } else if (name === "aqtinstall") {
      assert.match(version, /^[a-f0-9]{40}$/)
      assert(ci.includes("aqtsource: 'git+https://github.com/miurahr/aqtinstall.git@" + version + "'"))
    } else if (name === "Go" || name === "govulncheck") {
      assert(read(".github/workflows/ci.yml").includes(version), "Review " + name + " version")
    } else assert(ci.includes("==" + version + "'"), "Review " + name + " version")
  }
  const [version, published] = pins.tools.sccache
  assert(ci.includes("version: " + version + "\n"))
  // A compiler cache is optional. Compile normally during its cooldown.
  const cache = Number.isFinite(Date.parse(published)) && (now ?? Date.now()) >= Date.parse(published) + week
  if (now === undefined && process.env.GITHUB_OUTPUT) appendFileSync(process.env.GITHUB_OUTPUT, "cache=" + cache + "\n")
  if (!cache) console.log("Building without sccache during its cooldown")
}

export function goModules(modules, now) {
  const dependencies = modules.filter(m => !m.Main)
  assert(dependencies.length > 0, "No Go dependency metadata")
  for (const dep of dependencies) {
    assert(!dep.Replace && !dep.Error && dep.Version, "Expected a versioned Go module")
    eligible(dep.Path + " " + dep.Version, dep.Time, now)
  }
  return dependencies.length
}

export function lockedNpm(manifest, lock) {
  assert.equal(lock.lockfileVersion, 3)
  for (const group of ["dependencies","devDependencies"]) {
    assert.deepEqual(manifest[group], lock.packages[""][group])
    for (const version of Object.values(manifest[group])) assert.match(version, /^\d+\.\d+\.\d+$/)
  }
  const packages = new Map()
  for (const [path, dep] of Object.entries(lock.packages)) {
    if (!path) continue
    const name = path.split("node_modules/").at(-1)
    assert.match(name, /^(?:@[\w.-]+\/)?[\w.-]+$/)
    assert.match(dep.integrity || "", /^sha512-[a-zA-Z0-9+/]{86}==$/, "Missing SHA-512 for " + name)
    assert.equal(dep.resolved, "https://registry.npmjs.org/" + name + "/-/" + name.split("/").at(-1) + "-" + dep.version + ".tgz")
    if (!packages.has(name)) packages.set(name, new Set())
    packages.get(name).add(dep.version)
  }
  return packages
}
async function registryDates(name) {
  for (let attempt = 0; attempt < 3; ++attempt) {
    try {
      const response = await fetch("https://registry.npmjs.org/" + name.replace("/", "%2f"),
        {redirect:"error", signal:AbortSignal.timeout(30000)})
      if (!response.ok) throw Error("npm returned " + response.status)
      return (await response.json()).time
    } catch (error) {
      if (attempt === 2) throw new Error("Cannot verify " + name, {cause:error})
    }
  }
}
async function checkNpm() {
  const packages = lockedNpm(JSON.parse(read("package.json")), JSON.parse(read("package-lock.json")))
  const queue = [...packages]
  await Promise.all(Array.from({length:4}, async () => {
    while (queue.length) {
      const [name, versions] = queue.pop()
      const times = await registryDates(name)
      for (const version of versions) eligible(name + "@" + version, times?.[version])
    }
  }))
  console.log("Verified publication times and integrity pins for", packages.size, "npm packages")
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const mode = process.argv[2] || "all"
  if (mode === "go") {
    const raw = execFileSync("go", ["list", "-mod=readonly", "-m", "-json", "all"], {cwd:"service",encoding:"utf8"})
    console.log("Verified", goModules(JSON.parse("[" + raw.replace(/\}\s*\n\{/g, "},{") + "]")), "Go module dates")
  } else if (mode === "npm") await checkNpm()
  else verifyNative(mode)
}
