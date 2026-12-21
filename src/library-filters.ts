import { searchKey } from "./search"

type Values = Record<string, unknown>
export function libraryCursor(args: Values) {
  const before = args.before as Values | undefined
  if (!before || typeof before.started !== "number" || !Number.isFinite(before.started) ||
      typeof before.id !== "string") return null
  return { started: before.started, id: before.id, scope: typeof before.scope === "string" ? before.scope : "" }
}

export function matchesLibrary(row: Values, options: unknown) {
  if (!options || typeof options !== "object") return true
  const f = options as Values
  if (typeof f.imported === "boolean" && f.imported !== Boolean(row.imported)) return false
  if (typeof f.from === "number" && Number(row.started) < f.from) return false
  if (typeof f.until === "number" && Number(row.started) >= f.until) return false
  for (const key of ["bytes", "seconds", "words"]) {
    const min = f[key+"Min"], max = f[key+"Max"], value = row[key]
    if (typeof min === "number" && (typeof value !== "number" || value < min)) return false
    if (typeof max === "number" && (typeof value !== "number" || value > max)) return false
  }
  for (const key of ["model","provider","app"]) {
    const term = f[key]
    if (typeof term === "string" && !searchKey(String(row[key] ?? "")).includes(searchKey(term.trim()))) return false
  }
  for (const key of ["status","profile"])
    if (f[key] && f[key] !== row[key]) return false
  return typeof f.hasAudio !== "boolean" || f.hasAudio === row.hasAudio
}

// A word is one whitespace-delimited run containing a letter or number.
// Keep the state across file stream boundaries, including long Unicode words.
export class WordCounter {
  count = 0
  private inside = false
  add(text: string) {
    for (const token of text.matchAll(/\S+|\s+/gu)) {
      if (/\s/u.test(token[0])) this.inside = false
      else if (!this.inside && /[\p{L}\p{N}]/u.test(token[0])) {
        this.inside = true
        this.count++
      }
    }
  }
}
