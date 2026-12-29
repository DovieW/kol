pragma Singleton
import QtQuick

QtObject {
    readonly property bool nativeIcons: Qt.resolvedUrl("Theme.qml").toString().startsWith("qrc:")
    property bool modsInstalled: false
    property var writing: []
    property bool dark: false
    property bool animate: true
    property color baseAccent: "#48bc78"
    readonly property bool linked: sources.colorsLinked !== false
    readonly property var accentStops: (sources.accentColor || baseAccent.toString()).split(",")
    readonly property var foregroundStops: !linked && sources.foregroundColor ? sources.foregroundColor.split(",") : []
    readonly property var backgroundStops: !linked && sources.backgroundColor ? sources.backgroundColor.split(",") : []
    function mix(c, target, amount) {
        return Qt.rgba(c.r*(1-amount)+target*amount,c.g*(1-amount)+target*amount,c.b*(1-amount)+target*amount,1)
    }
    function tone(color, tint, amount) {
        return Qt.tint(color,Qt.rgba(tint.r,tint.g,tint.b,amount))
    }
    function luminance(c) {
        function linear(x) { return x <= .04045 ? x/12.92 : Math.pow((x+.055)/1.055, 2.4) }
        return .2126*linear(c.r)+.7152*linear(c.g)+.0722*linear(c.b)
    }
    function readable(c, onDark, low=.36, high=.15) {
        for (let i=0; i<48; ++i) {
            if (onDark ? luminance(c)>=low : luminance(c)<=high) break
            c=mix(c,onDark?1:0,.065)
        }
        return c
    }
    function backgroundTone(i) {
        if (backgroundStops.length)
            return readable(Qt.color(backgroundStops[Math.min(i,backgroundStops.length-1)]),!dark,.68,.075)
        const toneColor=Qt.color(accentStops[Math.min(i,accentStops.length-1)])
        return tone(dark?"#0d1117":"#f6f6fa",toneColor,linked?(i===0?.033:.068):0)
    }
    readonly property color canvas: backgroundTone(0)
    readonly property color canvasMid: backgroundTone(1)
    readonly property color canvasEnd: backgroundTone(2)
    readonly property color paper: backgroundStops.length ? mix(canvas,1,dark?.048:.55) :
        tone(dark?"#161b22":"#ffffff",baseAccent,linked?(dark?.034:.017):0)
    readonly property color line: mix(paper,dark?1:0,dark?.124:.115)
    readonly property color buttonFill: mix(paper,dark?1:0,.055)
    readonly property color hover: mix(paper,dark?1:0,.10)
    function foregroundTone(i) {
        const value=foregroundStops.length ? Qt.color(foregroundStops[Math.min(i,foregroundStops.length-1)]) :
            tone(dark?"#e6edf3":"#1c1b29",baseAccent,linked?.066:0)
        return legible(value)
    }
    function legible(c) {
        const lum=luminance(paper)
        return readable(c,dark,Math.max(.36,4.55*(lum+.05)-.05),Math.min(.15,(lum+.05)/4.55-.05))
    }
    readonly property color ink: foregroundTone(0)
    readonly property color heading: foregroundTone(1)
    readonly property color muted: legible(tone(paper,foregroundStops.length>2?foregroundTone(2):ink,.62))
    readonly property color accent: legible(baseAccent)
    readonly property color solid: readable(baseAccent,false)
    readonly property color solidMid: readable(Qt.color(accentStops[Math.min(1,accentStops.length-1)]),false)
    readonly property color solidEnd: readable(Qt.color(accentStops[accentStops.length-1]),false)
    readonly property color shade: tone(paper,accent,.12)
    readonly property color red: legible(Qt.color(dark?"#ff7b72":"#af354c"))
    readonly property color green: legible(Qt.color(dark?"#3fb950":"#18735b"))
    readonly property color warn: legible(Qt.color(dark?"#ffc789":"#90521c"))
    property var custom: []
    property var accounts: ({})
    readonly property var screenModes: ["off","window","display","areaDuring","areaAfter"]
    readonly property var screenLabels: ["Off","Active window","Full display","Select while recording","Select after recording"]
    property var sources: ({})
    function discover(data) {
        if (sources.featureMods === false) return
        const rows={}
        for (const [id,row] of Object.entries(data.providers || {})) {
            if(!row.granted || !row.configured || row.base) continue
            const key=id.startsWith("custom-") ? "mods:"+row.kind+":"+id : id
            rows[key]=row
        }
        accounts=rows
    }
    function managed(id) { return id.startsWith("mods:") || sources[id+"Source"]==="mods" }
    function options(id,task) { return accounts[id]?.models?.[task] || [] }
    function forTask(task) {
        return ["openai","groq"].concat(Object.keys(accounts).filter(id=>id.startsWith("mods:")))
            .filter(id=>!managed(id) || options(id,task).length>0)
    }
    readonly property var rewrites: forTask("text").concat(custom.filter(c=>c.text).map(c=>c.id))
    function customModels(provider, task) {
        const row = custom.find(item=>item.id===provider)
        if (!row || !row[task]) return []
        return row[task + "Models"] || [{id:row[task],label:row[task]}]
    }
    function speechCatalog() {
        const models = []
        for (const provider of custom) {
            for (const item of customModels(provider.id, "speech"))
                models.push({provider:provider.id, id:item.id, label:item.label || item.id, prompt:false, live:false})
        }
        return models
    }
    function firstModel(id) {
        if(id && managed(id)) return options(id,"text")[0] || ""
        return id==="openai" ? "gpt-6-luna" : id==="groq" ? "llama-3.3-70b-versatile" : custom.find(c=>c.id===id)?.text || ""
    }
    function accountName(rows,id) {
        const name=rows[id]?.name
        if(!name) return ""
        return Object.keys(rows).some(other=>other!==id && rows[other].name===name)
            ? id.slice(-6)+" · "+name : name
    }
    function providerIcon(id) {
        if (!id) return ""
        const key = id.startsWith("mods:") ? id.split(":")[1] : id==="youtube-transcript" ? "youtube" : id
        return ["openai","groq","microsoft","fireworks","youtube","assemblyai","elevenlabs","deepgram",
                "azure","anthropic","mistral","gemini"].includes(key) ? "brand-"+key : "server"
    }
    function provider(id) {
        if(id && id.startsWith("mods:")) return accountName(accounts,id) || "Shared account unavailable"
        if (id && id.startsWith("custom-")) return custom.find(c=>c.id===id)?.name || "Compatible service"
        return ({openai:"OpenAI",groq:"Groq",fireworks:"Fireworks",microsoft:"Microsoft",assemblyai:"AssemblyAI",deepgram:"Deepgram",elevenlabs:"ElevenLabs","youtube-transcript":"YouTube"})[id] || id
    }
    function duration(seconds) {
        const s = Math.max(0, Math.round(seconds || 0))
        const pad = n => String(n).padStart(2, "0")
        return (s >= 3600 ? Math.floor(s / 3600) + ":" + pad(Math.floor(s / 60) % 60) : Math.floor(s / 60)) + ":" + pad(s % 60)
    }
    function date(t) { return Qt.formatDateTime(new Date(t), "MMM d, h:mm AP") }
}
