import { match, matchDesktop } from "./rules.js"
import { addSiteRule, load } from "./store.js"

const waiting = new Set()
let compatible = null
let reconnectDelay = 300
let retry
let port
let opening
let epoch = crypto.randomUUID()
let active
const changed = () => {
  epoch = crypto.randomUUID()
}
chrome.tabs.onActivated.addListener(changed)
chrome.tabs.onReplaced.addListener(changed)
chrome.tabs.onRemoved.addListener((id) => {
  if (id === active) changed()
})
chrome.tabs.onUpdated.addListener((id, info) => {
  if (id === active && (info.url || info.status === "loading")) changed()
})
chrome.windows.onFocusChanged.addListener(changed)
chrome.storage.local.onChanged.addListener(changed)

async function current() {
  const win = await chrome.windows.getLastFocused()
  if (!win.focused || win.incognito || win.type !== "normal") return
  const [tab] = await chrome.tabs.query({ active: true, windowId: win.id })
  if (!tab?.id || tab.incognito || tab.pendingUrl || !/^https?:\/\//.test(tab.url)) return
  return tab
}
async function context(patterns) {
  const before = epoch
  const tab = await current()
  if (!tab) return {}
  if (active !== tab.id) active = tab.id
  const { shared = false } = await chrome.storage.local.get("shared")
  const data = await load(shared)
  const rule = match(tab.url, data.rules)
  const after = await current()
  if (!after || after.id !== tab.id || after.url !== tab.url || epoch !== before) return { error: true }
  return { token: [epoch, tab.id, shared, data.revision].join(":"), rule, matches: matchDesktop(tab.url, patterns) }
}
function answer(result) {
  for (const done of waiting) done(result)
}
function connect() {
  if (port) return
  clearTimeout(retry)
  const link = chrome.runtime.connectNative("app.kol.rules")
  port = link
  link.onDisconnect.addListener(() => {
    void chrome.runtime.lastError
    if (port !== link) return
    port = null
    compatible = null
    changed()
    answer(null)
    opening?.(false)
    // Handle installation order and host replacement, then stop. Opening
    // the popup can always initiate another attempt without a background poll.
    if (reconnectDelay <= 9600) {
      retry = setTimeout(connect, reconnectDelay)
      reconnectDelay *= 2
    }
  })
  link.onMessage.addListener(async ({ id, addRule, patterns, writing, theme, siteOpened, compatible: matchVersion }) => {
    if (port !== link) return
    if (typeof siteOpened === "boolean") {
      opening?.(siteOpened)
      return
    }
    if (typeof matchVersion === "boolean") {
      compatible = matchVersion
      reconnectDelay = 300
      await chrome.action.setBadgeText({ text: compatible ? "" : "!" })
      await chrome.action.setTitle({ title: compatible ? "Kol" : "Update Kol extension in Rules" })
      return
    }
    if (writing) {
      answer({ writing, theme, compatible, patterns })
      return
    }
    let result
    try {
      result = addRule ? await addSiteRule(addRule) : await context(patterns)
    } catch (error) {
      result = { error: addRule ? error.message : true }
    }
    if (link === port) link.postMessage({ id, context: result })
  })
  link.postMessage({ op: "version", version: chrome.runtime.getManifest().version })
}
chrome.runtime.onInstalled.addListener(connect)
chrome.runtime.onStartup.addListener(connect)
chrome.runtime.onMessage.addListener((request, sender, reply) => {
  if (sender.url !== chrome.runtime.getURL("popup.html")) return
  if (request?.op === "openSite") {
    if (!compatible || !port || opening) {
      reply(false)
      return
    }
    const timeout = setTimeout(() => opening?.(false), 1800)
    opening = (ok) => {
      clearTimeout(timeout)
      opening = null
      reply(ok)
    }
    try {
      port.postMessage({ op: "openSite", pattern: request.pattern })
    } catch {
      opening(false)
    }
    return true
  }
  if (request !== "popup") return
  const done = (result) => {
    clearTimeout(timeout)
    waiting.delete(done)
    reply(result)
  }
  const timeout = setTimeout(() => done(null), 1800)
  waiting.add(done)
  try {
    connect()
    if (waiting.size === 1) port.postMessage({ op: "catalog" })
  } catch {
    done(null)
  }
  return true
})
