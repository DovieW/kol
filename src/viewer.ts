import type { RunRecord, TranscriptDocument } from "./types"

export interface TextMatch { index: number, line: number, column: number }

export function formatTimestamp(seconds: number | null): string {
  if (seconds === null || !Number.isFinite(seconds)) return "--:--"
  const total = Math.max(0, Math.floor(seconds))
  const hours = Math.floor(total / 3600)
  const minutes = Math.floor((total % 3600) / 60)
  const remainder = total % 60
  return hours
    ? `${String(hours).padStart(2, "0")}:${String(minutes).padStart(2, "0")}:${String(remainder).padStart(2, "0")}`
    : `${String(minutes).padStart(2, "0")}:${String(remainder).padStart(2, "0")}`
}

export function formatTranscript(document: TranscriptDocument): string {
  if (!document.segments.length) return document.text
  return document.segments.map((segment) => {
    const speaker = segment.speaker ? ` ${segment.speaker}` : ""
    return `[${formatTimestamp(segment.start)}]${speaker}  ${segment.text}`
  }).join("\n")
}

export function findTextMatches(text: string, query: string): TextMatch[] {
  if (!query) return []
  const pattern = new RegExp(query.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"), "giu")
  const matches: TextMatch[] = []
  let line = 0, start = 0, next = text.indexOf("\n")
  for (const match of text.matchAll(pattern)) {
    const index = match.index
    while (next >= 0 && next < index) {
      start = next + 1
      next = text.indexOf("\n",start)
      line++
    }
    matches.push({index, line, column:index-start})
  }
  return matches
}

export function viewerMetadata(run: RunRecord | null, document: TranscriptDocument | null): string {
  if (!run && !document) return "Text result"
  const provider = run?.provider || document?.provider
  const model = run?.model || document?.model
  const language = run?.settings.language || document?.language
  const completed = run?.completedAt ? new Date(run.completedAt).toLocaleString() : document?.createdAt ? new Date(document.createdAt).toLocaleString() : ""
  return [provider && model ? `${provider}/${model}` : provider || model, language, completed].filter(Boolean).join(" · ")
}
