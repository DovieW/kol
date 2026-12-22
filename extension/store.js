import { models, patternFor } from "./rules.js"

const mods = "heohbljjdnlklnheaohejlgkakcbfdhe"
export async function load(shared, update) {
  let data
  if (shared) {
    try {
      data = await chrome.runtime.sendMessage(
        mods,
        update ? { op: "kol.write.v1", ...update } : { op: "kol.read.v1" },
      )
    } catch {
      throw Error("Browser Mods unavailable. Update it or select Kol storage.")
    }
  } else {
    data = (await chrome.storage.local.get("collection")).collection ?? { rules: [], revision: 0 }
    if (update) {
      if (update.revision !== data.revision) throw Error("Rules changed. Reopen the editor.")
      data = { rules: update.rules, revision: update.revision + 1 }
      await chrome.storage.local.set({ collection: data })
    }
  }
  if (data?.error === "conflict") throw Error("Rules changed. Reopen the editor.")
  if (!Array.isArray(data?.rules) || !Number.isSafeInteger(data.revision))
    throw Error("Cannot open these rules.")
  for (const rule of data.rules) {
    if (["gpt-4o-transcribe", "gpt-4o-mini-transcribe", "whisper-1"].includes(rule.model))
      rule.model = "gpt-transcribe"
    if (rule.cleanupProvider === "openai" && /^gpt-[45]/.test(rule.cleanupModel))
      rule.cleanupModel = "gpt-6-luna"
  }
  return data
}

export async function addSiteRule(input) {
  const rule = { pattern: patternFor(input.pattern) }
  if (typeof input.autoEnter === "boolean") rule.autoEnter = input.autoEnter
  if (typeof input.cleanup === "boolean") rule.cleanup = input.cleanup
  if (input.model) {
    const model = models.find((m) => m.provider === input.provider && m.id === input.model)
    if (!model) throw Error("Choose a supported transcription model.")
    rule.model = model.id
    rule.provider = model.provider
  }
  if (Object.keys(rule).length === 1) throw Error("Choose at least one override.")
  return navigator.locks.request("kol-edit", async () => {
    const { shared = false } = await chrome.storage.local.get("shared")
    const { rules, revision } = await load(shared)
    if (rules.some((r) => r.pattern === rule.pattern)) throw Error("Already saved. Edit this rule in the Kol extension.")
    if (rules.length >= 100) throw Error("Keep at most 100 rules.")
    await load(shared, { rules: [...rules, rule], revision })
    return { saved: true, shared }
  })
}
