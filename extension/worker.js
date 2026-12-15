import { match } from "./rules.js"
import { load } from "./store.js"

let catalogReply
let port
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
async function context() {
  const before = epoch
  const tab = await current()
  if (!tab) return {}
  if (active !== tab.id) active = tab.id
  const { shared = false } = await chrome.storage.local.get("shared")
  const data = await load(shared)
  const rule = match(tab.url, data.rules)
  const after = await current()
  if (!after || after.id !== tab.id || after.url !== tab.url || epoch !== before) return { error: true }
  return { token: [epoch, tab.id, shared, data.revision].join(":"), rule }
}
function connect() {
  if (port) return
  const link = chrome.runtime.connectNative("app.kol.rules")
  port = link
  link.postMessage({ op: "version", version: chrome.runtime.getManifest().version })
  link.onDisconnect.addListener(() => {
    void chrome.runtime.lastError
    port = null
    changed()
  })
  link.onMessage.addListener(async ({ id, writing, compatible }) => {
    if (typeof compatible === "boolean") {
      await chrome.action.setBadgeText({ text: compatible ? "" : "!" })
      await chrome.action.setTitle({ title: compatible ? "Kol" : "Update Kol extension in App rules" })
      return
    }
    if (writing) {
      catalogReply?.(writing)
      catalogReply = null
      return
    }
    let result
    try {
      result = await context()
    } catch {
      result = { error: true }
    }
    if (link === port) link.postMessage({ id, context: result })
  })
}
chrome.runtime.onInstalled.addListener(connect)
chrome.runtime.onStartup.addListener(connect)
chrome.runtime.onMessage.addListener((request, sender, reply) => {
  if (sender.url !== chrome.runtime.getURL("popup.html")) return
  if (request === "catalog") {
    connect()
    catalogReply = reply
    port.postMessage({ op: "catalog" })
    setTimeout(() => {
      if (catalogReply === reply) {
        catalogReply = null
        reply(null)
      }
    }, 600)
    return true
  }
  if (request !== "status") return
  connect()
  setTimeout(() => reply(Boolean(port)), 150)
  return true
})
