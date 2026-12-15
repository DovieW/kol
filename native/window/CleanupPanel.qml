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
    signal manage()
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
            model: Theme.rewrites.map(id=>Theme.provider(id))
            currentIndex: Theme.rewrites.indexOf(panel.cfg.cleanupProvider)
            onActivated: index => {
                const provider = Theme.rewrites[index]
                if (provider !== panel.cfg.cleanupProvider) {
                    const value = Theme.firstModel(provider)
                    panel.host.save({cleanupProvider:provider, cleanupModel:value,serviceTier:"default",effort:"auto"})
                }
            }
        }
    }
    RewriteChoices {
        useNative:true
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
    Tap { text:"Manage AI providers"; onClicked:panel.manage() }
}
