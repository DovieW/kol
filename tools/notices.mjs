// Package source notices without evaluating third-party package scripts.
import { createHash } from "node:crypto"
import { execFileSync } from "node:child_process"
import { mkdirSync, readFileSync, writeFileSync } from "node:fs"
import { join, resolve } from "node:path"
import { strict as assert } from "node:assert"

assert.ok(process.argv[2], "Supply a destination inside the staged package")
const target = resolve(process.argv[2])
mkdirSync(target, { recursive:true })
const {native:{Qt}, bundled:{FFmpeg}} = JSON.parse(readFileSync("packaging/dependencies.json", "utf8"))
const pins = {
  "LGPL-2.1.txt": [`FFmpeg/FFmpeg/n${FFmpeg.version}/COPYING.LGPLv2.1`, "246041b6ecf9bc32d718a62c57877c78b5eb397b6467e74ed7ae2626ab189c30"],
  "LGPL-3.0.txt": [`qt/qtbase/v${Qt.version}/LICENSES/LGPL-3.0-only.txt`, "da7eabb7bafdf7d3ae5e9f223aa5bdc1eece45ac569dc21b3b037520b4464768"],
  "GPL-3.0.txt": [`qt/qtbase/v${Qt.version}/LICENSES/GPL-3.0-only.txt`, "8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903"],
}
for (const [name, [path, hash]] of Object.entries(pins)) {
  const bytes = execFileSync("curl", ["--fail", "--silent", "--show-error", "--max-time", "30", "--retry","2", "https://raw.githubusercontent.com/" + path])
  assert.equal(createHash("sha256").update(bytes).digest("hex"), hash, "Notice mismatch: " + name)
  writeFileSync(join(target, name), bytes)
}
const notices = [
  "Kol • third-party software",
  "The graphical application uses dynamically linked Qt 6 libraries from The Qt Company and contributors.",
  "Qt source: " + (process.platform === "linux" ? "https://download.qt.io/archive/qt/" : Qt.source + "single/") + " • https://code.qt.io/",
  "Qt libraries can be replaced. Reverse engineering for debugging such modifications is permitted.",
  "Some distributions include FFmpeg libraries under LGPL 2.1 or later.",
  "FFmpeg source: " + (process.platform === "linux" ? "https://ffmpeg.org/download.html" : FFmpeg.source),
  "",
  readFileSync("native/window/icons/README.md", "utf8"),
]
for (const license of ["LICENSE-Lucide.txt", "LICENSE-SimpleIcons.md", "LICENSE-LobeHub.txt"])
  writeFileSync(join(target,license), readFileSync(join("native/window/icons",license)))
for (const codec of ["opus","ogg"])
  notices.push(codec, readFileSync("native/audio/codecs/"+codec+".LICENSE","utf8"))
writeFileSync(join(target, "THIRD-PARTY.txt"),notices.join("\n"))
