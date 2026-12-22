export const writing = [
  {
    id: "gpt-6-luna",
    label: "GPT-6 Luna",
    tiers: ["default", "fast", "flex"],
    efforts: ["none", "low", "medium", "high", "xhigh", "max"],
  },
  {
    id: "gpt-6.1-terra",
    label: "GPT-6.1 Terra",
    tiers: ["default", "fast"],
    efforts: ["none", "low", "medium", "high", "xhigh", "max"],
  },
  {
    id: "gpt-6.2-sol",
    label: "GPT-6.2 Sol",
    tiers: ["default", "fast", "ultrafast"],
    efforts: ["low", "medium", "high", "xhigh", "max"],
  },
  {
    id: "gpt-6.2-astra",
    label: "GPT-6.2 Astra",
    tiers: ["default", "fast", "ultrafast"],
    efforts: ["low", "medium", "high", "xhigh", "max"],
  },
  {
    id: "gpt-6.3-astra",
    label: "GPT-6.3 Astra",
    tiers: ["default", "fast"],
    efforts: ["low", "medium", "high", "xhigh", "max"],
  },
]
export const models = [
  { id: "gpt-transcribe", label: "GPT Transcribe", provider: "openai" },
  { id: "gpt-live-transcribe", label: "GPT Live Transcribe", provider: "openai" },
  { id: "gpt-realtime-whisper", label: "GPT Realtime Whisper", provider: "openai" },
  { id: "whisper-large-v3-turbo", label: "Whisper Large v3 Turbo", provider: "groq" },
  { id: "whisper-large-v3", label: "Whisper Large v3", provider: "groq" },
]
export function patternFor(input) {
  const text = input.trim()
  if (!/^https?:\/\//i.test(text) || /[?#\\]/.test(text))
    throw Error("Enter an HTTP(S) address without a query or fragment.")
  const url = new URL(text)
  if (url.username || url.password) throw Error("Remove credentials from the address.")
  const pattern = url.origin + url.pathname.replace(/\/+$/, "")
  if (pattern.length > 1024) throw Error("Use a shorter address.")
  return pattern
}
// Return indexes only. The native host already knows the configured paths.
export function matchDesktop(raw, patterns = []) {
  const url = new URL(raw)
  if (!["http:", "https:"].includes(url.protocol)) return []
  const path = url.origin + url.pathname
  const indexes = []
  for (const [index, address] of patterns.entries()) {
    try {
      const pattern = patternFor(address)
      if (path === pattern || path.startsWith(pattern + "/")) indexes.push(index)
    } catch {
      // One unsupported address should not disable unrelated rules.
    }
  }
  return indexes
}
export function match(raw, rules) {
  const url = new URL(raw)
  if (!["http:", "https:"].includes(url.protocol)) return null
  const path = url.origin + url.pathname
  const result = {}
  for (const { pattern, ...fields } of [...rules].sort((a, b) => a.pattern.length - b.pattern.length)) {
    if (patternFor(pattern) !== pattern) throw Error("Invalid site rule")
    if (path === pattern || path.startsWith(pattern + "/")) {
      if (fields.cleanupModel) {
        result.serviceTier = "default"
        result.effort = "auto"
      }
      for (const [key, value] of Object.entries(fields)) {
        if (
          ![
            "provider",
            "model",
            "autoEnter",
            "cleanup",
            "cleanupModel",
            "serviceTier",
            "effort",
            "cleanupProvider",
            "cleanupPrompt",
          ].includes(key)
        )
          throw Error("Invalid field")
        result[key] = value
      }
    }
  }
  return result
}
