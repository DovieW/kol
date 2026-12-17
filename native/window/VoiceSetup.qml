pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
Panel {
    id: form
    required property var host
    readonly property var cfg: host.config
    readonly property string sourceName: cfg.provider + "Source"
    readonly property var picks: host.models.filter(m => m.provider === cfg.provider)
    property bool setup: false
    signal manage()
    readonly property var ids: Theme.forTask("transcribe").concat(Theme.custom.filter(c=>c.speech).map(c=>c.id))
    title: "Dictation"
    Setting {
        label: "Provider"
        Choice {
            model: form.ids.map(id=>Theme.provider(id))
            currentIndex: form.ids.indexOf(form.cfg.provider)
            onActivated: index => {
                const provider = form.ids[index]
                if (provider !== form.cfg.provider) form.host.save({provider, model:form.host.models.find(m => m.provider === provider).id})
            }
        }
    }
    Setting {
        label: "Model"
        Choice {
            model: form.picks.map(m => m.label)
            currentIndex: form.picks.findIndex(m => m.id === form.cfg.model)
            onActivated: index => form.host.save({model:form.picks[index].id})
        }
    }
    Setting {
        visible: form.setup && ["openai","groq"].includes(form.cfg.provider)
        label: "Access"
        Choice {
            model: ["My API key","Desktop Mods"]
            currentIndex: form.cfg[form.sourceName] === "mods" ? 1 : 0
            onActivated: index => form.host.save({sourceChosen:true,[form.sourceName]: index ? "mods" : "local"})
        }
    }
    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }
    Tap { visible: !form.setup; text:"Manage AI providers"; onClicked: form.manage() }
    Info { visible:!form.picks.length; text:"Provider unavailable. Check access or select a different account." }
    Loader {
        Layout.fillWidth: true
        active: form.setup && !form.cfg.provider.startsWith("mods:")
        visible: active
        sourceComponent: Component {
            KeySetup { host: form.host; provider: form.cfg.provider; external: form.cfg[form.sourceName] === "mods" }
        }
    }
}
