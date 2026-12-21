// Package source notices without evaluating third-party package scripts.
import { createHash } from "node:crypto"
import { execFileSync } from "node:child_process"
import { existsSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from "node:fs"
import { join, resolve } from "node:path"
import { strict as assert } from "node:assert"

assert.ok(process.argv[2], "Supply a destination inside the staged package")
const target = resolve(process.argv[2])
mkdirSync(target, { recursive:true })
const pins = {
  "Bun.md": ["oven-sh/bun/bun-v1.4.5/LICENSE.md", "362fe32c954ec829240bd7429c53d705eef08c6bfa45ffc2d02005f857cba4dd"],
  "LGPL-3.0.txt": ["qt/qtbase/v6.10.2/LICENSES/LGPL-3.0-only.txt", "da7eabb7bafdf7d3ae5e9f223aa5bdc1eece45ac569dc21b3b037520b4464768"],
  "GPL-3.0.txt": ["qt/qtbase/v6.10.2/LICENSES/GPL-3.0-only.txt", "8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903"],
}
const {packages} = JSON.parse(readFileSync("package-lock.json","utf8"))
assert.equal(packages["node_modules/bun"].version,"1.4.5","Refresh the Bun notice pin")
for (const [name, [path, hash]] of Object.entries(pins)) {
  const bytes = execFileSync("curl", ["--fail", "--silent", "--show-error", "--max-time", "30", "--retry","2", "https://raw.githubusercontent.com/" + path])
  assert.equal(createHash("sha256").update(bytes).digest("hex"), hash, "Notice mismatch: " + name)
  writeFileSync(join(target, name), bytes)
}
const notices = [
  "Kol • third-party software",
  "The file workbench includes Bun. See Bun.md and https://github.com/oven-sh/bun/tree/bun-v1.4.5.",
  "The graphical application uses dynamically linked Qt 6 libraries from The Qt Company and contributors.",
  "Qt source: https://download.qt.io/archive/qt/6.10/6.10.2/single/ • https://code.qt.io/",
  "Qt libraries can be replaced. Reverse engineering for debugging such modifications is permitted.",
  "Some distributions include FFmpeg libraries. Source: https://ffmpeg.org/download.html.",
  "",
  readFileSync("native/window/icons/README.md", "utf8"),
]
for (const license of ["LICENSE-Lucide.txt", "LICENSE-SimpleIcons.md", "LICENSE-LobeHub.txt"])
  writeFileSync(join(target,license), readFileSync(join("native/window/icons",license)))
for (const [folder, pkg] of Object.entries(packages)) {
  if (!folder || pkg.dev || !existsSync(folder)) continue
  assert.ok(folder.startsWith("node_modules/") && !folder.includes(".."))
  const licenses = readdirSync(folder).filter(file => /^(license|copying|notice)([._-]|$)/i.test(file))
  notices.push(folder.slice(13) + " " + pkg.version + " (" + (pkg.license || "see below") + ")")
  for (const license of licenses) notices.push(readFileSync(join(folder, license), "utf8"))
}
writeFileSync(join(target, "THIRD-PARTY.txt"),notices.join("\n"))
