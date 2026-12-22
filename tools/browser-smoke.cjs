// Optional Linux integration: an isolated Chrome profile, no live tabs or API requests.
const { chromium } = require("playwright")
const fs = require("node:fs")
const { execFileSync } = require("node:child_process")
const { join, resolve } = require("node:path")
const assert = require("node:assert/strict")
const net = require("node:net")
const crypto = require("node:crypto")
const root = fs.mkdtempSync("/tmp/kol-browser-")
const env = {
  ...process.env,
  HOME: root,
  XDG_CONFIG_HOME: join(root, ".config"),
  KOL_HOME: join(root, "kol"),
}
const id = (hash) =>
  crypto
    .createHash("sha256")
    .update(hash)
    .digest("hex")
    .slice(0, 32)
    .replace(/./g, (x) => String.fromCharCode(97 + parseInt(x, 16)))
function read(status = false) {
  return new Promise((resolve, reject) => {
    const client = net.connect(join(env.KOL_HOME, status ? "session.sock.ack" : "session.sock.web"))
    let data = ""
    client.on("data", (b) => (data += b))
    client.on("error", reject)
    client.setTimeout(2000, () => client.destroy(Error("timeout")))
    client.on("end", () => resolve(status ? data.trim() : JSON.parse(data || "{}")))
  })
}
async function run() {
  const dir = join(root, "extension")
  fs.cpSync(resolve("extension"), dir, { recursive: true })
  const extId = id(Buffer.from(require(join(dir, "manifest.json")).key, "base64"))
  const mods = process.argv[3] ? fs.realpathSync(process.argv[3]) : null
  const flags = [dir]
  if (mods) {
    flags.push(mods)
    // An unpacked development build has a different ID from the signed release.
    const store = join(dir, "store.js")
    fs.writeFileSync(
      store,
      fs.readFileSync(store, "utf8").replace("heohbljjdnlklnheaohejlgkakcbfdhe", id(mods)),
    )
  }
  execFileSync(resolve(process.argv[2] || "build/kol"), ["browser", "install"], { env })
  const palette = { theme: "dark", accentColor: "#48bc78" }
  const setTheme = (theme) =>
    fs.writeFileSync(join(env.KOL_HOME, "settings.json"), JSON.stringify({ ...theme, language: "he", appRules: [] }))
  fs.mkdirSync(env.KOL_HOME, { recursive: true })
  setTheme(palette)
  fs.cpSync(
    join(env.XDG_CONFIG_HOME, "chromium/NativeMessagingHosts"),
    join(root, "profile/NativeMessagingHosts"),
    { recursive: true },
  )
  const ctx = await chromium.launchPersistentContext(join(root, "profile"), {
    channel: "chromium",
    executablePath: process.env.KOL_TEST_CHROMIUM,
    viewport: { width: 384, height: 600 },
    headless: true,
    env,
    args: ["--disable-extensions-except=" + flags.join(","), "--load-extension=" + flags.join(",")],
  })
  try {
    ctx.setDefaultTimeout(5000)
    const page = await ctx.newPage()
    page.on("pageerror", (e) => console.error(e.message))
    await page.goto("chrome-extension://" + extId + "/popup.html")
    const connected = () => page.locator("#connect").filter({ hasText: "Connected" }).waitFor()
    const shot = async (name) => {
      if (process.env.KOL_WINDOW_SHOTS)
        await page.locator("main").screenshot({ path: join(process.env.KOL_WINDOW_SHOTS, name + ".png") })
    }
    await connected()
    assert.equal(await read(true), require(join(dir, "manifest.json")).version)
    const cached = () => page.evaluate(() => JSON.parse(localStorage.getItem("kol-palette")))
    assert.deepEqual(await cached(), palette)
    await page.locator("#pattern:enabled").waitFor()
    if (mods) await page.locator("#storage").waitFor()
    assert.equal(await page.locator("#storage").isVisible(), !!mods)
    await shot("popup")
    setTheme({ theme: "light", accentColor: "#745ada,#4478ff" })
    await page.locator("#connect").click()
    await connected()
    assert.equal((await cached()).theme, "light")
    await shot("popup-light")
    const feedback = async (message) => {
      await page.locator("#result").filter({ hasText: message }).waitFor()
      for (const id of ["result", "save"]) {
        const box = await page.locator("#" + id).boundingBox()
        assert.ok(box && box.y >= 0 && box.y + box.height <= 600, id + " outside popup")
      }
      assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth))
    }
    const opened = []
    const resident = net.createServer((socket) => {
      let data = ""
      socket.on("data", (chunk) => {
        data += chunk
        if (!data.endsWith("\n")) return
        opened.push(JSON.parse(data))
        socket.end('{"ok":true}\n')
      })
    })
    await new Promise(resolve => resident.listen(join(env.KOL_HOME, "session.sock"), resolve))
    try {
      await page.locator("#pattern").fill("https://example.test/path?tag=blue#one")
      await page.locator("#openSite").click()
      await feedback("without a query or fragment")
      assert.equal(opened.length, 0)
      await page.locator("#pattern").fill("https://EXAMPLE.test:443/chat/")
      await page.locator("#openSite").click()
      await feedback("Opened site settings")
      assert.deepEqual(opened, [{ action: "show", params: { page: "siteRules:https://example.test/chat" } }])
      await page.locator("#enter").selectOption({ index: 2 })
      await page.locator("#openSite").click()
      await feedback("Save or discard your edits")
      assert.equal(opened.length, 1)
    } finally {
      resident.close()
    }
    await page.locator("#pattern").fill("https://example.test/path?tag=blue#one")
    await page.locator("#enter").selectOption({ index: 2 })
    await page.locator("#save").click()
    await feedback("without a query or fragment")
    assert.equal(await page.locator("#pattern").getAttribute("aria-invalid"), "true")
    assert.equal(await page.evaluate(() => document.activeElement.id), "pattern")
    const edit = async (send) => {
      await page.locator("#pattern").fill("https://example.test/chat")
      await page.locator("#enter").selectOption({ index: send ? 2 : 1 })
      await page.locator("#model").selectOption({ index: 2 })
      await page.locator("#cleanup").selectOption({ index: 2 })
      await page.locator("#provider").selectOption("openai")
      await page.locator("#textModel").selectOption("gpt-6.2-astra")
      await page.locator("#tier").selectOption("ultrafast")
      await page.locator("#effort").selectOption("low")
      await page.locator("#prompt").fill("Use sentence case.")
      await page.locator("#save").click()
      await feedback("Saved for your next dictation.")
    }
    await edit(!mods)
    const address = "https://example.test/chat"
    await page.locator("#prompt").fill("Unsaved instructions")
    await page.locator("#list").selectOption({ index: 0 })
    await page.locator("#list").selectOption(address)
    assert.equal(await page.locator("#prompt").inputValue(), "Unsaved instructions")
    await page.locator("#discard").click()
    assert.equal(await page.locator("#prompt").inputValue(), "Use sentence case.")
    await page.locator("#remove").click()
    assert.equal(await page.locator("#removalSite").textContent(), address)
    await page.keyboard.press("Escape")
    assert.equal(await page.locator("#list").inputValue(), address)
    if (!mods) {
      assert.equal(await page.locator("#storage").isVisible(), false)
      assert.ok(!(await page.locator("main").innerText()).includes("Browser Mods"))
      assert.equal(await page.locator("#source").inputValue(), "local")
      assert.equal(await page.locator("#list").inputValue(), address)
      assert.ok(await page.locator("#pattern").isEnabled())
      await page.locator("#remove").click()
      await page.locator("#confirmRemove").click()
      await feedback("Rule removed.")
      assert.equal(await page.locator("#list option").count(), 1)
      await edit(true)
    }
    if (mods) {
      await page.locator("#source").selectOption("mods")
      await edit(true)
      const request = (msg) =>
        page.evaluate(
          ([target, data]) => chrome.runtime.sendMessage(target, data).catch(() => null),
          [id(mods), msg],
        )
      const saved = await request({ op: "kol.read.v1" })
      assert.equal(saved.rules[0].autoEnter, true)
      assert.deepEqual(await request({ op: "kol.write.v1", revision: 0, rules: [] }), {
        error: "conflict",
      })
      assert.ok(
        !(await request({
          op: "kol.write.v1",
          revision: saved.revision,
          rules: [{ pattern: "https://example.test", key: "not allowed" }],
        })),
      )
      assert.deepEqual(await request({ op: "kol.read.v1" }), saved)
    }
    await shot("extension")
    const home = "https://example.test"
    // Full site rules are local to Kol. Chrome never needs the profile,
    // microphone, image policy or cleanup prompt to decide which paths match.
    setTheme({
      ...palette,
      siteRules: [
        { pattern: home, device: "local-device" },
        { pattern: address + "/", cleanupPrompt: "local-only", screenMode: "window" },
        { pattern: "https://other.test", cleanup: false },
      ],
    })
    const web = await ctx.newPage()
    await web.route("**/*", (r) => r.fulfill({ contentType: "text/html", body: "<input autofocus>" }))
    await web.goto("https://example.test/chat/room?secret=never")
    const first = await read()
    assert.deepEqual(first.matches, [home, address])
    for (const privateField of ["local-device", "local-only", "screenMode", "/room"])
      assert.ok(!JSON.stringify(first).includes(privateField))
    assert.equal(first.rule?.autoEnter, true)
    assert.equal(first.rule.cleanupPrompt, "Use sentence case.")
    assert.equal(first.rule.cleanupModel, "gpt-6.2-astra")
    assert.equal(first.rule.serviceTier, "ultrafast")
    assert.equal(first.rule.effort, "low")
    assert.equal(first.rule.model, "gpt-live-transcribe")
    assert.ok(!JSON.stringify(first).includes("secret"))
    assert.deepEqual(await read(), first)
    await web.goto("https://example.test/chatty")
    const second = await read()
    assert.deepEqual(second.matches, [home])
    assert.notEqual(first.token, second.token)
    assert.deepEqual(second.rule, {})
    await web.goto("https://example.test/chat/room")
    assert.notEqual(first.token, (await read()).token)
    setTheme(palette)
    const removed = await read()
    assert.ok(!removed.matches)
    assert.deepEqual(removed.rule, first.rule)
    console.log(
      "Site matching, persistence, native messaging and navigation invalidation passed",
      mods ? "with Browser Mods" : "standalone",
    )
  } finally {
    await ctx.close()
  }
}
run()
  .finally(() => fs.rmSync(root, { recursive: true, force: true }))
  .catch((e) => {
    console.error(e)
    process.exitCode = 1
  })
