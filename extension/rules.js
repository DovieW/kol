export const models = [
  { id: "gpt-transcribe", label: "GPT Transcribe", provider: "openai" },
  { id: "gpt-4o-transcribe", label: "GPT-4o Transcribe", provider: "openai" },
  { id: "gpt-4o-mini-transcribe", label: "GPT-4o mini Transcribe", provider: "openai" },
  { id: "whisper-1", label: "Whisper 1", provider: "openai" },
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
export function match(raw, rules) {
  const url = new URL(raw)
  if (!["http:", "https:"].includes(url.protocol)) return null
  const path = url.origin + url.pathname
  const result = {}
  for (const { pattern, ...fields } of [...rules].sort((a, b) => a.pattern.length - b.pattern.length)) {
    if (patternFor(pattern) !== pattern) throw Error("Invalid site rule")
    if (path === pattern || path.startsWith(pattern + "/")) {
      for (const [key, value] of Object.entries(fields)) {
        if (
          ![
            "provider",
            "model",
            "autoEnter",
            "cleanup",
            "cleanupModel",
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
