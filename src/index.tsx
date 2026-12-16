#!/usr/bin/env bun
import { HELP, VERSION, runCli } from "./cli"
import { Library } from "./storage"

process.umask(0o077)

const argv = process.argv.slice(2)
if (["version", "--version"].includes(argv[0] || "")) {
  console.log(`transcribe ${VERSION}`)
  process.exit(0)
}
if (["help", "--help", "-h"].includes(argv[0] || "")) {
  console.log(HELP)
  process.exit(0)
}

if (argv[0] === "meetings" || argv[0]?.startsWith("chrome-extension://")) {
  const { runMeetings } = await import("./meetings")
  try { await runMeetings(argv) }
  catch { if(argv[0]==="meetings") console.error("Meetings failed. Check your model, provider access, and input.");process.exit(1) }
  process.exit(0)
}
let library: Library | undefined
try {
  library = new Library()
  if (argv[0] !== "migrate") library.discoverLegacy()
  if (argv[0] === "--native-bridge" && !process.stdin.isTTY) {
    const { serveWorkbench } = await import("./workbench")
    await serveWorkbench(library)
  } else if (!argv.length) {
    if (!process.stdin.isTTY || !process.stdout.isTTY) { console.error(HELP); process.exitCode = 2 }
    else await (await import("./tui")).runTui(library)
  } else process.exitCode = await runCli(argv, library)
} catch (error) {
  console.error(`transcribe: ${(error as Error).message}`)
  process.exitCode = 1
} finally {
  library?.close()
}
