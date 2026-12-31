// Keep the 3.x toggle as both actions until the first shortcut edit.
export function bindings(config) {
    if (Object.keys(config.shortcutBindings || {}).length) return config.shortcutBindings
    const result={}
    for (const key of ["start","stop","send","ruleStop","quick","hold","pasteLast","cancel","open"]) {
        const combo=config[key==="start" || key==="stop" ? "toggle" : key]
        result[key]=combo ? [combo] : []
    }
    return result
}

export function delivery(config, choice=config.delivery) {
    if (choice==="paste") return "paste"
    if (!config.paste || choice==="history") return "history"
    return config.plasmaPaste==="copy" || choice==="copy" ? "copy" : "paste"
}

export function ruleDelivery(config, profileId) {
    const rows=config.profiles || []
    let id=profileId
    for (let depth=0; id && depth<rows.length; ++depth) {
        const row=rows.find(item=>item.id===id)
        if (row?.values?.delivery) return delivery(config,row.values.delivery)
        id=row?.parent
    }
    return delivery(config)
}

// Persist Qt portable strings but show the local physical key names.
export function keyLabel(combo, bridge) {
    return combo && bridge?.shortcutText ? bridge.shortcutText(combo) || combo : combo
}

// The desktop can remap or decline a request. Before onboarding, Kol
// deliberately hasn't registered anything yet, so show the planned keys.
export function guide(config,keys,bridge) {
    const map=bindings(config)
    const actual=new Map()
    for (const [id,combo] of Object.entries(keys.requested || {}))
        if (keys.assigned?.[id]) actual.set(combo,keys.assigned[id])
    // A plain Escape binding is registered only during recording.
    if (keys.backend!=="Wayland portal") actual.set("Esc",keyLabel("Esc",bridge))
    const durations=new Map()
    for (const [combo,ms] of Object.entries(config.shortcutHoldMs || {}))
        if (ms) durations.set(config.onboarded ? actual.get(combo) : keyLabel(combo,bridge),ms)
    function press(key,again=false) {
        const name=again?"it again":key
        return durations.has(key) ? "Hold "+name+" for "+durations.get(key)+" ms" : "Press "+name
    }
    function active(action) {
        const combos=map[action] || []
        return config.onboarded ? combos.map(combo=>actual.get(combo)).filter(Boolean) :
            combos.map(combo=>keyLabel(combo,bridge))
    }
    const start=active("start")[0]
    const quick=active("quick")[0]
    const key=start || quick
    if (!key) {
        const hold=active("hold")[0]
        const label=durations.has(hold) ? press(hold) : "Hold "+hold
        return hold ? {key:hold,label,text:label+" to dictate. Release it to finish."}
                    : {key:"",label:"No start shortcut",text:""}
    }

    const stop=active("stop"), send=active("send"), rules=active("ruleStop"), reverse=active("reverseRule")
    // Prefer the same physical key across states. Make Enter explicit
    // whenever pressing that key again would send the message.
    const end=stop.includes(key) || send.includes(key) || rules.includes(key) || reverse.includes(key) ? key : stop[0] || send[0] || rules[0] || reverse[0]
    const mode=delivery(config)
    const result=mode==="history" ? "save to history" : mode==="copy" ? "copy to the clipboard" :
                 reverse.includes(end) ? "reverse the Enter rule once" :
                 rules.includes(end) ? "stop using rules" : send.includes(end) ? "paste and send Enter" : "paste into the active app"
    const begin=press(key)+(start?" to start. ":" to record without an overlay. ")
    const finish=end ? press(end,end===key)+" to "+result+"." : "Choose Stop in Kol to finish."
    const label=durations.has(key) ? press(key) : key
    return {key,quick:!start,label:start?label:"Quick transcribe · "+label,text:begin+finish}
}

export function checkMacPaste(app) {
    app.call("paste.status", {}, state => {
        app.input = state
        if (state.ready) {
            app.flash("Automatic paste is available")
            return
        }
        app.ask("Open Accessibility", "macOS hasn’t enabled automatic paste for this copy of Kol. In System Settings → Privacy & Security → Accessibility, enable Kol. If it’s already on after an update, remove the old entry with − and add Kol from Applications with +.",
                () => app.call("paste.grant"))
    })
}

// The desktop stores action lists to preserve the order of alternate keys.
// The editor groups them by key, with one action per state.
export const idle = ["start","quick","hold","pasteLast"]
export const recording = ["stop","send","ruleStop","reverseRule","toggleEnter","cancel"]
export function rows(map, order=[]) {
    const result=new Map()
    for (const key of [...idle,...recording,"open"]) {
        for (const combo of map[key] || []) {
            if (!result.has(combo)) result.set(combo,{combo,idle:"",recording:""})
            const row=result.get(combo)
            if (key==="open") row.idle=row.recording="open"
            else row[idle.includes(key)?"idle":"recording"]=key
        }
    }
    const sorted=[]
    for (const combo of order) {
        if (result.has(combo)) sorted.push(result.get(combo))
        result.delete(combo)
    }
    return sorted.concat(Array.from(result.values()))
}

// Replace a row atomically so a changed key never loses its second action.
export function replaceRow(map,oldKey,combo,before,after) {
    const next={}
    for (const key of [...idle,...recording,"open"]) {
        const list=map[key] || []
        const index=list.indexOf(oldKey)
        const keep=combo && (key===before || key===after)
        const keys=list.filter(value=>value!==oldKey && (value!==combo || keep))
        if (keep && !keys.includes(combo)) keys.splice(index<0 ? keys.length : index,0,combo)
        next[key]=keys
    }
    return next
}
