// Produce a CycloneDX inventory using only Node built-ins and the Go toolchain.
// Keep machine paths, signing identities, cache locations and environment out.
import assert from "node:assert/strict"
import { execFileSync } from "node:child_process"
import { createHash } from "node:crypto"
import { readFileSync, readdirSync, realpathSync, writeFileSync } from "node:fs"
import { isAbsolute, join, relative, resolve, sep } from "node:path"
import { pathToFileURL } from "node:url"

const json = file => JSON.parse(readFileSync(file, "utf8"))
const { native, bundled } = json("packaging/dependencies.json")
const version = json("package.json").version
const hash = content => [{ alg:"SHA-256", content }]
const license = id => [{license:{id}}]

function files(root, current = root) {
  const rows = []
  for (const entry of readdirSync(current, {withFileTypes:true}).sort((a,b) => a.name < b.name ? -1 : 1)) {
    const path = join(current,entry.name)
    const name = relative(root,path).split(sep).join("/")
    if (entry.isSymbolicLink()) {
      // Qt and Sparkle frameworks use internal aliases. Hash each target once.
      const target = relative(root,realpathSync(path))
      assert(!isAbsolute(target) && target !== ".." && !target.startsWith(".." + sep), "External link in package " + name)
      continue
    }
    if (entry.isDirectory()) {
      rows.push(...files(root,path))
      continue
    }
    assert(entry.isFile(), "Unexpected object in package " + name)
    assert(!/^(?:lib)?(?:qmldbg_.*|qtuiotouchplugin)\.(?:dll|dylib)$/i.test(entry.name),
      "Unexpected Qt debugging or touch plugin " + name)
    assert(!/^(?:bun|node|transcribe)(?:\.exe)?$|\.tsx?$/i.test(entry.name)
      && !/(^|\/)node_modules\//.test(name), "Unexpected development or workbench file " + name)
    const digest = createHash("sha256").update(readFileSync(path)).digest("hex")
    rows.push({type:"file", name, "bom-ref":"file:"+name, hashes:hash(digest)})
  }
  return rows
}

function goLibraries() {
  const format = "{{if and .Module (not .Module.Main)}}{{.Module.Path}} {{.Module.Version}} {{.Module.Sum}}{{end}}"
  const raw = execFileSync("go",["list","-mod=readonly","-deps","-f",format,"."],
    {cwd:"service",encoding:"utf8",env:{...process.env,CGO_ENABLED:"0"}})
  const lines = [...new Set(raw.split(/\r?\n/).filter(Boolean))].sort()
  assert(lines.length > 0)
  return lines.map(line => {
    const [name, v, sum] = line.split(" ")
    assert(v && sum?.startsWith("h1:"), "Unverified Go module " + name)
    const purl = "pkg:golang/" + name + "@" + v
    return {type:"library", "bom-ref":purl, name, version:v, purl,
      properties:[{name:"kol:goModuleSum",value:sum}]}
  })
}

export function inventory(platform, stage) {
  assert(["windows-x64","macos-arm64","service"].includes(platform))
  const desktop = platform !== "service"
  const components = desktop ? Object.entries(native).filter(([name]) =>
    name !== "Sparkle" || platform === "macos-arm64").map(([name, dep]) => ({
      type:"library", "bom-ref":"lib:"+name, name, version:dep.version,
      ...dep.license && {licenses:license(dep.license)},
      ...dep.sha256 && {properties:[{name:"kol:sourceArchiveSha256",value:dep.sha256}]},
      externalReferences:[{type:"website",url:dep.source}]
    })) : goLibraries()
  if (desktop) {
    const staged = files(realpathSync(stage))
    assert(staged.length, "Empty package")
    // Qt can use a native backend on macOS. Report FFmpeg only when shipped.
    const avutil = staged.filter(file => /(^|\/)(?:avutil-\d+\.dll|libavutil(?:\.\d+)*\.dylib)$/i.test(file.name))
    if (avutil.length) {
      const dep = bundled.FFmpeg
      for (const file of avutil) {
        const binary = readFileSync(join(stage, file.name))
        assert(binary.includes(dep.version + "\0") && binary.includes("LGPL version 2.1 or later"),
          "Review FFmpeg version and license for " + file.name)
      }
      components.push({type:"library", "bom-ref":"lib:FFmpeg", name:"FFmpeg", version:dep.version,
        licenses:license(dep.license), externalReferences:[{type:"website",url:dep.source}]})
    }
    components.push(...staged)
  }
  const component = {type:"application", "bom-ref":"kol:"+platform, name:"Kol "+platform,
    version, licenses:license("MIT")}
  return {bomFormat:"CycloneDX",specVersion:"1.6",version:1,metadata:{component},components}
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const [, ,platform, out, stage] = process.argv
  const bom = inventory(platform,stage)
  writeFileSync(resolve(out),JSON.stringify(bom,null,2)+"\n")
  console.log("Inventory:",platform,bom.components.length,"components")
}
