pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
Panel {
    id: panel
    required property var host
    property bool setup: false
    readonly property bool portal: host.keys.backend === "Wayland portal"
    title: "Shortcuts"
    Repeater {
        model: [
            ["toggle","Start or stop"],
            ["send","Stop and send"],
            ["hold","Hold to dictate"],
            ["open","Open Kol"],
            ["pasteLast","Paste last text"]
        ]
        delegate: Setting {
            id: setting
            required property var modelData
            required property int index
            property string key: modelData[0]
            property string requested: panel.host.config[key] || ""
            property string actual: panel.host.keys.assigned?.[key] || ""
            visible: !panel.setup || index < 2
            readonly property bool unavailable: key==="pasteLast" && !panel.host.config.paste
            label: key==="pasteLast" && panel.host.copyOnly ? "Copy last text" : modelData[1]
            help: unavailable ? "Unavailable in history-only mode. Copy saved text from the Library." :
                  key==="pasteLast" && panel.host.copyOnly ? "Copy the most recent saved transcript to the clipboard." :
                  !panel.setup && requested && requested !== actual ? (actual ? "Requested: " + requested : "Not assigned by your system") : key === "send" ? "Use the same paste settings, then send Enter. Copy and save modes never send." : ""
            Tap {
                id: capture
                property bool listening: false
                text: listening ? "Press shortcut…" : setting.actual || setting.requested || "Set shortcut"
                enabled: !panel.host.status.busy && !setting.unavailable
                onListeningChanged: panel.host.call("shortcuts.editing", {active:listening})
                Component.onDestruction: if (listening && panel.host) panel.host.call("shortcuts.editing", {active:false})
                onEnabledChanged: if (!enabled) listening = false
                onVisibleChanged: if (!visible) listening = false
                Connections {
                    target: panel.host
                    function onActiveChanged() {
                        if (!panel.host.active) capture.listening = false
                    }
                }
                kind: listening ? "active" : "normal"
                Accessible.name: setting.label + ": " + text
                onClicked: {
                    listening = !listening
                    if (listening) forceActiveFocus()
                }
                onActiveFocusChanged: if (!activeFocus) listening = false
                Keys.onPressed: event => {
                    if (!listening) return
                    event.accepted = true
                    if (event.isAutoRepeat) return
                    if (event.key === Qt.Key_Escape) { listening = false; return }
                    const combo = panel.host.bridge.shortcut(event.key, event.modifiers)
                    if (combo) {
                        listening = false
                        panel.host.save({[setting.key]:combo})
                    }
                }
            }
            Tap { glyph: "close"; tip: "Clear " + setting.label; kind: "quiet"; enabled: !!setting.requested && !panel.host.status.busy; onClicked: panel.host.save({[setting.key]:""}) }
        }
    }
    Info { visible: !!panel.host.keys.error; color: Theme.warn; text: panel.host.keys.error || ""; Layout.fillWidth: true }
    Info {
        Layout.fillWidth: true
        text: panel.portal ? "Wayland controls global shortcuts. Hover over the pill and click the red trash can, or cancel in Kol." : "Hold Escape for 0.6 seconds during recording to cancel."
    }
    Tap { visible: panel.portal && !panel.setup; text: "System shortcuts"; onClicked: panel.host.call("shortcuts.configure") }
    Setting {
        label: "After dictation"
        help: !panel.host.config.paste ? "Keep the result in Kol. Requires Save text in Data & privacy." : panel.host.copyOnly ?
              "Paste manually. For queued dictations, paste each result before choosing Copy next." : "Paste at the cursor in the active app."
        active: !panel.host.status.busy
        Choice {
            model: ["Paste at cursor", "Copy to clipboard", "Save to history only"]
            currentIndex: !panel.host.config.paste ? 2 : panel.host.copyOnly ? 1 : 0
            onActivated:i=>panel.host.save({paste:i!==2,plasmaPaste:i===1?"copy":panel.host.defaultPasteMode})
        }
    }
    Setting {
        visible: panel.host.config.paste && !panel.host.copyOnly
        label: "Check focus before pasting"
        help: panel.host.config.protectPasteFocus ? "Stop if the destination changes before paste or Enter." : "Use the current cursor, even after switching windows."
        active: !panel.host.status.busy
        Toggle { checked: panel.host.config.protectPasteFocus; onClicked: panel.host.save({protectPasteFocus:checked}) }
    }
    Setting {
        visible: panel.host.input.backend === "Wayland" && ((panel.host.config.paste && !panel.host.copyOnly) || !!panel.host.input.ready)
        label: "Keyboard & clipboard"
        help: panel.host.input.pending ? "Waiting for desktop permission…" : panel.host.input.ready ? "Paste is available." : "Allow Kol to paste on Wayland, or copy your text from the transcript."
        active: !panel.host.input.pending
        Tap {
            text: panel.host.input.ready ? "Revoke" : "Grant access"
            enabled: panel.host.config.paste || !!panel.host.input.ready
            onClicked: panel.host.call(panel.host.input.ready ? "paste.revoke" : "paste.grant")
        }
    }
    Setting {
        visible: panel.host.input.backend === "macOS" && !!panel.host.config.paste
        label: "Accessibility"
        help: panel.host.input.ready ? "Paste is available." : "In System Settings, open Privacy & Security and allow Kol under Accessibility."
        Tap {
            text: "Grant access"
            visible: !panel.host.input.ready
            onClicked: panel.host.call("paste.grant")
        }
    }
}
