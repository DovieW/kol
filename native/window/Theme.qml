pragma Singleton
import QtQuick

QtObject {
    readonly property bool nativeIcons: Qt.resolvedUrl("Theme.qml").toString().startsWith("qrc:")
    property bool modsInstalled: false
    property var writing: []
    property bool dark: false
    readonly property color canvas: dark ? "#0d1117" : "#f6f6fa"
    readonly property color paper: dark ? "#161b22" : "#ffffff"
    readonly property color ink: dark ? "#e6edf3" : "#1c1b29"
    readonly property color muted: dark ? "#8b949e" : "#656477"
    readonly property color line: dark ? "#30363d" : "#e3e2eb"
    readonly property color hover: dark ? "#21262d" : "#f0f0f6"
    property color baseAccent: "#48bc78"
    function mix(c, target, amount) {
        return Qt.rgba(c.r*(1-amount)+target*amount, c.g*(1-amount)+target*amount, c.b*(1-amount)+target*amount, 1)
    }
    function readable(c, onDark) {
        function linear(x) { return x <= .04045 ? x/12.92 : Math.pow((x+.055)/1.055, 2.4) }
        for (let i=0; i<24; ++i) {
            const lum = .2126*linear(c.r) + .7152*linear(c.g) + .0722*linear(c.b)
            if (onDark ? lum >= .36 : lum <= .15) break
            c = mix(c, onDark ? 1 : 0, .06)
        }
        return c
    }
    readonly property bool blue: baseAccent.toString() === "#58a6ff"
    readonly property color accent: blue ? (dark ? "#58a6ff" : "#0969da") : readable(baseAccent, dark)
    readonly property color solid: blue ? (dark ? "#1f6feb" : "#0969da") : readable(baseAccent, false)
    readonly property color shade: blue ? (dark ? "#162d46" : "#ddf4ff") : Qt.tint(paper, Qt.rgba(accent.r,accent.g,accent.b,.12))
    readonly property color red: dark ? "#ff7b72" : "#af354c"
    readonly property color green: dark ? "#3fb950" : "#18735b"
    readonly property color warn: dark ? "#ffc789" : "#90521c"
    property var custom: []
    property var accounts: ({})
    readonly property var screenModes: ["off","window","display","areaDuring","areaAfter"]
    readonly property var screenLabels: ["Off","Active window","Full display","Select while recording","Select after recording"]
    property var sources: ({})
    function discover(data) {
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
