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
    readonly property var ids: provider === "groq" ? ["llama-3.3-70b-versatile","openai/gpt-oss-20b"] : Theme.writing.map(m=>m.id)
    readonly property var speeds: info?.tiers || []
    Setting {
        label: "Rewrite model"
        Choice {
            model: root.provider==="groq" ? ["Llama 3.3 70B","GPT OSS 20B"] : Theme.writing.map(m=>m.label)
            currentIndex: root.ids.indexOf(root.selected)
            onActivated: i => root.picked(root.ids[i],"default","auto")
        }
    }
    Setting {
        visible:root.provider==="openai"
        label:"Reasoning"
        Choice {
            model:["Auto"].concat(root.info?.efforts || [])
            currentIndex:root.effort==="auto"?0:model.indexOf(root.effort)
            onActivated:i=>root.picked(root.selected,root.tier,i?model[i]:"auto")
        }
    }
    Setting {
        visible:root.provider==="openai"
        label: "Service tier"
        help: "Fast and Ultrafast cost more. Flex may take longer."
        Choice {
            model:root.speeds.map(s=>s==="default"?"Standard":s[0].toUpperCase()+s.slice(1))
            currentIndex: root.speeds.indexOf(root.tier)
            onActivated:i=>root.picked(root.selected,root.speeds[i],root.effort)
        }
    }
}
