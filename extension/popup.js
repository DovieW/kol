import { writing, models, patternFor, match, matchDesktop } from "./rules.js"
import { load } from "./store.js"
const $ = (id) => document.getElementById(id)
function say(text, error = false) {
  $("result").textContent = text
  $("result").classList.toggle("error", error)
}
function busy(disabled) {
  for (const id of ["fields", "list", "source", "save", "remove", "discard", "local"])
    $(id).disabled = disabled
}
for (const item of models)
  $("model").add(new Option((item.provider === "groq" ? "Groq" : "OpenAI") + " · " + item.label, item.id))
let current = "",
  pageAddress = "",
  desktopPatterns = [],
  shared = false,
  data
// Keep drafts in this popup only, keyed by the saved address and store.
const drafts = new Map()
const fields = ["pattern", "enter", "model", "cleanup", "provider", "textModel", "tier", "effort", "prompt"]
let editing, baseline
function pageAction() {
  $("page").textContent = $("pattern").value === current ? "Use this page" : "Use entire site"
}
function values() {
  return Object.fromEntries(fields.map((id) => [id, $(id).value]))
}
function changed() {
  if (!baseline) return
  const draft = values()
  const dirty = fields.some((id) => draft[id] !== baseline[id])
  if (dirty) drafts.set(editing, draft)
  else drafts.delete(editing)
  $("discard").hidden = !dirty
  const item = $("list").selectedOptions[0]
  item.textContent = (item.value || "New rule") + (dirty ? " · draft" : "")
  $("pattern").removeAttribute("aria-invalid")
  pageAction()
  say("")
}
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
  $("modelRow").hidden = hide
  $("textModel").disabled = hide
  $("textModel").required = !hide
}
function edit() {
  const rule = data.rules[$("list").selectedIndex - 1] || {}
  $("pattern").value = rule.pattern || current
  $("page").hidden = !!rule.pattern || !pageAddress || pageAddress === current + "/"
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
  $("model").selectedIndex = 1 + models.findIndex((m) => m.id === rule.model && m.provider === rule.provider)
  display()
  editing = JSON.stringify([shared, rule.pattern || ""])
  baseline = values()
  const draft = drafts.get(editing)
  if (draft) {
    $("provider").value = draft.provider
    provider()
    $("textModel").value = draft.textModel
    choices()
    for (const id of fields) $(id).value = draft[id]
    display()
  }
  $("pattern").removeAttribute("aria-invalid")
  $("discard").hidden = !draft
  pageAction()
  say(draft ? "Unsaved edits restored." : "")
}
function showEffective() {
  if (pageAddress && matchDesktop(pageAddress, desktopPatterns).length) {
    $("effective").textContent = "Desktop overrides apply last. Edit them in Kol → Settings → Rules → Sites."
    return
  }
  const active = pageAddress ? match(pageAddress, data.rules) : {}
  $("effective").textContent = Object.keys(active).length
    ? [
        active.model || "App model",
        active.cleanup === undefined ? "App cleanup" : active.cleanup ? "Cleanup on" : "Cleanup off",
        active.autoEnter === undefined
          ? "App Enter setting"
          : active.autoEnter
            ? "Enter requested"
            : "Enter off",
      ].join(" · ")
    : "Using desktop defaults"
}
function render(pattern) {
  showEffective()
  $("saved").hidden = !data.rules.length
  $("list").replaceChildren(
    ...["", ...data.rules.map((r) => r.pattern)].map((key) => {
      const marker = drafts.has(JSON.stringify([shared, key])) ? " · draft" : ""
      return new Option((key || "New rule") + marker, key)
    }),
  )
  $("list").selectedIndex = 1 + data.rules.findIndex((r) => r.pattern === pattern)
  edit()
}
async function openStore(initial) {
  busy(true)
  say("")
  const next = $("source").value === "mods"
  try {
    const loaded = initial || await load(next)
    if (next !== shared) await chrome.storage.local.set({ shared: next })
    shared = next
    data = loaded
    $("local").hidden = true
    const active = data.rules
      .filter(({ pattern }) => pageAddress === pattern || pageAddress.startsWith(pattern + "/"))
      .sort((a, b) => b.pattern.length - a.pattern.length)[0]
    render(active?.pattern)
  } catch (error) {
    $("source").value = shared ? "mods" : "local"
    if (!data) $("effective").textContent = "Rules unavailable"
    say(error.message + (data ? " Storage not switched." : ""), true)
  } finally {
    busy(!data)
    $("source").disabled = false
    $("local").disabled = false
  }
}
async function save(remove) {
  const rules = data.rules.slice()
  const index = $("list").selectedIndex - 1
  const item = {}
  let invalid
  try {
    if (remove) rules.splice(index, 1)
    else {
      invalid = $("pattern")
      item.pattern = patternFor($("pattern").value)
      if (rules.some((r, i) => i !== index && r.pattern === item.pattern))
        throw Error("Edit the existing rule for this address.")
      invalid = $("enter")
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
      invalid = null
      rules[index < 0 ? rules.length : index] = item
      if (rules.length > 100) throw Error("Keep at most 100 rules.")
    }
    busy(true)
    data = await navigator.locks.request("kol-edit", () => load(shared, { rules, revision: data.revision }))
    drafts.delete(editing)
    render(item.pattern)
    say(remove ? "Rule removed." : "Saved for your next dictation.")
  } catch (error) {
    say(error.message, true)
    if (invalid) {
      if (invalid === $("pattern")) invalid.setAttribute("aria-invalid", "true")
      invalid.focus()
      invalid.scrollIntoView({ block: "center" })
    }
  } finally {
    busy(false)
  }
}
async function connect() {
  const button = $("connect")
  button.disabled = true
  button.textContent = "Checking…"
  const info = await chrome.runtime.sendMessage("popup").catch(() => null)
  const ready = info?.compatible === true
  $("desktop").hidden = !ready
  desktopPatterns = ready ? info.patterns || [] : []
  if (data) showEffective()
  if (info?.theme) window.syncKolTheme(info.theme)
  if (info?.writing?.length && !drafts.size) {
    writing.splice(0, writing.length, ...info.writing)
    if (data) edit()
  }
  $("bridge").hidden = ready
  $("bridge").textContent = ready ? "" : info?.compatible === false
    ? "Versions differ. Get the latest extension in Kol → Settings → Rules → Sites."
    : "In Kol, open Settings → Rules → Sites and choose Connect browser. You can still edit rules here."
  button.classList.toggle("ready", ready)
  button.textContent = ready ? "Connected" : "Check again"
  button.disabled = false
}
$("connect").onclick = connect
$("openSite").onclick = async () => {
  if (drafts.size && (drafts.size > 1 || !drafts.has(editing) ||
      fields.some(id => id !== "pattern" && $(id).value !== baseline[id]))) {
    say("Save or discard your edits before opening Kol.", true)
    return
  }
  const button = $("openSite")
  button.disabled = true
  try {
    const pattern = patternFor($("pattern").value)
    const opened = await chrome.runtime.sendMessage({ op: "openSite", pattern }).catch(() => false)
    if (!opened) say("Start Kol and enable Rules in Settings → Features, then try again.", true)
    else say("Opened site settings in Kol.")
  } catch (error) {
    $("pattern").setAttribute("aria-invalid", "true")
    say(error.message, true)
  } finally {
    button.disabled = false
  }
}
$("source").onchange = () => openStore()
$("local").onclick = () => {
  $("source").value = "local"
  openStore()
}
$("page").onclick = () => {
  $("pattern").value = $("pattern").value === current ? pageAddress : current
  changed()
}
$("list").onchange = edit
$("form").oninput = changed
$("form").onchange = changed
$("discard").onclick = () => {
  drafts.delete(editing)
  render($("list").value)
  say("Edits discarded.")
}
$("cleanup").onchange = display
$("provider").onchange = provider
$("textModel").onchange = choices
$("form").onsubmit = (event) => {
  event.preventDefault()
  save(false)
}
$("remove").onclick = () => {
  $("removalSite").textContent = $("list").value
  $("confirmation").returnValue = "cancel"
  $("confirmation").showModal()
}
$("confirmation").onclose = () => {
  if ($("confirmation").returnValue === "remove") save(true)
}
// The tab and local editor never wait on the native host or another
// extension. Probe the storage adapter before exposing any location controls.
connect()
const adapter = Promise.race([
  load(true).catch(() => null),
  new Promise(resolve => setTimeout(() => resolve(null), 650)),
])
const [[tab], saved] = await Promise.all([
  chrome.tabs.query({ active: true, currentWindow: true }),
  chrome.storage.local.get("shared"),
])
if (/^https?:\/\//.test(tab?.url)) {
  const page = new URL(tab.url)
  current = page.origin
  pageAddress = page.origin + page.pathname
}
shared = !!saved.shared
$("source").value = shared ? "mods" : "local"
if (!shared) await openStore()
const available = await adapter
if (available) {
  $("storage").hidden = false
  if (shared) await openStore(available)
} else if (shared) {
  // Never discard the previous location or apply a different rule silently.
  $("local").hidden = false
  say("The selected storage is unavailable.", true)
}
