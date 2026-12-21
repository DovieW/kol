import QtQuick
import QtQuick.Layouts
ColumnLayout {
    id: root
    Layout.fillWidth: true
    property string modelLabel:"Cleanup model"
    property string provider: "openai"
    property string selected: "gpt-6-luna"
    property string tier: "default"
    property string effort:"auto"
    signal picked(string name, string speed,string level)
    readonly property var info: Theme.writing.find(m=>m.id===selected)
    property bool useNative: false
    property var allowed: useNative && Theme.managed(provider) ? Theme.options(provider,"text") : null
    property bool openai: provider==="openai" || provider.startsWith("mods:openai:")
    readonly property var groqModels: ({
        "llama-3.3-70b-versatile": "Llama 3.3 70B",
        "openai/gpt-oss-20b": "GPT OSS 20B",
        "qwen/qwen3.8-27b": "Qwen 3.8 27B",
        "meta-models/muse-spark-open": "Muse Spark Open"
    })
    readonly property var compatible: Theme.customModels(provider, "text")
    readonly property var ids: allowed !== null ? allowed : provider.startsWith("custom-") ? compatible.map(m=>m.id) :
                               provider === "groq" ? Object.keys(groqModels) : Theme.writing.map(m=>m.id)
    function modelName(id) {
        if (provider.startsWith("custom-")) return compatible.find(m=>m.id===id)?.label || id
        if (provider === "groq" || provider.startsWith("mods:groq:")) return groqModels[id] || id
        return openai ? Theme.writing.find(m=>m.id===id)?.label || id : id
    }
    readonly property var speeds: info?.tiers || []
    Setting {
        label: root.modelLabel
        Choice {
            model: root.ids.map(id=>root.modelName(id))
            currentIndex: root.ids.indexOf(root.selected)
            savedLabel: root.info?.label || root.selected || "Choose model"
            enabled: root.ids.length > 0
            onActivated: i => root.picked(root.ids[i],"default","auto")
        }
    }
    Setting {
        visible:root.openai && !!root.info
        label:"Reasoning"
        help: "First available uses: " + (root.info?.efforts[0] || "—") + "."
        Choice {
            model:["First available (" + (root.info?.efforts[0] || "—") + ")"].concat((root.info?.efforts || []).map(e=>e==="xhigh"?"Extra high":e[0].toUpperCase()+e.slice(1)))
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
