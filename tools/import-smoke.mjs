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
    mkdirSync(env.KOL_HOME,{mode:0o700})
    const initial=JSON.stringify({featureCli:true})
    writeFileSync(join(env.KOL_HOME,"settings.json"),initial,{mode:0o600})
    const preview = run(...args)
    assert.deepEqual(preview.changes,{language:"yi"})
    assert.equal(preview.words,1)
    assert.equal(preview.entries,1)
    assert.equal(readFileSync(join(env.KOL_HOME,"settings.json"),"utf8"),initial)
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

    // Some histories have more entries than recordings. Missing audio
    // must never stop a text-only transfer or a later audio backfill.
    const recordings = join(folder,"recordings")
    mkdirSync(recordings)
    const originalWave = (sampleRate, channels, seed, seconds = 1) => {
        const pcm = Buffer.alloc(44 + sampleRate * channels * 2 * seconds)
        pcm.write("RIFF")
        pcm.writeUInt32LE(pcm.length - 8, 4)
        pcm.write("WAVEfmt ", 8)
        pcm.writeUInt32LE(16, 16)
        pcm.writeUInt16LE(1, 20)
        pcm.writeUInt16LE(channels, 22)
        pcm.writeUInt32LE(sampleRate, 24)
        pcm.writeUInt32LE(sampleRate * channels * 2, 28)
        pcm.writeUInt16LE(channels * 2, 32)
        pcm.writeUInt16LE(16, 34)
        pcm.write("data", 36)
        pcm.writeUInt32LE(pcm.length - 44, 40)
        pcm.writeUInt32LE(seed,44)
        return pcm
    }
    const samples = { stereo:originalWave(48000,2,1), high:originalWave(64000,1,2), skip:originalWave(16000,1,3) }
    for (const [id,wave] of Object.entries(samples))
        writeFileSync(join(recordings,id+".wav"),wave)
    const mixed = JSON.stringify({entries:["missing","stereo","high","skip"].map(id=>({
        id, timestamp:"2025-01-01T12:12:12Z", text:"Speech "+id, recording_request_id:id,
        recording_mode:id==="skip"?"meeting":"dictation"
    }))})
    writeFileSync(join(folder,"history.json"),mixed)
    const dictations = ["import",folder,"--history","--dictations"]
    const transfer = [...dictations,"--audio","--move"]
    const scan = run(...transfer)
    assert.equal(scan.entries,3)
    assert.equal(scan.filtered,1)
    assert.equal(scan.missingAudio,1)
    assert.equal(scan.unsupportedAudio,0)
    assert.deepEqual(scan.rates,[48000,64000])
    assert.equal(run(...dictations,"--apply").entries,3)
    const fill = run(...transfer)
    assert.equal(fill.backfills,2)
    assert.equal(run(...transfer,"--apply","--confirm",fill.token).moved,2)
    assert.equal(run(...transfer).entries,0)
    assert.equal(readFileSync(join(folder,"history.json"),"utf8"),mixed)
    assert.deepEqual(readdirSync(recordings),["skip.wav"])
    assert.equal(run("import","--restore","--apply").restored,2)
    assert.equal(run(...dictations).entries,0)
    for (const [id,wave] of Object.entries(samples)) {
        assert.deepEqual(readFileSync(join(recordings,id+".wav")),wave)
        rmSync(join(recordings,id+".wav"))
    }
    console.log("Missing audio, dictations only, 48/64 kHz backfill and exact return OK")

    // Increase this to 1000 for a reproducible, local 96 MB transfer benchmark.
    const count = Number(process.env.KOL_IMPORT_SAMPLES || 8)
    assert.ok(Number.isSafeInteger(count) && count > 0 && count <= 10000)
    const audio = originalWave(16000,1,0,3)
    const entries = Array.from({length:count}, (_,i) => {
        const id = "clip" + i
        audio.writeUInt32LE(i, 44)
        writeFileSync(join(recordings, id + ".wav"), audio)
        return { id, timestamp:"2025-01-02T10:30:03Z", recording_request_id:id, text:"Example. ".repeat(18) }
    })
    const index = JSON.stringify({entries})
    writeFileSync(join(folder,"history.json"),index)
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
