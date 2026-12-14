import { test, expect } from "bun:test"
import { mkdtempSync, rmSync, writeFileSync } from "node:fs"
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
    expect(await compareTranscripts("file a","A","file b","B","mods")).toBe("Compared")
    await expect(transcribeChunk(file,{...settings,prompt:"deny"})).rejects.toThrow("Grant")
    await expect(transcribeChunk(file,{...settings,prompt:"fail"})).rejects.toThrow("Check before retrying")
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
