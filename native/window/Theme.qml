pragma Singleton
import QtQuick

QtObject {
    property var writing: []
    property bool dark: false
    readonly property color canvas: dark ? "#0d1117" : "#f6f6fa"
    readonly property color paper: dark ? "#161b22" : "#ffffff"
    readonly property color ink: dark ? "#e6edf3" : "#1c1b29"
    readonly property color muted: dark ? "#8b949e" : "#656477"
    readonly property color line: dark ? "#30363d" : "#e3e2eb"
    readonly property color hover: dark ? "#21262d" : "#f0f0f6"
    readonly property color shade: dark ? "#162d46" : "#ddf4ff"
    readonly property color accent: dark ? "#58a6ff" : "#0969da"
    readonly property color solid: dark ? "#1f6feb" : "#0969da"
    readonly property color red: dark ? "#ff7b72" : "#af354c"
    readonly property color green: dark ? "#3fb950" : "#18735b"
    readonly property color warn: dark ? "#ffc789" : "#90521c"
    property var custom: []
    property var accounts: ({})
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
    function provider(id) {
        if(id && id.startsWith("mods:")) return accountName(accounts,id) || "Unavailable · reselect in Mods"
        if (id && id.startsWith("custom-")) return custom.find(c=>c.id===id)?.name || "Compatible service"
        return ({openai:"OpenAI",groq:"Groq",fireworks:"Fireworks",microsoft:"Microsoft","youtube-transcript":"YouTube"})[id] || id
    }
    function duration(seconds) {
        const s = Math.max(0, Math.round(seconds || 0))
        const pad = n => String(n).padStart(2, "0")
        return (s >= 3600 ? Math.floor(s / 3600) + ":" + pad(Math.floor(s / 60) % 60) : Math.floor(s / 60)) + ":" + pad(s % 60)
    }
    function date(t) { return Qt.formatDateTime(new Date(t), "MMM d, h:mm AP") }
}
