import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Item {
    id: root
    required property var work
    readonly property var info: work.detail
    readonly property var run: info.run
    readonly property var job: work.job
    readonly property bool busy: !!job || !!info.locked
    readonly property bool done: run.status === "completed"
    readonly property bool editable: done && info.content !== undefined
    property bool editing: false
    property bool saving: false
    readonly property bool renamed: nameField.text !== run.name
    readonly property bool dirty: renamed || (editing && editor.text !== info.content)
    readonly property bool oversized: editable && !work.host.bridge.fitsEdit(editor.text)
    property bool more: false
    property string format: "txt"
    Shortcut { sequences:[StandardKey.Save]; enabled:saveEdit.visible && saveEdit.enabled; onActivated:saveEdit.clicked() }
    function act(action, args={}, cb=null) {
        if (saving) return
        saving=action==="edit" || action==="rename"
        const id=run.id
        work.action(action, Object.assign({id},args), result=>{
            work.list()
            if (cb) cb(result)
            else work.show(id,()=>root.saving=false)
        },()=>root.saving=false)
    }
    function find(backward=false) {
        const needle = search.text.toLowerCase()
        if (!needle) return
        const haystack = editor.text.toLowerCase()
        const pos = backward ? editor.selectionStart - 1 : editor.selectionEnd
        let n = backward ? (pos < 0 ? -1 : haystack.lastIndexOf(needle, pos)) : haystack.indexOf(needle, pos)
        if (n < 0) n = backward ? haystack.lastIndexOf(needle) : haystack.indexOf(needle)
        if (n >= 0) editor.select(n,n+needle.length)
        else work.host.flash("No matches")
    }
    FileDialog {
        id: save
        fileMode: FileDialog.SaveFile
        title: "Export transcript"
        options: FileDialog.DontConfirmOverwrite
        defaultSuffix: root.format
        nameFilters: [root.format.toUpperCase() + " files (*." + root.format + ")"]
        onAccepted: root.work.host.exportTo(selectedFile, defaultSuffix, (target, replace) => {
            root.act("export",{confirmed:true,replace,format:root.format,output:target.path},()=>root.work.host.flash("Exported"))
        })
    }
    ColumnLayout {
        anchors.fill: parent; anchors.margins: root.width > 640 ? 25 : 16
        spacing: 12
        enabled:!root.saving
        RowLayout {
            Layout.fillWidth: true
            Type { text: root.run.name; size: 21; strong:true; Layout.fillWidth: true }
            Tap {
                visible: !root.busy
                kind: "quiet"; text: root.more ? "Less" : "Options"; glyph: "settings"
                enabled: !root.editing && !root.renamed
                onClicked: root.more = !root.more
            }
            Tap {
                visible: !!root.job; text: root.job?.pausing ? "Pausing…" : "Pause"
                enabled: !root.job?.pausing; onClicked: root.act("pause")
            }
            Tap {
                visible: !root.done && !root.busy
                text: root.run.status === "draft" ? "Start" : "Resume"
                enabled:!root.renamed
                kind:"primary"; onClicked: root.work.start(root.run.id,false)
            }
        }
        Type {
            Layout.fillWidth:true; color: Theme.muted; size:13
            leadingIcon: Theme.providerIcon(root.run.provider)
            text: Theme.provider(root.run.provider) + "  ·  " + root.run.model + "  ·  " + root.run.status + "  ·  " + root.info.source.title
        }
        ColumnLayout {
            visible: root.more
            Layout.fillWidth: true
            RowLayout {
                Layout.fillWidth: true
                Field { id: nameField; Layout.fillWidth:true; text:root.run.name; maximumLength:Math.max(160,root.run.name.length); Accessible.name:"Run name" }
                Tap { text:"Cancel"; visible:root.renamed; onClicked:nameField.text=Qt.binding(()=>root.run.name) }
                Tap { text:"Rename"; enabled:!!nameField.text.trim() && root.renamed; onClicked:root.act("rename",{name:nameField.text}) }
            }
            Flow {
                Layout.fillWidth:true; spacing: 6; enabled: !root.renamed
                Tap { compact:true; text: "Duplicate"; onClicked: root.act("duplicate", {}, data => root.work.show(data.id)) }
                Tap { compact:true; text: "Restart"; onClicked: root.work.start(root.run.id,true) }
                Tap { compact:true; text: "Delete"; kind:"delete"; onClicked: root.work.host.ask("Delete run", "Permanently remove this saved run, transcript and checkpoints? Your source file won’t be removed.",()=>{
                    root.act("delete",{confirmed:true},()=>root.work.workspace.refresh(false))
                },true) }
                Tap { compact:true; text: "Settings"; kind:"quiet"; onClicked: details.open() }
            }
        }
        Info {
            Layout.fillWidth:true; visible: !!root.run.error
            color:Theme.red; text: root.run.error || ""
            maximumLineCount: 4; elide:Text.ElideRight
        }
        Panel {
            visible: !root.done
            title: root.job?.message || (root.busy ? "Active in another session" : root.run.status === "draft" ? "Ready to start" : "Saved progress")
            Info {
                Layout.fillWidth: true
                readonly property var p: root.job || root.info.progress
                text: p.total ? p.completed + " / " + p.total + " chunks" + (p.eta ? " · About " + Theme.duration(p.eta) + " left" : "") : "No completed chunks yet."
            }
            ProgressBar { value: root.job?.fraction || root.info.progress.fraction; Layout.fillWidth:true }
        }
        Item { visible: !root.done; Layout.fillHeight: true }
        RowLayout {
            visible: root.editable
            Layout.fillWidth: true
            Field { id: search; Layout.fillWidth:true; placeholderText:"Find in transcript"; onAccepted:root.find() }
            Tap { tip:"Previous"; glyph:"back"; enabled:!!search.text; onClicked:root.find(true) }
            Tap { tip:"Next"; glyph:"next"; enabled:!!search.text; onClicked:root.find() }
            Tap { tip:"Copy transcript"; glyph:"copy"; onClicked:root.work.host.copy(editor.text) }
            Tap { visible: !root.editing && !root.oversized; tip:"Edit TXT"; glyph:"edit"; enabled: !root.more; onClicked:{ root.editing = true; editor.forceActiveFocus() } }
        }
        RowLayout {
            visible:root.oversized
            Info {
                Layout.fillWidth:true
                text:root.editing ? "This draft exceeds the edit limit. Save a copy or shorten it." :
                                   "Read-only. This transcript exceeds the edit limit. Export text to edit it elsewhere."
            }
            Tap { text:"Save text as…"; visible:root.editing; onClicked:root.work.host.exportAs("transcript.txt",editor.text) }
        }
        ScrollView {
            visible: root.done
            Layout.fillWidth:true; Layout.fillHeight:true
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Area {
                id: editor
                readOnly: !root.editing || root.saving
                text: root.info.content || ""
                placeholderText: root.info.tooLarge ? "Large transcript. Export TXT to view it." : "No saved transcript available."
            }
        }
        RowLayout {
            visible: root.done
            Layout.fillWidth: true
            Tap { visible: !root.editing; text: "Export text"; onClicked: { root.format = "txt"; save.open() } }
            Tap { visible: !root.editing; text: "Original JSON"; onClicked: { root.format = "json"; save.open() } }
            Item { visible: !root.editing; Layout.fillWidth:true }
            Tap { visible: !root.editing; text: "Compare"; enabled:root.editable; onClicked:root.work.choose("compare",root.run.id) }
            Info { Layout.fillWidth:true; visible:root.editing; text:"Only TXT changes. Original JSON is preserved." }
            Tap { visible: root.editing; text: "Cancel"; onClicked: { root.editing = false; editor.text = Qt.binding(()=>root.info.content || "") } }
            Tap {
                id:saveEdit; visible: root.editing; text: "Save"; kind: "primary"
                enabled: !root.oversized && !root.saving && root.dirty && !!editor.text.trim()
                onClicked:root.act("edit",{content:editor.text,revision:root.info.revision})
            }
        }
    }
    Popup {
        id: details
        enter: Appear {}
        anchors.centerIn:parent; width:parent.width-32; height:parent.height-32
        modal:true; focus:true; padding:20
        background: Rectangle { color:Theme.paper; radius:16; border.color:Theme.line }
        contentItem: ColumnLayout {
            RowLayout {
                Type { text: "Run settings"; strong:true; size:17; Layout.fillWidth:true }
                Tap { glyph:"close"; tip:"Close"; kind:"quiet"; onClicked:details.close() }
            }
            ScrollView {
                Layout.fillWidth:true; Layout.fillHeight:true
                clip:true
                Area { readOnly:true; text:root.work.host.bridge.pretty(root.run.settings) }
            }
        }
    }
}
