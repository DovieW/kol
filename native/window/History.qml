pragma ComponentBehavior: Bound
import QtQuick
import "LibraryPage.mjs" as Library
import "ShortcutGuide.mjs" as Guide
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    objectName: "historyDetail"
    required property var host
    required property var workspace
    readonly property string searchText: workspace.query
    property var entry: ({})
    property bool editing: false
    property bool dirty: editing && editor.text !== entry.text
    property int detailId: 0
    property bool writing:false
    readonly property bool saving: writing || requesting
    readonly property bool oversized: !!entry.keepText && !host.bridge.fitsEdit(editor.text)
    readonly property bool paused: !!entry.id && host.blocked?.id===entry.id
    property string version: "Latest"
    readonly property string shown: version === "Original" ? entry.raw || "" : version === "Cleaned" ? entry.cleaned || "" : entry.text || ""
    readonly property bool audioOnly: entry.status==="completed" && !!entry.audio && !entry.model && !entry.keepText
    readonly property bool needsRetry: ["interrupted","failed"].includes(entry.status)
    readonly property bool needsProvider: Theme.managed(host.config.provider)
        ? !Theme.options(host.config.provider,"transcribe").includes(host.config.model)
        : host.checkedKeys[host.config.provider]===false
    readonly property var guide: Guide.guide(host.config,host.keys,host.bridge)
    // Cache only a few recent, small entries for instant navigation.
    property var recent: []
    function leave() {
        sound.item?.stop()
        if (editing) { editing=false; editor.text=shown }
    }
    function selectEntry(id) {
        leave()
        ++detailId
        version="Latest"
        editor.deselect()
        editor.cursorPosition=0
        if (!id) { entry={}; return }
        const cached=recent.find(row=>row.id===id && (!row.archived || workspace.filters?.showArchived))
        if (cached) entry=cached
        choose(id,true)
    }
    function choose(id, optional=false) {
        const token = ++detailId
        host.call("history.get", {id,optional,showArchived:!!workspace.filters?.showArchived}, data => {
            if (detached || token !== detailId || saving) return
            if (editing && data?.keepText) return
            if (!data?.keepText) editing=false
            if (entry.id !== id || !data?.keepText) version = "Latest"
            entry = data || {}
            recent=recent.filter(row=>row.id!==id)
            if (entry.keepText && entry.status==="completed" && JSON.stringify(entry).length<65536)
                recent=[entry,...recent.slice(0,5)]
            // Let the Loader finish assigning its item before a synchronous
            // expired-ID response asks the list to choose another recording.
            if (!entry.id) Qt.callLater(function() {
                if (root && !root.detached && token===root.detailId) root.workspace.refresh(false)
            })
        }, reason=>{
            if (detached || token!==detailId) return
            if (entry.id!==id) workspace.open(null)
            host.notice=reason
        })
    }
    function refreshRow(row) {
        if (entry.id===row.id && !saving && (row.status!==entry.status ||
                row.keepText!==entry.keepText || row.keepAudio!==entry.keepAudio ||
                (row.preview!==undefined && row.preview!==(entry.text||"").slice(0,260))))
            choose(row.id,true)
    }
    function reload(keep=false) {
        workspace.refresh(keep)
        if (keep && entry.id && !editing) choose(entry.id,true)
    }
    property bool requesting: false
    property bool detached:false
    Component.onDestruction:detached=true
    readonly property bool processing: ["capturing","transcribing","cleaning"].includes(entry.status)
    readonly property var compatible: host.models.filter(m=>!m.live)
    readonly property bool canRetry: !!host.config.keepText && compatible.some(m=>m.provider===host.config.provider && m.id===host.config.model)
    Shortcut { sequences:[StandardKey.Save]; enabled:root.visible && saveEdit.visible && saveEdit.enabled; onActivated:saveEdit.clicked() }
    Shortcut { sequence:"Escape"; enabled:root.visible && root.editing && !root.saving; onActivated:cancelEdit.clicked() }
    function clean() {
        const id=entry.id, cfg=host.config
        const field=version==="Original"?"raw":version==="Cleaned"?"cleaned":"text"
        host.ask("Clean up again","Send "+version+" text to "+Theme.provider(cfg.cleanupProvider)+" · "+cfg.cleanupModel+"? Charges may apply. Review before saving.",()=>{
            if (entry.id!==id) return
            requesting=true
            host.call("history.cleanup",{id,field,provider:cfg.cleanupProvider,model:cfg.cleanupModel},text=>{
                if(detached)return
                requesting=false
                if(entry.id!==id || editing) return
                version="Latest"
                editing=true
                editor.text=text
                editor.forceActiveFocus()
                host.flash("Review the edit, then Save or Cancel")
            },()=>{if(!detached)requesting=false})
        })
    }
    function retry(newVersion, once, confirmedUpload=false) {
        if (requesting || host.status.busy) return
        requesting = true
        const id = entry.id
        const params = {id, confirmedUpload, provider:once?.provider || host.config.provider, model:once?.id || host.config.model}
        host.call(once ? "history.retryOnce" : newVersion ? "history.retranscribe" : "history.retryCurrent", params, result => {
            if(detached)return
            requesting = false
            const panel = workspace
            if (typeof result === "string" && result && result !== id)
                panel.open({source:"history",id:result})
            else choose(id)
            panel.refresh(true)
        }, () => {if(!detached) requesting = false})
    }
    Popup {
        id: picker
        anchors.centerIn: parent; width: Math.min(root.width-20,528); padding:20
        enter: Appear {}
        modal:true; focus:true
        background: Rectangle { color:Theme.paper; radius:12; border.color:Theme.line }
        contentItem: ColumnLayout {
            Type { text:root.audioOnly ? "Transcribe this recording" : "Transcribe a new copy"; strong:true }
            Choice { id: pick; Layout.fillWidth:true; icons:root.compatible.map(m=>Theme.providerIcon(m.provider)); model:root.compatible.map(m=>Theme.provider(m.provider)+" · "+m.label) }
            Info {
                Layout.fillWidth:true
                text:root.host.config.featureCleanup && root.host.config.cleanup
                    ? "Uses the saved audio and current cleanup settings. No new screenshot is taken. Charges may apply."
                    : "Transcribe the saved audio once. Provider charges may apply. Defaults stay unchanged."
            }
            RowLayout {
                Tap { text:"Cancel"; onClicked:picker.close() }
                Tap { text:"Transcribe"; kind:"primary"; enabled:!!root.compatible[pick.currentIndex] && !root.host.status.busy
                    onClicked:{picker.close();root.retry(true,root.compatible[pick.currentIndex])} }
            }
        }
    }
    Component.onCompleted: if (workspace.selected?.id) choose(workspace.selected.id,true)
    Connections {
        target: root.host
        function onRefreshHistory() {
            root.recent=[]
            const id = root.workspace.selected?.id
            if (!root.saving && id) root.choose(id,true)
        }
    }
    Item {
        anchors.fill: parent
        ColumnLayout {
            visible: !root.entry.id && !root.workspace.selected?.id && !root.workspace.loading
            width: Math.min(360, parent.width - 48)
            anchors.centerIn: parent
            spacing: 14
            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                implicitWidth: 70; implicitHeight: 70; radius: 24; color: Theme.shade
                Glyph { anchors.centerIn: parent; width: 38; name: root.searchText ? "search" : "wave"; color: Theme.accent }
            }
            Type {
                Layout.alignment: Qt.AlignHCenter; size: 22; strong: true
                text: root.searchText ? "No matches" : !root.host.selectedMic ? "Choose a microphone" : root.host.status.state==="Starting" ? "Starting mic…" : root.host.status.recording ? "Recording…" : root.needsProvider ? "Check provider access" : "Ready when you are"
            }
            Info {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                size: 15
                text: root.searchText ? "Try another word or model." :
                      !root.host.selectedMic ? "Connect a microphone or enable one in Settings → Dictation." :
                      root.host.status.state==="Starting" ? "Wait for the microphone before speaking." :
                      root.host.status.recording ? (root.host.config.keepAudio && root.host.config.keepCanceledAudio!==false ?
                          "Choose Stop to transcribe or Cancel to save just the audio." :
                          "Choose Stop to finish or Cancel to discard this recording.") :
                      root.needsProvider ? "Choose a provider and model for dictation in Settings." :
                      root.guide.key ? root.guide.text :
                      root.host.config.showDictate ? "Choose Dictate, or assign a shortcut in Settings." :
                      "Assign a shortcut in Settings to start dictating."
            }
            Tap {
                Layout.alignment:Qt.AlignHCenter; visible:!root.searchText && !root.host.status.busy
                readonly property bool checkPaste: Guide.delivery(root.host.config)==="paste" && !root.host.input.ready
                text: !root.host.selectedMic ? "Check microphone" : root.needsProvider ? "Connect provider" :
                      !root.guide.key ? "Set shortcut" : checkPaste ? "Check paste access" : "Try dictation"
                onClicked: {
                    if (!root.host.selectedMic) root.host.configurePage(0)
                    else if (root.needsProvider) root.host.configurePage(7)
                    else if (root.guide.key && checkPaste && root.host.input.backend==="macOS") root.host.checkMacPaste()
                    else if (!root.guide.key || checkPaste) root.host.configurePage(3)
                    else root.host.call("record",{command:root.guide.quick?"quick":"start"})
                }
            }
        }
        ColumnLayout {
            visible: !!root.entry.id
            enabled: root.entry.id===root.workspace.selected?.id
            opacity: enabled ? 1 : 0.65
            anchors.fill: parent
            anchors.margins: root.width < 650 ? 18 : 30
            spacing: 16
            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5
                    Type { Layout.fillWidth: true; size: 20; strong: true; text: root.entry.created ? Theme.date(root.entry.created) : "" }
                    Type { Layout.fillWidth: true; color: Theme.muted; size: 13; leadingIcon:root.audioOnly ? "mic" : Theme.providerIcon(root.entry.provider); text: root.audioOnly ? "Audio only" : root.entry.model ? Theme.provider(root.entry.provider) + "  ·  " + root.entry.model +
                        (root.entry.importedMode ? (root.entry.moved ? "  ·  Moved from Kolboo" : "  ·  From Kolboo") : "") : "" }
                }
                Tap {
                    id: audioMenu
                    visible: !!root.entry.audio && !root.processing
                    glyph: "folder-open"; tip: "Open recording"
                    onClicked: openRecording.open()
                    Popup {
                        id: openRecording
                        y:audioMenu.height+4; x:audioMenu.width-width
                        padding:6; margins:8; focus:true
                        background:Rectangle { color:Theme.paper; border.color:Theme.line; radius:10 }
                        contentItem: ColumnLayout {
                            spacing:2
                            Tap {
                                Layout.fillWidth:true; kind:"quiet"; glyph:"folder-open"; alignLeft:true
                                text: Qt.platform.os==="windows" ? "Show in Explorer" :
                                      Qt.platform.os==="osx" ? "Show in Finder" : "Show in folder"
                                onClicked:{ openRecording.close(); root.host.call("history.reveal",{id:root.entry.id}) }
                            }
                            Tap {
                                Layout.fillWidth:true; kind:"quiet"; glyph:"external-link"; alignLeft:true
                                text:"Open in default player"
                                onClicked:{ openRecording.close(); root.host.call("history.play",{id:root.entry.id}) }
                            }
                        }
                    }
                }
                Tap {
                    glyph: "save"; tip: "Export text"; enabled: !root.editing && !!root.shown
                    onClicked: root.host.exportAs("kol-" + root.entry.created + ".txt", root.shown)
                }
            }
            Loader {
                id: sound
                property bool removing: false
                Layout.fillWidth: true
                active: !!root.entry.audio && !removing
                visible: active
                sourceComponent: Player { host: root.host; audio: root.entry.audio || ""; seconds: (root.entry.bytes || 0) / 32000 }
            }
            Info {
                Layout.fillWidth: true
                visible: root.requesting || root.needsRetry || !!root.entry.error || root.processing
                color: root.needsRetry ? Theme.red : Theme.warn
                text: root.requesting ? "Waiting for the provider. Stay here to review the result." :
                      root.paused ? (root.entry.raw ? "Paused. Review the original below or choose an action above." :
                                     root.host.blocked?.issue==="WeakSignal" ? "Little speech detected. Review the audio before sending." :
                                     root.host.blocked?.failure==="NoSpeech" && root.entry.audio ?
                                     "No speech recognized. Play the recording to check the audio." :
                                     "Transcription paused. Retry uses the same recording.") :
                      root.processing ? (root.entry.status==="cleaning" ? "Cleaning up…" :
                      root.entry.status==="capturing" ? "Recording…" :
                      "Transcribing with " + Theme.provider(root.entry.provider) + "…") :
                      root.entry.error || "This recording was interrupted."
            }
            Rectangle {
                Layout.fillWidth: true; Layout.fillHeight: true
                color: Theme.paper; border.color: root.editing ? Theme.accent : Theme.line; radius: 14
                ColumnLayout {
                    anchors.fill: parent; anchors.margins: 18; spacing: 15
                    RowLayout {
                        Layout.fillWidth: true
                        visible: !!root.entry.keepText
                        Choice {
                            visible: !!(root.entry.edited || root.entry.cleaned)
                            enabled: !root.editing && !root.saving
                            model: root.entry.cleaned ? ["Latest","Original","Cleaned"] : ["Latest","Original"]
                            currentIndex: model.indexOf(root.version)
                            onActivated: index => root.version = model[index]
                            Layout.preferredWidth: 140
                        }
                        Type {
                            visible: !(root.entry.edited || root.entry.cleaned)
                            text: "Transcript"; strong: true; size: 15
                        }
                        Item { Layout.fillWidth: true }
                        Tap {
                            text: "Edit"; kind: "quiet"; glyph: "edit"; compact: true
                            visible: !root.editing && !root.oversized && root.entry.status === "completed" && root.version === "Latest"
                            enabled: !root.saving
                            onClicked: { root.editing = true; editor.forceActiveFocus() }
                        }
                        Tap {
                            text: "Copy"; glyph: "copy"; kind: "active"; compact: true
                            enabled: !!editor.text
                            onClicked: root.host.copy(editor.text)
                        }
                        Tap {
                            id:cancelEdit; text: "Cancel"; kind: "quiet"; compact: true; visible: root.editing
                            enabled: !root.saving
                            onClicked: { root.editing = false; editor.text = root.shown }
                        }
                        Tap {
                            id:saveEdit; text: "Save"; kind: "primary"; compact: true; visible: root.editing
                            enabled: !root.saving && !root.oversized && root.dirty && !!editor.text.trim()
                            onClicked: {
                                root.writing=true
                                root.host.call("history.edit", {id:root.entry.id, text:editor.text}, () => {
                                    if (root.detached) return
                                    root.writing=false
                                    root.editing=false
                                    root.reload(true)
                                    root.host.flash("Changes saved")
                                },()=>{ if (!root.detached) root.writing=false })
                            }
                        }
                    }
                    RowLayout {
                        visible:root.oversized
                        Info { Layout.fillWidth:true; text:root.editing ? "Draft exceeds the edit limit." : "Read-only. Export text to edit elsewhere." }
                        Tap { visible:root.editing; text:"Save text as…"; onClicked:root.host.exportAs("dictation.txt",editor.text) }
                    }
                    Tap {
                        visible:!!editor.selectedText.trim() && editor.selectedText.length<=128 && !editor.selectedText.includes("\n")
                        compact:true; text:"Remember spelling"
                        onClicked:{
                            const word=editor.selectedText.trim(), terms=root.host.config.vocabulary
                            if(terms.some(t=>t.word===word && !t.model)) root.host.flash("Already saved")
                            else root.host.save({vocabulary:terms.concat([{word,model:""}])},()=>root.host.flash("Saved under Names & spelling"))
                        }
                    }
                    ScrollView {
                        Layout.fillWidth: true; Layout.fillHeight: true
                        clip: true
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        Area {
                            id: editor
                            persistentSelection:true
                            framed: false
                            font.pixelSize: 16
                            readOnly: !root.editing || root.saving
                            placeholderText: root.audioOnly ? "Saved without transcription." : root.entry.keepText ? (root.paused || root.needsRetry ? "No transcript yet." : "Working…") : "No text saved for this recording."
                            rightPadding: 12
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                enabled: !root.editing && !root.host.status.busy && !root.requesting
                Tap {
                    visible: root.needsRetry && !!root.entry.audio && root.canRetry
                    glyph: Theme.providerIcon(root.host.config.provider)
                    text: "Retry with " + Theme.provider(root.host.config.provider)
                    tip: "Use " + root.host.config.model + " with current settings. Provider charges may apply."
                    kind: "primary"; onClicked: {
                        if(root.entry.retryUploads || root.entry.provider!==root.host.config.provider || root.entry.model!==root.host.config.model)
                            root.host.ask("Retry with current settings","Upload unfinished audio to "+Theme.provider(root.host.config.provider)+" · "+root.host.config.model+"? The original request may have been billed.",()=>root.retry(false,null,true))
                        else root.retry(false)
                    }
                }
                Tap {
                    visible: !!root.entry.audio && !root.needsRetry && root.canRetry && (root.audioOnly || root.width>650)
                    text: root.audioOnly ? "Transcribe" : "Transcribe again"; glyph:"retry"
                    tip: "Use " + Theme.provider(root.host.config.provider) + " · " + root.host.config.model + (root.audioOnly ? " to add text to this recording." : " and keep the original.")
                    kind: root.audioOnly ? "primary" : "normal"; onClicked: root.retry(true)
                }
                Tap { visible:!!root.entry.audio && root.host.config.keepText; glyph:Theme.providerIcon(root.host.config.provider); text:root.canRetry?"Model…":"Choose model…"; tip: Theme.provider(root.host.config.provider)+" · "+root.host.config.model; onClicked:picker.open() }
                Tap { visible:!!root.entry.audio && !root.host.config.keepText; text:"Enable text history"; onClicked:root.host.configurePage(5) }
                Tap { visible:!!root.host.config.featureCleanup && root.entry.status==="completed" && !!root.shown; glyph:"cleanup"; text:"Clean up again"; onClicked:root.clean() }
                Item { Layout.fillWidth: true }
                Tap {
                    glyph: root.entry.archived ? "archive-restore" : "archive"
                    tip: root.entry.archived ? "Restore dictation" : "Archive dictation"
                    enabled: !!root.entry.id && !root.processing && !root.writing
                    onClicked: {
                        const archived = !root.entry.archived
                        root.writing = true
                        root.host.call("history.archive", {id:root.entry.id, archived}, () => {
                            root.writing = false
                            root.leave()
                            root.recent = []
                            if (root.workspace.filters?.showArchived) {
                                root.entry = Object.assign({},root.entry,{archived})
                                root.reload(true)
                            } else {
                                root.workspace.open(null)
                                root.reload()
                            }
                            root.host.flash(archived ? "Archived · Find it in Filter transcripts" : "Dictation restored")
                        }, () => root.writing = false)
                    }
                }
                Tap {
                    glyph: "trash"; tip: "Delete dictation"; kind: "delete"
                    onClicked: {
                        const id = root.entry.id
                        const removeEntry = () => {
                            sound.removing = true
                            root.host.call("history.delete", {id,confirmed:true}, () => {
                                root.recent=[]
                                root.entry = {}
                                sound.removing = false
                                root.reload()
                                root.host.flash("Dictation deleted")
                            }, () => sound.removing = false)
                        }
                        if (!Library.confirmDictationDelete(root.entry)) {
                            removeEntry()
                            return
                        }
                        root.host.ask("Delete dictation", root.entry.moved
                            ? "Delete this transcript and its audio? If this is the last copy in Kol, the original moved from Kolboo will be deleted too. You can return it first in Data & privacy."
                            : "Permanently delete the saved audio and all text for this dictation?", removeEntry, true)
                    }
                }
            }
        }
    }
    onShownChanged: if (!editing) { editor.text = shown; editor.cursorPosition = 0 }
}
