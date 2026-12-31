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
    readonly property var labels: ({
        "":"No action",start:"Start dictation",quick:"Quick transcribe",hold:"Hold to dictate",
        pasteLast:host.copyOnly?"Copy last text":"Paste last text",stop:"Stop dictation",
        send:"Stop and send",ruleStop:"Stop using rules",reverseRule:"Stop and reverse rule",toggleEnter:"Reverse rule",cancel:"Cancel dictation",open:"Open Kol"
    })
    readonly property var bindings: Guide.bindings(host.config)
    readonly property var shortcuts: Guide.rows(bindings,host.config.shortcutOrder || [])
    readonly property var presets: [
        ["Start and stop","start","stop"],
        ["Start, then stop and send","start","send"],
        ["Start, then stop using rules","start","ruleStop"],
        ["Start, then reverse rule","start","reverseRule"],
        ...[...Guide.idle,...Guide.recording,"open"].filter(k=>k!=="pasteLast" || host.config.paste)
            .map(k=>[labels[k],Guide.recording.includes(k)?"":k,Guide.idle.includes(k)?"":k])
    ]
    readonly property var preset: presets[addChoice.currentIndex] || presets[0]
    readonly property bool compact: width-2*inset<550
    function saveRow(oldKey,combo,before,after) {
        const next=Guide.replaceRow(bindings,oldKey,combo,before,after)
        if (Object.values(next).some(keys=>keys.length>8)) {
            host.flash("Choose up to eight shortcuts per action.")
            return
        }
        // Display order is independent of the primary key for each action.
        const order=shortcuts.filter(row=>!oldKey || combo===oldKey || row.combo!==combo)
            .map(row=>row.combo===oldKey ? combo : row.combo)
        const keys=Guide.rows(next,order).map(row=>row.combo)
        const durations=Object.assign({},host.config.shortcutHoldMs || {})
        if (oldKey && oldKey!==combo) {
            if (combo && durations[oldKey]) durations[combo]=durations[oldKey]
            delete durations[oldKey]
        }
        if (!keys.includes(combo)) delete durations[combo]
        host.save({shortcutBindings:next,shortcutOrder:keys,shortcutHoldMs:durations})
    }
    function saveHold(combo,ms) {
        const durations=Object.assign({},host.config.shortcutHoldMs || {})
        if (ms===(durations[combo] || 0)) return
        if (ms) durations[combo]=ms
        else delete durations[combo]
        host.save({shortcutHoldMs:durations})
    }
    function bindKey(oldKey,combo,before,after) {
        if (oldKey===combo) return
        const existing=shortcuts.find(row=>row.combo===combo)
        if (existing && before!=="open" && existing.idle!=="open") {
            before=before || existing.idle
            after=after || existing.recording
        }
        const save=()=>saveRow(oldKey,combo,before,after)
        if (existing && (existing.idle && existing.idle!==before || existing.recording && existing.recording!==after)) {
            const description=before==="open" ? "Open Kol at any time" :
                "Idle · "+labels[before]+"\nRecording · "+labels[after]
            host.ask("Change "+Guide.keyLabel(combo,host.bridge)+"?",description,save)
        } else save()
    }
    function reveal(action) {
        if (!shortcuts.some(row=>row.idle===action || row.recording===action)) {
            const index=presets.findIndex(p=>p[0]===labels[action])
            if (index>=0) addChoice.currentIndex=index
            return "addShortcut"
        }
        return "shortcut-"+action
    }
    ShortcutPicker {
        id: chooser
        objectName: "shortcut-picker"
        windows: panel.host.keys.backend==="Windows" || Qt.platform.os==="windows"
        portal: panel.portal
        onChosen:(oldKey,combo,before,after)=>panel.bindKey(oldKey,combo,before,after)
    }
    component Browse: Tap {
        required property var captureButton
        objectName:"choose-"+(captureButton.combo || "new")
        glyph:"keyboard"
        tip:captureButton.combo ? "Choose a different key for "+captureButton.label : "Choose keys on screen"
        enabled:!panel.host.status.busy
        onClicked:chooser.choose(captureButton.combo,captureButton.before,captureButton.after)
    }
    component Capture: Tap {
        id: capture
        required property string combo
        required property string before
        required property string after
        property bool listening:false
        readonly property string label:Guide.keyLabel(combo,panel.host.bridge)
        readonly property string binding:Object.keys(panel.host.keys.requested || {}).find(
            id=>panel.host.keys.requested[id]===combo) || ""
        readonly property string actual:panel.host.keys.assigned?.[binding] || ""
        enabled:!panel.host.status.busy
        glyph:listening?"keyboard":combo?"":"plus"
        kind:listening?"active":"normal"
        readonly property string keyName:actual || label
        text:listening?"Press keys…":combo?"":"Add shortcut"
        implicitHeight:Math.max(38,chord.implicitHeight+10)
        Type {
            id:chord
            anchors.centerIn:parent
            width:Math.max(1,parent.width-12)
            text:capture.combo && !capture.listening ? capture.keyName.replace(/\+/g,"+\u200b") : ""
            strong:true
            color:capture.fg
            horizontalAlignment:Text.AlignHCenter
            wrapMode:Text.Wrap
            elide:Text.ElideNone
        }
        tip:listening?"Click to cancel":!combo?"Record a key combination":
            actual && actual!==label?"Requested "+label+" · System uses "+actual:"Change "+label
        Accessible.name:combo && !listening ? "Change shortcut "+keyName : text
        function accept(value) {
            if (!listening || !value) return
            if (value==="Esc") {
                if (!after || before) { listening=false; return }
                if (panel.portal) {
                    panel.host.flash("Wayland reserves Escape in every app. Use Ctrl+Escape instead.")
                    return
                }
            }
            listening=false
            panel.bindKey(combo,value,before,after)
        }
        onListeningChanged:panel.host.call("shortcuts.editing",{active:listening})
        Component.onDestruction:if (listening && panel.host) panel.host.call("shortcuts.editing",{active:false})
        onEnabledChanged:if (!enabled) listening=false
        onVisibleChanged:if (!visible) listening=false
        Connections {
            target:panel.host
            function onActiveChanged() { if (!panel.host.active) capture.listening=false }
            function onShortcutCaptured(combo) { capture.accept(combo) }
        }
        onClicked:{ listening=!listening; if (listening) forceActiveFocus() }
        onActiveFocusChanged:if (!activeFocus) listening=false
        Keys.priority:Keys.BeforeItem
        Keys.onShortcutOverride:event=>{ if (listening) event.accepted=true }
        Keys.onPressed:event=>{
            if (!listening) return
            event.accepted=true
            if (!event.isAutoRepeat)
                accept(event.key===Qt.Key_Escape && event.modifiers===Qt.NoModifier ? "Esc" :
                       panel.host.bridge.shortcut(event.key,event.modifiers))
        }
    }
    RowLayout {
        Layout.fillWidth:true
        Choice {
            id:addChoice
            objectName:"addShortcut"
            Accessible.name:"Shortcut action"
            Layout.fillWidth:true
            model:panel.presets.map(p=>p[0])
            dividerBefore:4
        }
        Capture {
            id:newShortcut
            objectName:"capture-new"
            combo:""; before:panel.preset[1]; after:panel.preset[2]
        }
        Browse { captureButton:newShortcut }
    }
    Info {
        Layout.fillWidth:true
        text:panel.preset[2]==="toggleEnter" ? "Toggle auto-send while recording or processing, just like the overlay Enter button. Recording continues." :
             panel.preset[2]==="reverseRule" ? "Flip Enter for this dictation only. If the rule would send, Kol just pastes. Otherwise it pastes and sends. Copy and history modes skip Enter." :
             panel.preset[2]==="ruleStop" ? "Use the Auto-enter default in Dictation, with exceptions in Rules. The blue Enter button means this recording will send." :
             panel.preset[2]==="send" || panel.bindings.send?.length ?
             "Stop and send presses Enter after pasting. Copy and history modes skip Enter." :
             "Choose what each key does before and during dictation."
    }
    Info {
        objectName:"hold-times"
        Layout.fillWidth:true
        visible:panel.shortcuts.length>0
        text:"Hold time applies to both actions on a key. Set it to 0 for an immediate press."
    }
    component ActionPicker: Choice {
        id: picker
        required property var entry
        required property bool idle
        readonly property string action:idle?entry.idle:entry.recording
        readonly property var options:["",...(idle?Guide.idle:Guide.recording)].filter(
            key=>key!=="pasteLast" || panel.host.config.paste || key===action)
        objectName:action?"shortcut-"+action:""
        Accessible.name:Guide.keyLabel(entry.combo,panel.host.bridge)+(idle?" while idle":" while recording")
        Layout.fillWidth:true; Layout.preferredWidth:175
        leftPadding:9; rightPadding:27
        tip:panel.labels[action]
        model:options.map(key=>panel.labels[key])
        currentIndex:options.indexOf(action)
        enabled:!idle || entry.combo!=="Esc"
        onActivated:i=>{
            const selected=options[i]
            // Keep the saved choice visible if validation rejects the edit.
            currentIndex=Qt.binding(()=>picker.options.indexOf(picker.action))
            panel.saveRow(entry.combo,entry.combo,idle?selected:entry.idle,idle?entry.recording:selected)
        }
    }
    RowLayout {
        Layout.fillWidth:true
        visible:!panel.compact && panel.shortcuts.length>0
        Type { text:"Key"; size:13; color:Theme.muted; Layout.preferredWidth:140 }
        Type { text:"While idle"; size:13; color:Theme.muted; Layout.fillWidth:true; Layout.preferredWidth:175 }
        Type { text:"While recording"; size:13; color:Theme.muted; Layout.fillWidth:true; Layout.preferredWidth:175 }
        Type { text:"Hold (ms)"; size:13; color:Theme.muted; Layout.preferredWidth:72; horizontalAlignment:Text.AlignHCenter }
        Item { Layout.preferredWidth:30 }
    }
    Repeater {
        model:panel.shortcuts
        delegate:ColumnLayout {
            id:row
            required property var modelData
            readonly property string combo:modelData.combo
            readonly property bool anytime:modelData.idle==="open"
            Layout.fillWidth:true
            enabled:!panel.host.status.busy
            spacing:6
            RowLayout {
                Layout.fillWidth:true
                Capture {
                    id:change
                    objectName:"capture-"+row.combo
                    combo:row.combo; before:row.modelData.idle; after:row.modelData.recording
                    Layout.preferredWidth:97
                    Layout.fillWidth:panel.compact
                    leftPadding:6; rightPadding:6
                }
                Browse { captureButton:change }
                Type {
                    visible:row.anytime && !panel.compact
                    objectName:"shortcut-open"
                    text:"Open Kol at any time"
                    Layout.fillWidth:true
                }
                ActionPicker { visible:!row.anytime && !panel.compact; entry:row.modelData; idle:true }
                ActionPicker { visible:!row.anytime && !panel.compact; entry:row.modelData; idle:false }
                Type { visible:panel.compact; text:"Hold (ms)"; size:13; color:Theme.muted }
                Field {
                    id:delay
                    objectName:"hold-ms-"+row.combo
                    Accessible.name:"Hold "+change.label+" in milliseconds"
                    Layout.preferredWidth:72
                    leftPadding:5; rightPadding:5
                    horizontalAlignment:TextInput.AlignHCenter
                    inputMethodHints:Qt.ImhDigitsOnly
                    validator:RegularExpressionValidator { regularExpression:/[0-9]{0,5}/ }
                    readonly property int saved:panel.host.config.shortcutHoldMs?.[row.combo] || 0
                    text:String(saved)
                    placeholderText:"0"
                    onActiveFocusChanged:if (activeFocus) selectAll()
                    onEditingFinished:{
                        const ms=Number(text)
                        text=Qt.binding(()=>String(delay.saved))
                        if (ms>60000) panel.host.flash("Enter a hold time between 0 and 60000 ms.")
                        else panel.saveHold(row.combo,ms)
                    }
                }
                Tap {
                    compact:true; kind:"quiet"; glyph:"trash"
                    tip:"Remove "+change.label
                    onClicked:panel.saveRow(row.combo,"","","")
                }
            }
            Type { visible:row.anytime && panel.compact; text:"Open Kol at any time"; objectName:"shortcut-open" }
            Setting {
                visible:!row.anytime && panel.compact
                label:"While idle"
                ActionPicker { entry:row.modelData; idle:true }
            }
            Setting {
                visible:!row.anytime && panel.compact
                label:"While recording"
                ActionPicker { entry:row.modelData; idle:false }
            }
            Info {
                Layout.fillWidth:true; visible:!!text; color:Theme.warn
                text:row.modelData.idle==="pasteLast" && !panel.host.config.paste ?
                    "Paste last text is unavailable in history-only mode." :
                    !panel.setup && change.binding && !change.actual ? "Waiting for system assignment." : ""
            }
        }
    }
    Info { visible: !!panel.host.keys.error; color: Theme.warn; text: panel.host.keys.error || ""; Layout.fillWidth: true }
    Info {
        Layout.fillWidth: true
        visible: panel.portal
        text: "Wayland controls global shortcuts. You can also cancel in Kol or on the recording overlay."
    }
    Tap { visible: panel.portal && !panel.setup; objectName:text; text: "System shortcuts"; onClicked: panel.host.call("shortcuts.configure") }
    Setting {
        label: "Default after dictation"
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
        visible: panel.useKeyboard && panel.host.config.plasmaPaste!=="simple"
        label: "Keep transcript on clipboard"
        help: "Paste the latest dictation again manually if needed. Turn off to restore the previous clipboard when possible."
        active: !panel.host.status.busy
        Toggle {
            objectName: "keep-transcript-on-clipboard"
            checked: panel.host.config.keepTranscriptOnClipboard !== false
            onClicked: panel.host.save({keepTranscriptOnClipboard:checked})
        }
    }
    Setting {
        visible: panel.useKeyboard
        label: "Check focus before pasting"
        help: panel.host.config.protectPasteFocus ? "Stop if the destination changes. Windows also verifies pasted text before Enter." : "Use the current cursor, even after switching windows. On Windows, pasting may replace clipboard items Kol cannot restore."
        active: !panel.host.status.busy
        Toggle { checked: panel.host.config.protectPasteFocus; onClicked: panel.host.save({protectPasteFocus:checked}) }
    }
    Setting {
        visible: panel.useKeyboard && Qt.platform.os === "windows"
        label: "Check clipboard availability before pasting"
        help: "If another app is using the clipboard, Kol retries the check for about half a second before pasting. It sends Ctrl+V only once."
        active: !panel.host.status.busy
        Toggle { checked: panel.host.config.checkClipboardAvailability !== false; onClicked: panel.host.save({checkClipboardAvailability:checked}) }
    }
    Setting {
        visible: panel.useKeyboard && Qt.platform.os === "windows" && !panel.host.config.protectPasteFocus
        label: "Wait for paste before pressing Enter"
        help: "When enabled, Kol waits up to 1.5 seconds for the app to read the clipboard. Some apps paste successfully without a detectable read, so Kol may skip Enter."
        active: !panel.host.status.busy
        Toggle { checked: panel.host.config.requireClipboardRead === true; onClicked: panel.host.save({requireClipboardRead:checked}) }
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
