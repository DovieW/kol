import { execFile } from "node:child_process"

interface Options { cwd?: string, signal?: AbortSignal, timeoutMs?: number }

// These helpers process untrusted media. Neither stderr (which may include
// signed URLs) nor inherited provider credentials belong in run manifests.
export function command([tool, ...args]: string[], options: Options = {}): Promise<string> {
  if (!tool || !["ffmpeg", "ffprobe", "yt-dlp"].includes(tool)) throw new Error("Unsupported media tool.")
  const path = Bun.which(tool)
  if (!path) throw new Error(`Install ${tool} and make it available on PATH.`)
  if (options.signal?.aborted) throw new Error("Media preparation paused.")
  const env = { ...process.env }
  for (const name of Object.keys(env)) if (/_API_KEY$|^AZURE_SPEECH|^FFREPORT$/i.test(name)) delete env[name]
  const timeout = options.timeoutMs ?? (tool === "ffprobe" ? 60_000 : 30 * 60_000)
  const flags = tool === "yt-dlp" ? ["--ignore-config", "--no-plugin-dirs", "--no-progress"]
    : ["-protocol_whitelist", "file,pipe", ...(tool === "ffmpeg" ? ["-nostdin"] : [])]
  return new Promise((resolve, reject) => {
    const task = execFile(path, [...flags, ...args], {
      cwd: options.cwd, windowsHide: true, env, timeout, signal: options.signal,
      killSignal: "SIGKILL", maxBuffer: 16 * 1024 * 1024, encoding:"utf8",
    }, (error, output) => {
      if (!error) return resolve(output)
      if (options.signal?.aborted) return reject(new Error("Media preparation paused."))
      if (error.killed) return reject(new Error(`${tool} timed out or exceeded the output limit.`))
      reject(new Error(`${tool} failed. Check the media, available storage and the tool installation.`))
    })
    task.stdin?.end()
  })
}

export function commandExists(name: string): boolean {
  const path = Bun.which(name)
  return typeof path === "string" && path.length > 0
}
