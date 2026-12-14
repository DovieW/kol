import QtQuick
import QtQuick.Layouts
Panel {
    id: form
    required property var host
    readonly property var cfg: host.config
    readonly property string sourceName: cfg.provider + "Source"
    readonly property var picks: host.models.filter(m => m.provider === cfg.provider)
    title: "Dictation"
    Setting {
        label: "Provider"
        Choice {
            model: ["OpenAI", "Groq"]
            currentIndex: form.cfg.provider === "openai" ? 0 : 1
            onActivated: index => {
                const provider = model[index].toLowerCase()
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
        label: "Access"
        Choice {
            model: ["My API key","Desktop Mods"]
            currentIndex: form.cfg[form.sourceName] === "mods" ? 1 : 0
            onActivated: index => form.host.save({[form.sourceName]: index ? "mods" : "local"})
        }
    }
    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }
    KeySetup { host: form.host; provider: form.cfg.provider; external: form.cfg[form.sourceName] === "mods" }
}
