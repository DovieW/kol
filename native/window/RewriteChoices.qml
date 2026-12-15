import QtQuick
import QtQuick.Layouts
ColumnLayout {
    id: root
    Layout.fillWidth: true
    property string provider: "openai"
    property string selected: "gpt-6-luna"
    property string tier: "default"
    property string effort:"auto"
    signal picked(string name, string speed,string level)
    readonly property var info: Theme.writing.find(m=>m.id===selected)
    property bool useNative: false
    property var allowed: useNative && Theme.managed(provider) ? Theme.options(provider,"text") : null
    property bool openai: provider==="openai" || provider.startsWith("mods:openai:")
    readonly property var ids: allowed !== null ? allowed : provider.startsWith("custom-") ? [Theme.firstModel(provider)] : provider === "groq" ? ["llama-3.3-70b-versatile","openai/gpt-oss-20b"] : Theme.writing.map(m=>m.id)
    readonly property var speeds: info?.tiers || []
    Setting {
        label: "Rewrite model"
        Choice {
            model: root.allowed !== null ? root.ids.map(id=>Theme.writing.find(m=>m.id===id)?.label || id) : root.provider.startsWith("custom-") ? root.ids : root.provider==="groq" ? ["Llama 3.3 70B","GPT OSS 20B"] : Theme.writing.map(m=>m.label)
            currentIndex: root.ids.indexOf(root.selected)
            onActivated: i => root.picked(root.ids[i],"default","auto")
        }
    }
    Setting {
        visible:root.openai && !!root.info
        label:"Reasoning"
        help: "Auto uses the first supported level: " + (root.info?.efforts[0] || "—") + "."
        Choice {
            model:["Auto"].concat((root.info?.efforts || []).map(e=>e==="xhigh"?"Extra high":e[0].toUpperCase()+e.slice(1)))
            currentIndex:root.effort==="auto"?0:(root.info?.efforts || []).indexOf(root.effort)+1
            onActivated:i=>root.picked(root.selected,root.tier,i?root.info.efforts[i-1]:"auto")
        }
    }
    Setting {
        visible:root.openai && !!root.info
        label: "Service tier"
        help: "Fast and Ultrafast cost more. Flex may take longer."
        Choice {
            model:root.speeds.map(s=>s==="default"?"Standard":s[0].toUpperCase()+s.slice(1))
            currentIndex: root.speeds.indexOf(root.tier)
            onActivated:i=>root.picked(root.selected,root.speeds[i],root.effort)
        }
    }
}
