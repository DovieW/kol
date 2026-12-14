import QtQuick
import QtQuick.Layouts
Panel {
    id: panel
    required property var host
    readonly property var cfg: host.config
    property bool dirty: false
    function reset() {
        prompt.text = cfg.cleanupPrompt
        dirty = false
    }
    Component.onCompleted: reset()
    title: "Cleanup"
    Setting {
        label: "Clean up after dictation"
        help: "Send the transcript to a text model before pasting. This is an additional request. The original is kept when text history is on."
        Toggle {
            checked: panel.cfg.cleanup
            onClicked: panel.host.save({cleanup:checked})
        }
    }
    Setting {
        label: "Provider"
        Choice {
            model: ["OpenAI", "Groq"]
            currentIndex: panel.cfg.cleanupProvider === "openai" ? 0 : 1
            onActivated: index => {
                const provider = model[index].toLowerCase()
                if (provider !== panel.cfg.cleanupProvider) {
                    const value = index ? "llama-3.3-70b-versatile" : "gpt-6-luna"
                    panel.host.save({cleanupProvider:provider, cleanupModel:value,serviceTier:"default",effort:"auto"})
                }
            }
        }
    }
    RewriteChoices {
        provider: panel.cfg.cleanupProvider
        selected: panel.cfg.cleanupModel
        tier: panel.cfg.serviceTier
        effort:panel.cfg.effort
        onPicked: (name,speed,level)=>panel.host.save({cleanupModel:name,serviceTier:speed,effort:level})
    }
    Type { text: "Instructions"; strong: true }
    Area {
        id: prompt; Layout.fillWidth: true
        Layout.minimumHeight: 112
        onTextChanged: if (activeFocus) panel.dirty = true
    }
    RowLayout {
        visible: panel.dirty; Layout.alignment: Qt.AlignRight
        Tap { text:"Discard"; kind:"quiet"; onClicked: panel.reset() }
        Tap {
            text: "Save cleanup"; kind:"primary"
            enabled: !!prompt.text.trim()
            onClicked: panel.host.save({cleanupPrompt:prompt.text.trim()}, () => panel.reset())
        }
    }
    Setting {
        label: "Access"
        help: "Shared with the " + Theme.provider(panel.cfg.cleanupProvider) + " dictation setting."
        Choice {
            model: ["My API key","Desktop Mods"]
            currentIndex: panel.cfg[panel.cfg.cleanupProvider + "Source"] === "mods" ? 1 : 0
            onActivated: index => panel.host.save({[panel.cfg.cleanupProvider + "Source"]: index ? "mods" : "local"})
        }
    }
    KeySetup { task: "text"; canAdopt: !panel.dirty; onAdopted: panel.reset(); host: panel.host; provider: panel.cfg.cleanupProvider; external: panel.cfg[panel.cfg.cleanupProvider + "Source"] === "mods" }
}
