pragma ComponentBehavior: Bound
import QtQuick
import "ShortcutGuide.mjs" as Guide
import QtQuick.Layouts
Panel {
    id: panel
    required property var host
    property bool setup: false
    readonly property bool portal: host.keys.backend === "Wayland portal"
    readonly property bool useKeyboard: host.needsPasteAccess ?? (host.config.paste && !host.copyOnly)
    title: "Shortcuts"
    readonly property var actions: [
        ["start","Start dictation","idle"],
        ["quick","Quick transcribe","idle"],
        ["hold","Hold to dictate","idle"],
        ["pasteLast",host.copyOnly ? "Copy last text" : "Paste last text","idle"],
        ["stop","Stop dictation","recording"],
        ["send","Stop and send","recording"],
        ["cancel","Cancel dictation","recording"],
        ["open","Open Kol","any"]
    ]
    readonly property var bindings: Guide.bindings(host.config)
    function assign(action,index,combo) {
        const key=action[0]
        const next=Object.assign({},bindings)
        const before=(bindings[key] || []).slice()
        if (index>=0) before.splice(index,1)
        if (combo) {
            if (before.includes(combo)) return
            before.splice(index<0 ? before.length : index,0,combo)
        }
        next[key]=before
        const save=()=>host.save({shortcutBindings:next})
        const conflicts=actions.filter(a=>a[0]!==key && (a[2]===action[2] || a[2]==="any" || action[2]==="any") &&
                                       next[a[0]]?.includes(combo))
        if (!combo || !conflicts.length) { save(); return }
        for (const a of conflicts) next[a[0]]=next[a[0]].filter(value=>value!==combo)
        host.ask("Move shortcut", "Move "+Guide.keyLabel(combo,host.bridge)+" from "+conflicts.map(a=>a[1]).join(" and ")+" to "+action[1]+"?",save)
    }
    Info {
        Layout.fillWidth: true
        text: "You can reuse a key in different states. For example, assign F3 to Start dictation and Stop and send."
    }
    Repeater {
        model: panel.actions
        delegate: ColumnLayout {
            id: row
            objectName: "shortcut-"+key
            required property var modelData
            required property int index
            property string key: modelData[0]
            readonly property var shortcuts: panel.bindings[key] || []
            visible: !panel.setup || ["start","stop","send"].includes(key)
            readonly property bool unavailable: key==="pasteLast" && !panel.host.config.paste
            Layout.fillWidth: true
            spacing: 6
            Type {
                visible: row.index===0 || row.index===4 || row.index===7
                size: 13; color: Theme.accent; strong: true
                text: row.index===0 ? "While idle" : row.index===4 ? "While recording" : "Any time"
            }
            GridLayout {
                Layout.fillWidth: true
                columns: width<450 ? 1 : 2
                rowSpacing: 6; columnSpacing: 10
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 166
                    Layout.preferredWidth: 260
                    spacing: 4
                    Type { Layout.fillWidth:true; text: row.modelData[1]; strong:true; wrapMode:Text.Wrap }
                    Info {
                        Layout.fillWidth:true
                        visible: !!text
                        text: row.unavailable ? "Unavailable in history-only mode." :
                              row.key==="send" ? "Send Enter after pasting. Copy and save modes never send." :
                              row.key==="quick" ? "Dictate without the overlay." : ""
                    }
                }
                Flow {
                    id: chips
                    Layout.fillWidth: true
                    Layout.preferredWidth: 260
                    Layout.minimumWidth: 170
                    spacing: 8
                    enabled: !row.unavailable && !panel.host.status.busy
                    Repeater {
                        model: row.shortcuts.length + (row.shortcuts.length<8 ? 1 : 0)
                        delegate: Item {
                            id: chip
                            required property int index
                            readonly property string combo: row.shortcuts[index] || ""
                            readonly property string label: Guide.keyLabel(combo,panel.host.bridge)
                            readonly property string binding: Object.keys(panel.host.keys.requested || {}).find(
                                id=>panel.host.keys.requested[id]===combo) || ""
                            readonly property string actual: panel.host.keys.assigned?.[binding] || ""
                            implicitHeight: capture.implicitHeight
                            implicitWidth: capture.implicitWidth + (removeKey.visible ? removeKey.implicitWidth : 0)
                            Rectangle {
                                anchors.fill: parent
                                visible: !!chip.combo
                                color: Theme.canvas; border.color: Theme.line; radius: 9
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: capture.width; width: 1; height: parent.height-12
                                    color: Theme.line
                                }
                            }
                            Tap {
                                id: capture
                                objectName: "capture-"+row.key+"-"+chip.index
                                property bool listening: false
                                compact:true
                                glyph: listening ? "keyboard" : chip.combo ? "" : "plus"
                                text: listening ? "Press keys…" : chip.combo ? (chip.actual || chip.label) : "Add shortcut"
                                tip: listening ? "" : !chip.combo ? "Add a shortcut for "+row.modelData[1] :
                                     chip.actual && chip.actual!==chip.label ? "Requested "+chip.label+" · System uses "+chip.actual :
                                     "Change "+chip.label
                                kind: listening ? "active" : chip.combo ? "plain" : "quiet"
                                Accessible.name: row.modelData[1]+" · "+(text || "Add shortcut")
                                function accept(combo) {
                                    if (!listening || !combo) return
                                    listening=false
                                    panel.assign(row.modelData,chip.combo ? chip.index : -1,combo)
                                }
                                onListeningChanged: panel.host.call("shortcuts.editing",{active:listening})
                                Component.onDestruction: if (listening && panel.host) panel.host.call("shortcuts.editing",{active:false})
                                onEnabledChanged: if (!enabled) listening=false
                                onVisibleChanged: if (!visible) listening=false
                                Connections {
                                    target: panel.host
                                    function onActiveChanged() { if (!panel.host.active) capture.listening=false }
                                    function onShortcutCaptured(combo) { capture.accept(combo) }
                                }
                                onClicked: { listening=!listening; if (listening) forceActiveFocus() }
                                onActiveFocusChanged: if (!activeFocus) listening=false
                                Keys.priority: Keys.BeforeItem
                                // While capturing, window shortcuts like Close and Find are input.
                                Keys.onShortcutOverride: event => { if (listening) event.accepted=true }
                                Keys.onPressed: event => {
                                    if (!listening) return
                                    event.accepted=true
                                    if (event.isAutoRepeat) return
                                    if (event.key===Qt.Key_Escape && event.modifiers===Qt.NoModifier) {
                                        if (row.key!=="cancel") { listening=false; return }
                                        if (panel.portal) {
                                            panel.host.flash("Wayland would reserve Escape in every app. Use Ctrl+Escape or another combination.")
                                            return
                                        }
                                    }
                                    accept(panel.host.bridge.shortcut(event.key,event.modifiers))
                                }
                            }
                            Tap {
                                id: removeKey
                                x: capture.width
                                visible: !!chip.combo && !capture.listening
                                glyph:"trash"; tip:"Remove "+chip.label+" from "+row.modelData[1]
                                compact:true; kind:"quiet"
                                onClicked: panel.assign(row.modelData,chip.index,"")
                            }
                        }
                    }
                }
            }
            Info {
                Layout.fillWidth:true; visible:!!text; color:Theme.warn
                text: panel.setup || row.unavailable ? "" : row.shortcuts.filter(c=>{
                    const id=Object.keys(panel.host.keys.requested || {}).find(k=>panel.host.keys.requested[k]===c)
                    return id && !panel.host.keys.assigned?.[id]
                }).map(c=>Guide.keyLabel(c,panel.host.bridge)+" is waiting for system assignment.").join(" ")
            }
        }
    }
    Info { visible: !!panel.host.keys.error; color: Theme.warn; text: panel.host.keys.error || ""; Layout.fillWidth: true }
    Info {
        Layout.fillWidth: true
        text: panel.portal ? "Wayland controls global shortcuts. You can also cancel in Kol or on the recording overlay." : panel.bindings.cancel?.includes("Esc") ?
              "Press Escape during recording to cancel." : "Hold Escape for 0.6 seconds during recording to cancel."
    }
    Tap { visible: panel.portal && !panel.setup; objectName:text; text: "System shortcuts"; onClicked: panel.host.call("shortcuts.configure") }
    Setting {
        label: "After dictation"
        help: (panel.host.config.paste && !panel.host.copyOnly || !panel.useKeyboard ? "" :
              "Pinned paste rules still apply. ") + (!panel.host.config.paste ? "Keep the result in Kol. Requires Save text in Data & privacy." : panel.host.copyOnly ?
              "Paste manually. For queued dictations, paste each result before choosing Copy next." : "Paste at the cursor in the active app.")
        active: !panel.host.status.busy
        Choice {
            model: ["Paste at cursor", "Copy to clipboard", "Save to history only"]
            currentIndex: !panel.host.config.paste ? 2 : panel.host.copyOnly ? 1 : 0
            onActivated:i=>panel.host.save({paste:i!==2,plasmaPaste:i===1?"copy":panel.host.defaultPasteMode})
        }
    }
    Setting {
        visible: panel.useKeyboard
        label: "Check focus before pasting"
        help: panel.host.config.protectPasteFocus ? "Stop if the destination changes before paste or Enter." : "Use the current cursor, even after switching windows."
        active: !panel.host.status.busy
        Toggle { checked: panel.host.config.protectPasteFocus; onClicked: panel.host.save({protectPasteFocus:checked}) }
    }
    Setting {
        visible: panel.host.input.backend === "Wayland" && (panel.useKeyboard || !!panel.host.input.ready)
        label: "Keyboard & clipboard"
        help: panel.host.input.pending ? "Waiting for desktop permission…" : panel.host.input.ready ? "Paste is available." : "Allow Kol to paste on Wayland, or copy your text from the transcript."
        active: !panel.host.input.pending
        Tap {
            text: panel.host.input.ready ? "Revoke" : "Grant access"
            enabled: panel.useKeyboard || !!panel.host.input.ready
            onClicked: panel.host.call(panel.host.input.ready ? "paste.revoke" : "paste.grant")
        }
    }
    Setting {
        visible: panel.host.input.backend === "macOS" && panel.useKeyboard
        label: "Accessibility"
        help: panel.host.input.ready ? "Paste is available." : "In System Settings, open Privacy & Security and allow Kol under Accessibility."
        Tap {
            text: "Check access"
            onClicked: panel.host.checkMacPaste()
        }
    }
}
