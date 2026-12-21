import { createHash } from "node:crypto"
import { existsSync, lstatSync, mkdirSync, mkdtempSync, renameSync, rmSync, statSync } from "node:fs"
import { basename, join, resolve } from "node:path"
import { command } from "./process"
import { expandUserPath } from "./paths"
import type { Settings, SourceKind } from "./types"

export interface InputInfo { kind: SourceKind, locator: string, title: string, fingerprint: string | null, playlistId?: string, entries?: PlaylistEntry[], playlistSize?: number }
export interface PlaylistEntry { position: number, locator: string, title: string, videoId: string }

export function requireMediaFile(input: string): string {
  const locator = resolve(expandUserPath(input))
  if (!existsSync(locator)) throw new Error(`Media file not found: ${locator}`)
  if (!statSync(locator).isFile()) throw new Error(`Choose a media file, not a directory or device: ${locator}`)
  return locator
}

export async function inspectInput(input: string): Promise<InputInfo> {
  if (!/^https?:\/\//i.test(input)) {
    const locator = requireMediaFile(input)
    const stat = statSync(locator)
    const fingerprint = createHash("sha256").update(`${locator}\0${stat.size}\0${stat.mtimeMs}`).digest("hex")
    return { kind: "local", locator, title: basename(locator), fingerprint }
  }
  const json = JSON.parse(await command(["yt-dlp", "--flat-playlist", "--dump-single-json", "--no-warnings", input], { timeoutMs: 60_000 }))
  const title = String(json.title || json.fulltitle || json.id || input)
  const fingerprint = json.id ? String(json.id) : null
  if (!Array.isArray(json.entries)) return { kind:"youtube", locator:input, title, fingerprint }
  const entries = json.entries.flatMap((entry: any, position: number) => !entry?.id ? [] : [{
      position,
      videoId: String(entry.id),
      locator: /^https?:\/\//.test(String(entry.url || "")) ? String(entry.url) : `https://www.youtube.com/watch?v=${entry.id}`,
      title: String(entry.title || entry.id),
    }])
  if (!entries.length) throw new Error("This playlist has no available videos.")
  return { kind:"playlist", locator:input, title, fingerprint, entries, playlistSize: json.entries.length,
    playlistId: fingerprint || createHash("sha256").update(input).digest("hex").slice(0,12) }
}

export async function durationSeconds(path: string, signal?:AbortSignal): Promise<number> {
  const output = await command(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "default=noprint_wrappers=1:nokey=1", path], { signal })
  const duration = Number(output.trim())
  if (!Number.isFinite(duration) || duration <= 0) throw new Error(`Could not determine media duration: ${path}`)
  return duration
}

const preparations = new Map<string, Promise<string>>()

export function prepareAudio(locator: string, kind: SourceKind, cacheDirectory: string, signal?: AbortSignal): Promise<string> {
  const key = resolve(cacheDirectory)
  const active = preparations.get(key)
  if (active) return active
  const work = prepareAudioOnce(locator, kind, key, signal).finally(() => preparations.delete(key))
  preparations.set(key, work)
  return work
}

async function prepareAudioOnce(locator: string, kind: SourceKind, cacheDirectory: string, signal?: AbortSignal): Promise<string> {
  if (kind === "local") requireMediaFile(locator)
  mkdirSync(cacheDirectory, { recursive: true, mode: 0o700 })
  const target = join(cacheDirectory, "source.mp3")
  const existing = lstatSync(target, { throwIfNoEntry: false })
  if (existing && (!existing.isFile() || existing.nlink !== 1)) throw new Error("Invalid prepared audio file. Restart this run from the original media.")
  if (existing?.size) return target
  const work = mkdtempSync(join(cacheDirectory, "prepare-"))
  try {
    let source = locator
    if (kind !== "local") {
      if (!/^https?:\/\//i.test(locator)) throw new Error("Expected an HTTP or HTTPS media link.")
      const downloaded = join(work, "download.%(ext)s")
      await command(["yt-dlp", "--no-playlist", "-f", "bestaudio/best", "-o", downloaded, "--", locator], {signal})
      const candidates = Array.from(new Bun.Glob("download.*").scanSync({cwd:work, absolute:true}))
        .filter(path => !/\.(part|ytdl|temp)$/.test(path))
      if (candidates.length !== 1) throw new Error("yt-dlp did not produce a complete audio file.")
      source = candidates[0]!
    }
    const temporary = join(work,"source.mp3")
    await command(["ffmpeg", "-v", "error", "-y", "-i", source, "-vn", "-map_metadata", "-1", "-ac", "1", "-ar", "16000", "-c:a", "libmp3lame", "-b:a", "32k", temporary], {signal})
    if (!statSync(temporary).size) throw new Error("The media did not contain readable audio.")
    renameSync(temporary, target)
    return target
  } finally { rmSync(work, {recursive:true,force:true}) }
}

export interface ChunkPlan { position: number, startSeconds: number, durationSeconds: number, path: string, status: "pending" }

export function chunkPath(directory: string, position: number): string {
  return join(directory, `chunk-${String(position + 1).padStart(5, "0")}.mp3`)
}

export async function createChunks(audio: string, directory: string, settings: Settings, signal?:AbortSignal): Promise<ChunkPlan[]> {
  mkdirSync(directory, { recursive: true, mode: 0o700 })
  const total = await durationSeconds(audio,signal)
  const step = settings.chunkSeconds - settings.chunkOverlapSeconds
  if (!Number.isSafeInteger(step) || step <= 0 || 1 + Math.ceil(Math.max(0, total - settings.chunkSeconds) / step) > 10000)
    throw new Error("Choose a longer chunk or shorter overlap. A file may have at most 10,000 chunks.")
  const chunks: ChunkPlan[] = []
  for (let start = 0, position = 0; start < total; start += step, position++) {
    const duration = Math.min(settings.chunkSeconds, total - start)
    const path = chunkPath(directory,position)
    if (signal?.aborted) throw new Error("Media preparation paused.")
    const temporary = join(directory, crypto.randomUUID() + ".part.mp3")
    try {
      await command(["ffmpeg", "-v", "error", "-y", "-ss", String(start), "-t", String(duration), "-i", audio, "-vn", "-map_metadata", "-1", "-ac", "1", "-ar", "16000", "-c:a", "libmp3lame", "-b:a", "32k", temporary], {signal})
      const size = statSync(temporary).size
      if (!size) throw new Error(`Chunk ${position + 1} contained no audio.`)
      if (size > settings.maxUploadMb * 1024 * 1024) throw new Error(`Chunk ${position + 1} exceeds ${settings.maxUploadMb} MB; reduce chunk seconds.`)
      renameSync(temporary,path)
    } finally { rmSync(temporary,{force:true}) }
    chunks.push({ position, startSeconds: start, durationSeconds: duration, path, status: "pending" })
    if (start + duration >= total) break
  }
  return chunks
}

export async function downloadYoutubeSubtitles(url: string, directory: string, signal?: AbortSignal): Promise<string> {
  mkdirSync(directory, { recursive: true, mode: 0o700 })
  const scratch = mkdtempSync(join(directory,"attempt-"))
  try {
    const template = join(scratch, "subtitle")
    await command(["yt-dlp", "--no-playlist", "--skip-download", "--write-subs", "--write-auto-subs", "--sub-langs", "en.*,en", "--sub-format", "vtt", "-o", template, "--", url], {signal})
    const candidates = Array.from(new Bun.Glob("subtitle*.vtt").scanSync({ cwd: scratch, absolute: true })).sort()
    if (!candidates[0]) throw new Error("No English YouTube subtitles were available.")
    const content = await Bun.file(candidates[0]).text()
    const text = captionText(content)
    if (!text.trim()) throw new Error("No readable subtitles were available.")
    return text.trim()
  } finally { rmSync(scratch, { recursive:true, force:true }) }
}

// Read cue blocks before stripping markup. Identifiers, timestamps and NOTE
// blocks have meaning only before a cue's payload, which can itself be numeric.
export function captionText(content: string) {
  const entities: Record<string,string> = {amp:"&",lt:"<",gt:">",nbsp:" ",lrm:"\u200e",rlm:"\u200f",quot:'"',apos:"'"}
  const blocks = content.replace(/^\uFEFF/, "").replace(/\r\n?/g,"\n").trim().split(/\n(?:[ \t]*\n)+/)
  const result: string[] = []
  const timed = blocks.some(block => block.includes("-->"))
  for (const block of blocks) {
    const lines = block.split("\n")
    if (/^(WEBVTT|NOTE|STYLE|REGION)(?:\s|$)/.test(lines[0]!)) continue
    const time = lines.findIndex(line => line.includes("-->"))
    if (timed && time < 0) continue
    for (const line of lines.slice(time + 1)) {
      const text = line.replace(/<[^>]+>/g, "").replace(/&(amp|lt|gt|nbsp|lrm|rlm|quot|apos);/g,
        (_, key: string) => entities[key]!).trim()
      if (text && text !== result.at(-1)) result.push(text)
    }
  }
  return result.join("\n")
}
