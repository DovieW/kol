import assert from "node:assert/strict"
import { test } from "node:test"
import { mkdtempSync, mkdirSync, rmSync, symlinkSync, writeFileSync } from "node:fs"
import { tmpdir } from "node:os"
import { join } from "node:path"
import { inventory } from "./inventory.mjs"

test("staged inventory is deterministic, platform-specific and excludes local paths", t => {
  const root = mkdtempSync(join(tmpdir(),"kol-inventory-"))
  t.after(() => rmSync(root,{recursive:true,force:true}))
  const stage = join(root,"stage")
  mkdirSync(stage)
  writeFileSync(join(stage,"kol"),"abc")
  const bom = inventory("windows-x64",stage)
  assert.deepEqual(bom,inventory("windows-x64",stage))
  assert(!JSON.stringify(bom).includes(root))
  assert(!bom.components.some(x => x.name === "Sparkle"))
  assert.equal(bom.components.find(x=>x.name==="kol").hashes[0].content,
    "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
  assert(inventory("macos-arm64",stage).components.some(x => x.name === "Sparkle"))
  assert(!bom.components.some(x => x.name === "FFmpeg"))
  for (const name of ["avutil-61.dll", "libavutil.61.1.102.dylib"]) {
    const path = join(stage,name)
    writeFileSync(path,"9.0.2\0GPL version 3")
    assert.throws(() => inventory("windows-x64",stage),/Review FFmpeg/)
    writeFileSync(path,"9.0.2\0LGPL version 2.1 or later")
    assert.equal(inventory("macos-arm64",stage).components.find(x => x.name === "FFmpeg").version,"9.0.2")
    rmSync(path)
  }
  for (const name of ["qmldbg_tcp.dll", "libqmldbg_server.dylib", "qtuiotouchplugin.dll"]) {
    writeFileSync(join(stage,name),"")
    assert.throws(() => inventory("windows-x64",stage), /Unexpected Qt/)
    rmSync(join(stage,name))
  }
  for (const name of ["bun.exe","transcribe","index.ts"]) {
    writeFileSync(join(stage,name),"")
    assert.throws(() => inventory("windows-x64",stage), /Unexpected development/)
    rmSync(join(stage,name))
  }
  if (process.platform !== "win32") {
    symlinkSync("kol",join(stage,"alias"))
    assert.deepEqual(inventory("windows-x64",stage),bom)
    symlinkSync("..",join(stage,"outside"))
    assert.throws(() => inventory("macos-arm64",stage),/External link/)
  }
})
