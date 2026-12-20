import { writing, models, patternFor, match } from "./rules.js"
import { load } from "./store.js"
const $ = (id) => document.getElementById(id)
const say = (text) => ($("result").textContent = text)
for (const item of models)
  $("model").add(
    new Option((item.provider === "groq" ? "Groq" : "OpenAI") + " · " + item.label, item.id),
  )
let current = "", pageAddress = "",
  shared = false,
  data
function choices() {
  const selected = writing.find((m) => m.id === $("textModel").value)
  $("options").hidden = !selected
  $("tier").replaceChildren(
    ...(selected?.tiers || []).map((v) => new Option(v === "default" ? "Standard" : v, v)),
  )
  $("effort").replaceChildren(...["auto", ...(selected?.efforts || [])].map((v) => new Option(v, v)))
}
function provider() {
  const items =
    $("provider").value === "openai"
      ? writing
      : $("provider").value === "groq"
        ? [{ id: "llama-3.3-70b-versatile" }, { id: "openai/gpt-oss-20b" }]
        : []
  $("textModel").replaceChildren(...items.map((m) => new Option(m.label || m.id, m.id)))
  choices()
  display()
}
function display() {
  const on = $("cleanup").selectedIndex === 2
  $("rewrite").hidden = !on
  const hide = !on || !$("provider").value
  $("modelLabel").hidden = $("textModel").hidden = hide
  $("textModel").disabled = hide
  $("textModel").required = !hide
}
function edit() {
  const rule = data.rules[$("list").selectedIndex - 1] || {}
  $("pattern").value = rule.pattern || current
  $("remove").hidden = !rule.pattern
  $("enter").selectedIndex = rule.autoEnter === undefined ? 0 : rule.autoEnter ? 2 : 1
  $("cleanup").selectedIndex = rule.cleanup === undefined ? 0 : rule.cleanup ? 2 : 1
  $("provider").value = rule.cleanupProvider || ""
  provider()
  $("textModel").value = rule.cleanupModel || ""
  choices()
  $("tier").value = rule.serviceTier || "default"
  $("effort").value = rule.effort || "auto"
  $("prompt").value = rule.cleanupPrompt || ""
  $("model").selectedIndex =
    1 + models.findIndex((m) => m.id === rule.model && m.provider === rule.provider)
  display()
}
function showEffective() {
  const active = pageAddress ? match(pageAddress, data.rules) : {}
  $("effective").textContent = Object.keys(active).length
    ? [active.model || "App model", active.cleanup === undefined ? "App cleanup" : active.cleanup ? "Cleanup on" : "Cleanup off",
       active.autoEnter === undefined ? "App Enter setting" : active.autoEnter ? "Enter requested" : "Enter off"].join(" · ")
    : "Using desktop defaults"
}
function render(pattern) {
  showEffective()
  $("list").replaceChildren(new Option("New rule"), ...data.rules.map((r) => new Option(r.pattern)))
  $("list").selectedIndex = 1 + data.rules.findIndex((r) => r.pattern === pattern)
  edit()
}
async function openStore() {
  $("fields").disabled = $("list").disabled = $("source").disabled = true
  say("")
  shared = $("source").value === "mods"
  try {
    data = await load(shared)
    await chrome.storage.local.set({ shared })
    render(current)
    $("fields").disabled = $("list").disabled = false
  } catch (error) {
    $("effective").textContent = "Rules unavailable"
    say(error.message + " Storage not switched.")
  } finally {
    $("source").disabled = false
  }
}
async function save(remove) {
  const rules = data.rules.slice()
  const index = $("list").selectedIndex - 1
  const item = {}
  try {
    if (remove) rules.splice(index, 1)
    else {
      item.pattern = patternFor($("pattern").value)
      if (rules.some((r, i) => i !== index && r.pattern === item.pattern))
        throw Error("Edit the existing rule for this address.")
      if ($("enter").selectedIndex) item.autoEnter = $("enter").selectedIndex === 2
      const model = models[$("model").selectedIndex - 1]
      if (model) Object.assign(item, { provider: model.provider, model: model.id })
      if ($("cleanup").selectedIndex) item.cleanup = $("cleanup").selectedIndex === 2
      if (item.cleanup) {
        if ($("provider").value)
          Object.assign(item, {
            cleanupProvider: $("provider").value,
            cleanupModel: $("textModel").value,
            serviceTier: $("tier").value || "default",
            effort: $("effort").value || "auto",
          })
        if ($("prompt").value.trim()) item.cleanupPrompt = $("prompt").value.trim()
      }
      if (Object.keys(item).length === 1) throw Error("Choose at least one override.")
      rules[index < 0 ? rules.length : index] = item
      if (rules.length > 100) throw Error("Keep at most 100 rules.")
    }
    $("fields").disabled = $("list").disabled = $("source").disabled = true
    data = await navigator.locks.request("kol-edit", () =>
      load(shared, { rules, revision: data.revision }),
    )
    render(item.pattern)
    say(remove ? "Rule removed." : "Saved for your next dictation.")
  } catch (error) {
    say(error.message)
  } finally {
    $("fields").disabled = $("list").disabled = $("source").disabled = false
  }
}
async function connect() {
  const ready = await chrome.runtime.sendMessage("status").catch(() => false)
  $("bridge").textContent = ready
    ? "Connected to Kol’s local helper."
    : "Kol → Settings → App rules → Connect Chrome / Chromium, then reconnect."
  $("connect").textContent = ready ? "Check" : "Reconnect"
}
$("connect").onclick = connect
$("source").onchange = openStore
$("list").onchange = () => {
  say("")
  edit()
}
$("cleanup").onchange = display
$("provider").onchange = provider
$("textModel").onchange = choices
$("form").onsubmit = (event) => {
  event.preventDefault()
  save(false)
}
$("remove").onclick = () => save(true)
connect()
const [tab] = await chrome.tabs.query({ active: true, currentWindow: true })
if (/^https?:\/\//.test(tab?.url)) {
  const page = new URL(tab.url)
  current = page.origin
  pageAddress = page.origin + page.pathname
}
$("source").value = (await chrome.storage.local.get("shared")).shared ? "mods" : "local"
const fresh = await chrome.runtime.sendMessage("catalog").catch(() => null)
if (Array.isArray(fresh) && fresh.length) writing.splice(0, writing.length, ...fresh)
await openStore()
