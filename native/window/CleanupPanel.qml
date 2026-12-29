import QtQuick
import QtQuick.Layouts
Panel {
    id: panel
    required property var host
    readonly property var cfg: host.config
    property bool edited: false
    property var inFlight: null
    readonly property bool invalid: edited && (!prompt.text.trim() || prompt.text.length>8192)
    function discard() { edited=false; prompt.text=cfg.cleanupPrompt }
    function flush() {
        delay.stop()
        if (!edited || invalid) return
        edited=false
        const value=prompt.text.trim()
        if (value===(inFlight?.cleanupPrompt || cfg.cleanupPrompt)) return
        const patch={cleanupPrompt:value}
        inFlight=patch
        host.save(patch,()=>{
            if (panel.inFlight===patch) panel.inFlight=null
        },()=>{
            if (panel.inFlight===patch) { panel.inFlight=null; panel.edited=true }
        })
    }
    Timer { id:delay; interval:450; onTriggered:panel.flush() }
    Component.onCompleted: prompt.text = cfg.cleanupPrompt
    onCfgChanged: if (prompt && !edited && !inFlight && cfg.cleanupPrompt !== prompt.text)
        prompt.text = cfg.cleanupPrompt
    signal manage()
    title: "Cleanup"
    Setting {
        label: "Cleanup profile"
        help: panel.cfg.cleanupProfile ? "Edits apply wherever this profile is used." :
              "The selected profile is the default for new dictations. Override it in Rules."
        ProfilePicker { host:panel.host; group:"cleanupProfiles" }
    }
    Setting {
        label: "Clean up after dictation"
        help: "Send the transcript to a text model before pasting. This is an additional request. The original is kept when text history is on."
        Toggle {
            checked: panel.cfg.cleanup
            onClicked: panel.host.save({cleanup:checked})
        }
    }
    Setting {
        label: "Race cleanup requests"
        help: "Send the same transcript and any attached screenshot twice in parallel. Use the first valid edit. Both requests may be billed. Applies to all dictation profiles."
        Toggle { checked:!!panel.cfg.raceCleanup; onClicked:panel.host.save({raceCleanup:checked}) }
    }
    Setting {
        label: "Provider"
        Choice {
            icons: Theme.rewrites.map(id=>Theme.providerIcon(id))
            fallbackIcon: Theme.providerIcon(panel.cfg.cleanupProvider)
            model: Theme.rewrites.map(id=>Theme.provider(id))
            savedLabel: Theme.provider(panel.cfg.cleanupProvider) || "Choose provider"
            enabled: Theme.rewrites.length > 0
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
        id: choices
        useNative:true
        provider: panel.cfg.cleanupProvider
        selected: panel.cfg.cleanupModel
        tier: panel.cfg.serviceTier
        effort:panel.cfg.effort
        onPicked: (name,speed,level)=>panel.host.save({cleanupModel:name,serviceTier:speed,effort:level})
    }
    AccessHint {
        host: panel.host
        provider: panel.cfg.cleanupProvider
        missing: !choices.ids.includes(panel.cfg.cleanupModel)
        hasOptions: choices.ids.length > 0
    }
    Type { objectName:text; text: "Instructions"; strong: true }
    Area {
        id: prompt; Layout.fillWidth: true
        Layout.minimumHeight: 112
        onTextChanged: if (activeFocus) { panel.host.afterSave=null; panel.edited=true; delay.restart() }
        onActiveFocusChanged:if (!activeFocus) panel.flush()
    }
    Info {
        Layout.fillWidth:true; color:Theme.warn
        visible:panel.invalid
        text:"Enter 1–8,192 characters. The last valid instructions are still in use."
    }
    Setting {
        visible:panel.cfg.featureScreenshots!==false
        label:"Allow screenshot context"
        help:"Send one image with the transcript to " + Theme.provider(panel.cfg.cleanupProvider) +
             " unless an app rule selects another cleanup provider. Off overrides every rule. Kol doesn’t save images."
        Toggle { checked:!!panel.cfg.screenEnabled; onClicked:panel.host.save({screenEnabled:checked}) }
    }
    Setting {
        visible:panel.cfg.featureScreenshots!==false
        label:"Profile screenshot"
        help:!panel.cfg.screenEnabled ? "Off for all profiles until screenshot context is allowed." : panel.cfg.screenMode==="off" ? "Only apps you opt in under Rules." :
             panel.cfg.screenMode==="display" ? "Includes everything visible on this display, including Kol." :
             panel.cfg.screenMode==="window" ? "The app window active at recording start." :
             "Drag to select. Esc skips the screenshot. Kol’s overlay is excluded."
        Choice {
            model:Theme.screenLabels
            currentIndex:Theme.screenModes.indexOf(panel.cfg.screenMode)
            onActivated:i=>panel.host.save({screenMode:Theme.screenModes[i]})
        }
    }
    Info {
        Layout.fillWidth:true; color:Theme.warn
        readonly property bool managed:Theme.managed(panel.cfg.cleanupProvider)
        visible:!!panel.cfg.screenEnabled && !(managed ?
            Theme.accounts[panel.cfg.cleanupProvider]?.imageInputModels?.includes(panel.cfg.cleanupModel) : panel.host.imageCapable)
        text:managed ? "Desktop Mods hasn’t reported image support for this account and model. Choose a compatible model or continue without a screenshot." :
                       "This model hasn’t been configured for images. Kol will pause before cleanup if a screenshot is requested."
    }
    Tap { text:"Manage AI providers"; glyph:"provider"; onClicked:panel.manage() }
}
