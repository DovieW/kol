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
