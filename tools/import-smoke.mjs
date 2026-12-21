// Installed CLI exercise. No display, user settings or credentials needed.
import assert from "node:assert/strict"
import { execFileSync } from "node:child_process"
import { existsSync, mkdtempSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from "node:fs"
import { tmpdir } from "node:os"
import { join, resolve } from "node:path"

const root = mkdtempSync(join(tmpdir(), "kol-import-"))
const env = { ...process.env, KOL_HOME:join(root,"destination") }
const exe = resolve(process.argv[2] || "build/kol")
const run = (...args) => {
    const packet = JSON.parse(execFileSync(exe,[...args,"--json"],{env,encoding:"utf8"}))
    assert.equal(packet.ok,true)
    return packet.data
}
// Point this at a separate filesystem to test a cross-volume transfer.
const sourceParent = process.env.KOL_IMPORT_SOURCE_PARENT
const folder = mkdtempSync(join(sourceParent || root, "kol-legacy-"))
try {
    if (sourceParent) assert.notEqual(statSync(root).dev, statSync(folder).dev)
    const config = {stt_language:"yi",openai_api_key:"never-copy",stt_vocabulary:{entries:[{term:"sample"}]}}
    writeFileSync(join(folder,"settings.json"),JSON.stringify(config))
    writeFileSync(join(folder,"history.json"),JSON.stringify({entries:[{id:"1",text:"hello",timestamp:"2025-01-01T01:01:01.000Z"}]}))
    const args=["import",folder,"--settings","--words","--history"]
    const preview = run(...args)
    assert.deepEqual(preview.changes,{language:"yi"})
    assert.equal(preview.words,1)
    assert.equal(preview.entries,1)
    assert.ok(!existsSync(env.KOL_HOME))
    assert.equal(run(...args,"--apply").applied,true)
    assert.equal(run(...args,"--apply").duplicates,1)
    assert.equal(run("history","list")[0].preview,"hello")
    const prefs = readFileSync(join(env.KOL_HOME,"settings.json"),"utf8")
    assert.equal(JSON.parse(prefs).language,"yi")
    assert.ok(!prefs.includes("never-copy"))
    const entry=run("history","list","--limit","1")[0]
    assert.deepEqual(run("history","list","--offset","1"),[])
    assert.equal(run("history","show",entry.id).text,"hello")
    writeFileSync(join(env.KOL_HOME,"settings.json"),JSON.stringify({...JSON.parse(prefs),textDays:7,audioDays:7}))
    assert.deepEqual(run("history","list"),[])
    assert.throws(()=>run("history","show",entry.id))
    writeFileSync(join(env.KOL_HOME,"settings.json"),prefs)
    assert.equal(run("history","show",entry.id).text,"hello")
    console.log("Read-only preview, filtered import, idempotency, paging and offline retention OK")

    // Increase this to 1000 for a reproducible, local 96 MB transfer benchmark.
    const count = Number(process.env.KOL_IMPORT_SAMPLES || 8)
    assert.ok(Number.isSafeInteger(count) && count > 0 && count <= 10000)
    const recordings = join(folder, "recordings")
    mkdirSync(recordings)
    const audio = Buffer.alloc(96044)
    audio.write("RIFF")
    audio.writeUInt32LE(audio.length - 8, 4)
    audio.write("WAVEfmt ", 8)
    audio.writeUInt32LE(16, 16)
    audio.writeUInt16LE(1, 20)
    audio.writeUInt16LE(1, 22)
    audio.writeUInt32LE(16000, 24)
    audio.writeUInt32LE(32000, 28)
    audio.writeUInt16LE(2, 32)
    audio.writeUInt16LE(16, 34)
    audio.write("data", 36)
    audio.writeUInt32LE(audio.length - 44, 40)
    const entries = Array.from({length:count}, (_,i) => {
        const id = "clip" + i
        audio.writeUInt32LE(i, 44)
        writeFileSync(join(recordings, id + ".wav"), audio)
        return { id, timestamp:"2025-01-02T10:30:03Z", recording_request_id:id, text:"Example. ".repeat(18) }
    })
    const index = JSON.stringify({entries})
    writeFileSync(join(folder,"history.json"),index)
    const transfer = ["import",folder,"--history","--audio","--dictations","--move"]
    const timing = {count}
    const bench = (name,...command) => {
        const start = performance.now()
        const data = run(...command)
        timing[name] = Math.round(performance.now()-start)
        return data
    }
    const plan = bench("previewMs",...transfer)
    assert.equal(plan.originals,count)
    assert.equal(bench("moveMs",...transfer,"--apply","--confirm",plan.token).moved,count)
    assert.equal(bench("repeatMs",...transfer).duplicates,count)
    assert.equal(readFileSync(join(folder,"history.json"),"utf8"),index)
    for (const {id} of entries) assert.equal(existsSync(join(recordings,id+".wav")),false)
    assert.equal(run("import","--restore").files,count)
    if (sourceParent) {
        const originals = join(env.KOL_HOME, "kolboo-originals")
        const files = readdirSync(originals)
        assert.equal(files.length, count)
        // Only one copy of each canonical WAV on a hard link capable destination.
        for (const name of files) assert.equal(statSync(join(originals, name)).nlink, 2)
    }
    assert.equal(bench("returnMs","import","--restore","--apply").restored,count)
    assert.equal(run("import","--restore").files,0)
    for (const [i,{id}] of entries.entries()) {
        audio.writeUInt32LE(i,44)
        assert.deepEqual(readFileSync(join(recordings,id+".wav")),audio)
    }
    assert.equal(run("history","list")[0].preview,entries[0].text)
    console.log(JSON.stringify(timing))
} finally {
    rmSync(folder,{recursive:true,force:true})
    rmSync(root,{recursive:true,force:true})
}
