// Exercise Chrome's native messaging entry point without Chrome or a live provider.
import assert from "node:assert/strict"
import { execFileSync } from "node:child_process"
import { mkdtempSync, mkdirSync, writeFileSync, readFileSync, rmSync } from "node:fs"
import { tmpdir } from "node:os"
import { join, resolve } from "node:path"

const exe = resolve(process.argv[2] || "build/squashfs-root/AppRun")
const root = mkdtempSync(join(tmpdir(), "kol-meetings-"))
// An extracted AppRun stands in for the persistent image in CI without FUSE.
const env = {
    ...process.env,
    APPIMAGE:exe,
    HOME:root,
    KOL_HOME:join(root, "kol"),
    TRANSCRIBE_STATE_DIR:join(root, "state"),
    XDG_CONFIG_HOME:join(root, "config"),
}
function frame(message) {
    const body = Buffer.from(JSON.stringify(message))
    const size = Buffer.alloc(4)
    size.writeUInt32LE(body.length)
    return Buffer.concat([size, body])
}
try {
    mkdirSync(env.KOL_HOME, {mode:0o700})
    writeFileSync(join(env.KOL_HOME,"settings.json"),JSON.stringify({featureCli:true,featureMeetings:true}),{mode:0o600})
    execFileSync(exe, ["workbench", "meetings", "register"], {env, timeout:10000})
    const path = join(env.XDG_CONFIG_HOME, "google-chrome/NativeMessagingHosts/app.kol.meetings.json")
    const manifest = JSON.parse(readFileSync(path, "utf8"))
    assert.equal(manifest.path, exe)
    const input = Buffer.concat([
        frame({action:"library", protocol:2, scope:"a".repeat(64)}),
        frame({action:"list", offset:0}),
    ])
    let result = execFileSync(manifest.path, [manifest.allowed_origins[0]], {env, input, timeout:10000})
    const replies = []
    while (result.length) {
        const end = 4 + result.readUInt32LE()
        assert.ok(end <= result.length, "Truncated native message")
        replies.push(JSON.parse(result.subarray(4, end).toString("utf8")))
        result = result.subarray(end)
    }
    assert.deepEqual(replies, [{ok:true, protocol:2}, {ok:true, items:[]}])
    console.log("Packaged meeting host registration and library round trip passed.")
} finally {
    rmSync(root, {recursive:true, force:true})
}
