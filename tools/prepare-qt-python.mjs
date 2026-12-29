// Isolate the Qt downloader from packages preinstalled on the runner. A
// reviewed pip wheel supplies the age filter even on older runner images.
import assert from "node:assert/strict"
import { execFileSync } from "node:child_process"
import { appendFileSync, mkdtempSync, readFileSync, writeFileSync } from "node:fs"
import { join } from "node:path"
import { eligible } from "./dependency-policy.mjs"

const { GITHUB_PATH, RUNNER_TEMP } = process.env
assert(GITHUB_PATH && RUNNER_TEMP, "Expected a CI runner")
const [version, published, hash] = JSON.parse(readFileSync("packaging/dependencies.json","utf8")).tools.pip
eligible("pip", published)
assert.match(version, /^\d+\.\d+\.\d+$/)
assert.match(hash, /^[a-f0-9]{64}$/)
const root = mkdtempSync(join(RUNNER_TEMP, "kol-qt-python-"))
const windows = process.platform === "win32"
const python = windows ? "python" : "python3"
const bin = join(root, windows ? "Scripts" : "bin")
const requirements = join(root, "bootstrap.txt")
writeFileSync(requirements, "pip==" + version + " --hash=sha256:" + hash + "\n")
execFileSync(python, ["-m","venv",root], {stdio:"inherit"})
execFileSync(join(bin, windows ? "python.exe" : "python3"), [
  "-m","pip","--isolated","--disable-pip-version-check","install",
  "--require-hashes","--no-deps","--only-binary=:all:","--force-reinstall","-r",requirements,
], {stdio:"inherit"})
appendFileSync(GITHUB_PATH,bin + "\n")
