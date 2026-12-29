// Developer-only runner. Use the lockfile's platform binary without executing
// postinstall or allowing the wrapper to download an additional executable.
import { spawnSync } from "node:child_process"
import { resolve } from "node:path"
const os = process.platform === "win32" ? "windows" : process.platform
const cpu = process.arch === "arm64" ? "aarch64" : process.arch
const libc = os === "linux" && !process.report.getReport().header.glibcVersionRuntime ? "-musl" : ""
const binary = resolve("node_modules/@oven/bun-" + os + "-" + cpu + libc, "bin", os === "windows" ? "bun.exe" : "bun")
const result = spawnSync(binary, process.argv.slice(2), {stdio:"inherit"})
if (result.error) throw result.error
process.exitCode = result.status ?? 1
