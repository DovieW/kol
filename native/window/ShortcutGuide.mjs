// Keep the 3.x toggle as both actions until the first shortcut edit.
export function bindings(config) {
    if (Object.keys(config.shortcutBindings || {}).length) return config.shortcutBindings
    const result={}
    for (const key of ["start","stop","send","quick","hold","pasteLast","cancel","open"]) {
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
        return hold ? {key:hold,label:"Hold "+hold,text:"Hold "+hold+" to dictate. Release it to finish."}
                    : {key:"",label:"No start shortcut",text:""}
    }

    const stop=active("stop"), send=active("send")
    // Prefer the same physical key across states. Make Enter explicit
    // whenever pressing that key again would send the message.
    const end=stop.includes(key) || send.includes(key) ? key : stop[0] || send[0]
    const mode=delivery(config)
    const result=mode==="history" ? "save to history" : mode==="copy" ? "copy to the clipboard" :
                 send.includes(end) ? "paste and send Enter" : "paste into the active app"
    const begin="Press "+key+(start?" to start. ":" to record without an overlay. ")
    const finish=end ? "Press "+(end===key?"it again":end)+" to "+result+"." : "Choose Stop in Kol to finish."
    return {key,quick:!start,label:start?key:"Quick transcribe · "+key,text:begin+finish}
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
