import { test, expect } from "bun:test"
import { readFileSync, mkdtempSync, rmSync, writeFileSync } from "node:fs"
import { tmpdir } from "node:os"
import { join } from "node:path"
import { normalizeSettings } from "../src/config"
import { validateSettings } from "../src/models"
import { modsStatus, providerAccess } from "../src/mods"
import { compareTranscripts, cleanupTranscript, transcribeChunk } from "../src/providers"

test("new settings auto-detect; missing access is local; incompatible access fails closed", () => {
  expect(normalizeSettings().language).toBe("auto")
  expect(normalizeSettings({language:"he"}).language).toBe("he")
  expect(providerAccess(undefined)).toBe("local")
  expect(() => normalizeSettings({access:"invalid"})).toThrow("Access")
  expect(validateSettings(normalizeSettings({provider:"microsoft", access:"mods"})).join()).toContain("local key")
})

test.skipIf(process.platform === "win32")("bridge sends bounded audio and text through a pipe, without a key or fallback", async () => {
  const dir = mkdtempSync(join(tmpdir(),"kol-provider-"))
  const original = [process.env.DESKTOP_MODS_BIN,process.env.OPENAI_API_KEY] as const
  const fetch = globalThis.fetch
  let calls = 0
  try {
    process.env.DESKTOP_MODS_BIN = join(import.meta.dir,"provider-helper.mjs")
    process.env.OPENAI_API_KEY = "must-not-leave"
    globalThis.fetch = (async () => { calls++; throw new Error("unexpected local provider") }) as any
    const status = await modsStatus()
    expect(status.providers.openai?.configured).toBeTrue()
    expect(JSON.stringify(status)).not.toContain("sensitive")
    expect(status.defaults.transcribe?.model).toBe("gpt-transcribe")
    const file = join(dir,"part.mp3")
    writeFileSync(file,Buffer.alloc(1048576))
    const settings = normalizeSettings({access:"mods",provider:"openai",model:"gpt-transcribe",prompt:"sample"})
    const answer = await transcribeChunk(file,settings)
    expect(answer.text).toBe("שלום")
    expect(answer.segments[0]?.end).toBe(2)
    expect(await cleanupTranscript("raw","","mods")).toBe("Edited")
    expect(await compareTranscripts("file a","A","file b","B","mods",{rewriteProvider:"groq"})).toBe("Compared")
    await expect(compareTranscripts("a","A","b","B","mods",{rewriteModel:"writer"})).rejects.toThrow("Unsupported OpenAI")
    await expect(compareTranscripts("a"," ","b","B","mods")).rejects.toThrow("nonempty")
    await expect(transcribeChunk(file,{...settings,prompt:"deny"})).rejects.toThrow("Grant")
    await expect(transcribeChunk(file,{...settings,prompt:"fail"})).rejects.toThrow("Check before retrying")
    const allowed = process.env.KOL_ALLOW_MODS
    try {
      process.env.KOL_ALLOW_MODS = "0"
      await expect(modsStatus()).rejects.toThrow("unavailable")
    } finally {
      if (allowed === undefined) delete process.env.KOL_ALLOW_MODS
      else process.env.KOL_ALLOW_MODS = allowed
    }
    process.env.DESKTOP_MODS_BIN = "mods"
    await expect(cleanupTranscript("raw","","mods")).rejects.toThrow("unavailable")
    expect(calls).toBe(0)
  } finally {
    globalThis.fetch = fetch
    for (const [key,value] of [["DESKTOP_MODS_BIN",original[0]],["OPENAI_API_KEY",original[1]]] as const)
      if (value === undefined) delete process.env[key]; else process.env[key] = value
    rmSync(dir,{recursive:true,force:true})
  }
})
test.skipIf(process.platform === "win32")("v2 uses exact task grants, rechecks renewal and never replays uncertain operations", async () => {
  const dir = mkdtempSync(join(tmpdir(),"kol-v2-"))
  const log = join(dir,"calls")
  const original = process.env.DESKTOP_MODS_BIN
  try {
    process.env.DESKTOP_MODS_BIN = join(import.meta.dir,"provider-helper.mjs")
    process.env.MOCK_MODS_LOG = log
    const provider = "custom-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    const rewriteProvider = "custom-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
    const settings = normalizeSettings({access:"mods",provider,model:"voice-v2",rewriteProvider,rewriteModel:"text-v2"})
    expect(validateSettings(settings)).toEqual([])
    const status = await modsStatus()
    expect(Object.keys(status.providers)).toEqual([provider,rewriteProvider])
    expect(JSON.stringify(status)).not.toContain("sensitive")
    const file = join(dir,"part.mp3")
    writeFileSync(file,"sample")
    expect((await transcribeChunk(file,settings)).text).toBe("spoken")
    process.env.MOCK_MODS_STATE = "revoked"
    await expect(cleanupTranscript("spoken","","mods",settings)).rejects.toThrow("Grant")
    delete process.env.MOCK_MODS_STATE
    expect(await cleanupTranscript("spoken","","mods",settings)).toBe("edited")
    process.env.MOCK_MODS_STATE = "broken"
    await expect(transcribeChunk(file,settings)).rejects.toThrow("Check before retrying")
    const calls = readFileSync(log,"utf8").trim().split("\n").map(line=>JSON.parse(line))
    expect(calls.filter(c=>c[1]!=="status")).toEqual([[2,"transcribe",provider],[2,"text",rewriteProvider],[2,"transcribe",provider]])
  } finally {
    delete process.env.MOCK_MODS_LOG
    delete process.env.MOCK_MODS_STATE
    if (original===undefined) delete process.env.DESKTOP_MODS_BIN
    else process.env.DESKTOP_MODS_BIN = original
    rmSync(dir,{recursive:true,force:true})
  }
})
