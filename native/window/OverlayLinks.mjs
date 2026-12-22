// A row corresponds to one visible control. Shared fields inherit from Recording
// until unlinked. Pairs have distinct storage names and keep both values.
function field(key,label,extra={}) {
    return Object.assign({key,label,keys:[key]},extra)
}

function pair(key,other,flag,label) {
    return field(key,label,{other,flag,keys:[key,other,flag]})
}

export const groups=[
    {title:"Layout",items:[
        field("overlay","Position"),
        field("pillShape","Shape"),
        field("scale","Overlay size / width"),
        field("overlayHeight","Height & proportions")
    ]},
    {title:"Animation",items:[
        pair("style","loadingStyle","linkOverlayStyle","Style"),
        pair("recordingColor","loadingColor","linkOverlayColor","Animation color"),
        pair("recordingLoop","loadingReactive","linkOverlayMotion","Motion source"),
        field("overlaySpeed","Animation speed"),
        field("visualSmoothness","Smoothness"),
        field("visualSensitivity","Visual sensitivity"),
        pair("meter","loadingMeter","linkOverlayMeter","Show animation")
    ]},
    {title:"Time & text",items:[
        pair("timer","loadingTimer","linkOverlayTimer","Show time"),
        field("timerDelaySeconds","Timer delay",{reason:"Only the recording clock counts up."}),
        pair("recordingDot","loadingSpinner","linkOverlayIndicator","Dot / spinner"),
        field("preview","Show dictated words"),
        field("statusWords","Show status words"),
        field("statusStages","Visible stages")
    ]},
    {title:"Appearance",items:[
        field("overlayBackground","Background"),
        field("overlayOpacity","Background opacity"),
        field("overlayForeground","Status text color"),
        field("overlayBorder","Border color"),
        field("borderWidth","Border width"),
        field("borderOpacity","Border opacity"),
        field("overlayShadow","Shadow")
    ]},
    {title:"Controls & motion",items:[
        field("hoverControls","Controls on hover"),
        field("reduceMotion","Reduced motion",{keys:["reduceMotion","followSystemMotion"]})
    ]}
]

export const choices=groups.reduce((list,g)=>list.concat(g.items.filter(f=>!f.reason)),[])

export function selection(base) {
    const selected={}
    for (const f of choices)
        selected[f.key]=f.flag ? !!base[f.flag] : !f.keys.some(k=>base.loadingOverrides[k]!==undefined)
    return selected
}

// A microphone-driven recording maps to simulated levels while loading.
// The persisted switches describe opposite ends of that choice.
function counterpart(f,value) {
    return f.key==="recordingLoop" ? !value : value
}

export function mirror(base,patch) {
    for (const f of choices) {
        if (!f.flag || !base[f.flag]) continue
        if (patch[f.key]!==undefined) patch[f.other]=counterpart(f,patch[f.key])
        else if (patch[f.other]!==undefined) patch[f.key]=counterpart(f,patch[f.other])
    }
}

export function changes(base,before,after,keepRecording) {
    const patch={}
    for (const f of choices) {
        const link=after[f.key]
        if (link===before[f.key]) continue
        if (f.flag) {
            patch[f.flag]=link
            if (link) {
                patch[f.key]=keepRecording ? base[f.key] : counterpart(f,base[f.other])
                patch[f.other]=counterpart(f,patch[f.key])
            }
            continue
        }
        if (!patch.loadingOverrides) patch.loadingOverrides=Object.assign({},base.loadingOverrides)
        for (const k of f.keys) {
            if (link) {
                if (!keepRecording && base.loadingOverrides[k]!==undefined) patch[k]=base.loadingOverrides[k]
                delete patch.loadingOverrides[k]
            } else patch.loadingOverrides[k]=base[k]
        }
    }
    return patch
}

export function valueName(panel,f,recording,fromRecording) {
    const config=fromRecording ? panel.base : panel.loading
    const raw=config[!fromRecording && f.other ? f.other : f.key]
    const value=fromRecording===recording ? raw : counterpart(f,raw)
    switch (f.key) {
    case "overlay": return panel.positionNames[panel.positions.indexOf(value)]
    case "pillShape": return panel.shapeNames[panel.shapes.indexOf(value)]
    case "style": return panel.names[panel.styles.indexOf(value)]
    case "overlayHeight": return value ? value+"%" : "Proportional"
    case "recordingColor":
    case "overlayBackground":
    case "overlayForeground":
    case "overlayBorder": return panel.colorName(f.key,value)
    case "recordingLoop":
        return recording ? (value?"Loop":"Microphone") : (value?"Simulated levels":"Loop")
    case "timer": return value ? (recording?"Elapsed time":"Final length") : "Off"
    case "timerDelaySeconds": return recording ? (value ? value+" s" : "Immediate") : "Final length only"
    case "recordingDot": return value ? (recording?"Dot":"Spinner") : "Off"
    case "statusStages": return value.map(id=>panel.statusNames[panel.statusIds.indexOf(id)]).join(", ") || "None"
    case "reduceMotion": return config.followSystemMotion ? "Follow system" : value ? "Reduced" : "Always animate"
    case "borderWidth": return value+" px"
    default: return typeof value==="number" ? value+"%" : value ? "On" : "Off"
    }
}
