pragma Singleton
import QtQuick

QtObject {
    property var writing: []
    property bool dark: false
    readonly property color canvas: dark ? "#151519" : "#f6f6fa"
    readonly property color paper: dark ? "#1e1e24" : "#ffffff"
    readonly property color ink: dark ? "#f1f0fa" : "#1c1b29"
    readonly property color muted: dark ? "#a6a5b6" : "#656477"
    readonly property color line: dark ? "#34333d" : "#e3e2eb"
    readonly property color hover: dark ? "#292931" : "#f0f0f6"
    readonly property color shade: dark ? "#333044" : "#f0edff"
    readonly property color accent: dark ? "#bcb0ff" : "#5943c6"
    readonly property color solid: dark ? "#7057db" : "#6449d6"
    readonly property color red: dark ? "#ff9d9f" : "#af354c"
    readonly property color green: dark ? "#7cdebc" : "#18735b"
    readonly property color warn: dark ? "#ffc789" : "#90521c"
    function provider(id) {
        return ({openai:"OpenAI",groq:"Groq",fireworks:"Fireworks",microsoft:"Microsoft","youtube-transcript":"YouTube"})[id] || id
    }
    function duration(seconds) {
        const s = Math.max(0, Math.round(seconds || 0))
        const pad = n => String(n).padStart(2, "0")
        return (s >= 3600 ? Math.floor(s / 3600) + ":" + pad(Math.floor(s / 60) % 60) : Math.floor(s / 60)) + ":" + pad(s % 60)
    }
    function date(t) { return Qt.formatDateTime(new Date(t), "MMM d, h:mm AP") }
}
