// Offline release signing. Run after downloading the verified DMG from a draft.
// The private file is Sparkle's base64-encoded 32-byte seed (generate_keys -x).
import {strict as assert} from "node:assert"
import {execFileSync} from "node:child_process"
import {createPrivateKey, createPublicKey, generateKeyPairSync, sign, verify} from "node:crypto"
import {mkdtempSync, readFileSync, rmSync, statSync, writeFileSync} from "node:fs"
import {homedir, tmpdir} from "node:os"
import {basename, dirname, join} from "node:path"

const [action, path, preview] = process.argv.slice(2)
const releaseKey = readFileSync(new URL("../packaging/macos/sparkle-public.key", import.meta.url),"utf8").trim()
const key = x => createPublicKey({key:{kty:"OKP", crv:"Ed25519", x:Buffer.from(x,"base64").toString("base64url")}, format:"jwk"})

function readPrivate() {
  const file = process.env.KOL_SPARKLE_KEY_FILE || join(homedir(),".local/share/kol-release/sparkle.key")
  assert.equal(statSync(file).mode & 0o077, 0, "Restrict signing key access to its owner")
  const seed = Buffer.from(readFileSync(file, "utf8").trim(), "base64")
  assert.equal(seed.length,32,"Expected a Sparkle signing seed")
  const privateKey = createPrivateKey({format:"jwk",key:{...key(releaseKey).export({format:"jwk"}), d:seed.toString("base64url")}})
  assert.ok(createPublicKey(privateKey).equals(key(releaseKey)), "Signing key does not match Kol")
  return privateKey
}

function item(file, signature, early, fixtureOrigin) {
  const name = basename(file)
  const version = /^kol-(\d+\.\d+\.\d+)-macos-arm64\.dmg$/.exec(name)?.[1]
  assert.ok(version,"Use the packaged arm64 DMG with its original name")
  const url = (fixtureOrigin || "https://github.com/DovieW/kol/releases/download/v"+version)+"/"+name
  return [
    "    <item>",
    "      <title>Kol "+version+"</title>",
    "      <sparkle:version>"+version+"</sparkle:version>",
    "      <sparkle:shortVersionString>"+version+"</sparkle:shortVersionString>",
    ...(early ? ["      <sparkle:channel>preview</sparkle:channel>"] : []),
    '      <enclosure url="'+url+'" length="'+statSync(file).size+'" type="application/octet-stream" sparkle:edSignature="'+signature+'" />',
    "    </item>",
  ].join("\n")
}

function feed(files, signatures, fixtureOrigin) {
  return Buffer.from([
    '<?xml version="1.0" encoding="utf-8"?>',
    '<rss version="2.0" xmlns:sparkle="http://www.andymatuschak.org/xml-namespaces/sparkle">',
    "  <channel>",
    "    <title>Kol for macOS</title>",
    "    <sparkle:bundleIdentifier>app.kol.dictation</sparkle:bundleIdentifier>",
    ...files.map((file,i)=>item(file,signatures[i],i>0,fixtureOrigin)).reverse(),
    "  </channel>",
    "</rss>",
    "",
  ].join("\n"))
}
function publish(files,privateKey,fixtureOrigin) {
  const signature = bytes => sign(null,bytes,privateKey).toString("base64")
  const content = feed(files,files.map(file=>signature(readFileSync(file))),fixtureOrigin)
  const trailer = "<!-- sparkle-signatures:\nedSignature: "+signature(content)+"\nlength: "+content.length+"\n-->\n"
  writeFileSync(join(dirname(files[0]),"appcast.xml"), Buffer.concat([content,Buffer.from(trailer)]))
}
function validate(files,publicKey) {
  const xml = readFileSync(join(dirname(files[0]),"appcast.xml"),"utf8")
  const match = /<!-- sparkle-signatures:\nedSignature: (.+)\nlength: (\d+)\n-->\n$/.exec(xml)
  assert.ok(match && match.index+match[0].length===xml.length,"Missing feed signature")
  const content = Buffer.from(xml.slice(0,match.index))
  assert.equal(content.length,Number(match[2]))
  assert.ok(verify(null,content,publicKey,Buffer.from(match[1],"base64")),"Invalid feed signature")
  const signatures = [...content.toString().matchAll(/sparkle:edSignature="([^"]+)"/g)].map(m=>m[1]).reverse()
  assert.equal(signatures.length,files.length)
  assert.deepEqual(content,feed(files,signatures))
  files.forEach((file,i)=>assert.ok(verify(null,readFileSync(file),publicKey,Buffer.from(signatures[i],"base64")),"Invalid DMG signature"))
  return signatures
}
if (action === "--test-updater") {
  const { checkUpdate } = await import("./test-sparkle.mjs")
  const pair = generateKeyPairSync("ed25519")
  const publicKey = Buffer.from(pair.publicKey.export({format:"jwk"}).x,"base64url").toString("base64")
  await checkUpdate(path,publicKey,(file,origin)=>publish([file],pair.privateKey,origin))
} else if (action === "--test") {
  const folder = mkdtempSync(join(tmpdir(),"kol-signing-"))
  try {
    const files = ["4.3.0","4.3.1"].map(v=>join(folder,"kol-"+v+"-macos-arm64.dmg"))
    const pair = generateKeyPairSync("ed25519")
    files.forEach(file=>writeFileSync(file,"fixture"))
    publish(files,pair.privateKey)
    const signatures = validate(files,pair.publicKey)
    if (path) {
      const seed = join(folder,"test.key")
      writeFileSync(seed,Buffer.from(pair.privateKey.export({format:"jwk"}).d,"base64url").toString("base64"),{mode:0o600})
      const check = (...args)=>execFileSync(path,["--ed-key-file",seed,"--verify",...args],{stdio:"inherit"})
      check(join(folder,"appcast.xml"))
      check(files[0],signatures[0])
    }
    writeFileSync(files[0],"changed")
    assert.throws(()=>validate(files,pair.publicKey),/Invalid DMG signature/)
    const appcast = join(folder,"appcast.xml")
    writeFileSync(appcast,readFileSync(appcast,"utf8").replace("Kol for","K0l for"))
    assert.throws(()=>validate(files,pair.publicKey),/Invalid feed signature/)
  } finally { rmSync(folder,{recursive:true,force:true}) }
} else {
  assert.ok(["--sign","--verify"].includes(action) && path,"Usage: node tools/sign-macos.mjs --sign|--verify stable.dmg [preview.dmg]")
  const files = preview ? [path,preview] : [path]
  if (action==="--sign") publish(files,readPrivate())
  validate(files,key(releaseKey))
}
console.log("Verified Sparkle feed and download signatures.")
