import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    required property var host
    property var rows: []
    property var entry: ({})
    property int offset: 0
    property bool editing: false
    property bool dirty: editing && editor.text !== entry.text
    property int queryId: 0
    property int detailId: 0
    property string version: "Latest"
    readonly property string shown: version === "Original" ? entry.raw || "" : version === "Cleaned" ? entry.cleaned || "" : entry.text || ""
    readonly property bool needsRetry: ["interrupted","failed"].includes(entry.status)
    readonly property string hint: host.keys.assigned?.toggle || ""
    function leaveEdit(action) {
        if (dirty) host.ask("Discard edits", "Leave without saving your transcript?", action, true)
        else action()
    }
    function choose(id) {
        if (id !== retryId) retryId = ""
        const token = ++detailId
        host.call("history.get", {id}, data => {
            if (token !== detailId || editing) return
            version = "Latest"
            entry = data
        })
    }
    function reload(keep=false, openingId="") {
        const token = ++queryId
        host.call("history.page", {offset,limit: 41,search: search.text}, items => {
            if (token !== queryId) return
            if (!items.length && offset) { offset = Math.max(0,offset - 40); reload(); return }
            rows = items
            if (editing) return
            if (openingId) { choose(openingId); return }
            if (!items.length) { detailId++; entry = {}; return }
            const selected = keep && items.slice(0,40).some(x => x.id === entry.id) ? entry.id : items[0].id
            choose(selected)
        })
    }
    property bool requesting: false
    property string retryId: ""
    function openRecording(id) {
        editing = false
        offset = 0
        search.clear()
        debounce.stop()
        reload(false, id)
    }
    function retry(newVersion) {
        if (requesting || host.status.busy) return
        requesting = true
        const id = entry.id
        const params = {id, provider:host.config.provider, model:host.config.model}
        host.call(newVersion ? "history.retranscribe" : "history.retryCurrent", params, result => {
            requesting = false
            retryId = typeof result === "string" ? result : ""
            openRecording(retryId)
        }, () => requesting = false)
    }
    Component.onCompleted: reload(false,host.openingId || "")
    Connections {
        target: root.host
        function onRefreshHistory() {
            root.reload(root.offset > 0 || search.text.length > 0, root.retryId)
            if (!root.host.status.busy) root.retryId = ""
        }
    }
    Timer { id: debounce; interval: 140; onTriggered: { root.offset = 0; root.reload() } }
    RowLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            color: Theme.paper
            Layout.preferredWidth: Math.min(340, Math.max(252,root.width * .32))
            Layout.fillHeight: true
            Rectangle { anchors.right: parent.right; height: parent.height; width: 1; color: Theme.line }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 15
                spacing: 12
                Field {
                    id: search
                    Layout.fillWidth: true
                    leftPadding: 38
                    rightPadding: 32
                    placeholderText: "Search dictations"
                    enabled: !root.editing
                    maximumLength: 256
                    onTextChanged: debounce.restart()
                    Glyph { name: "search"; x: 11; anchors.verticalCenter: parent.verticalCenter }
                    Tap { visible: !!search.text; compact: true; tip: "Clear search"; glyph: "close"; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter; kind: "quiet"; onClicked: search.clear() }
                }
                ListView {
                    id: list
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    model: root.rows.slice(0,40)
                    clip: true; spacing: 4
                    ScrollIndicator.vertical: ScrollIndicator {}
                    delegate: ItemDelegate {
                        id: cell
                        required property var modelData
                        readonly property bool selected: root.entry.id === modelData.id
                        readonly property bool issue: modelData.status === "interrupted" || modelData.status === "failed"
                        width: list.width
                        height: 96
                        padding: 13
                        hoverEnabled: true
                        onClicked: {
                            const id = modelData.id
                            if (!selected) root.leaveEdit(() => { root.editing = false; root.choose(id) })
                        }
                        background: Rectangle {
                            color: cell.selected ? Theme.shade : cell.hovered ? Theme.hover : "transparent"
                            radius: 11
                            border.width: cell.visualFocus ? 2 : 0
                            border.color: Theme.accent
                        }
                        contentItem: ColumnLayout {
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                Type { Layout.fillWidth: true; size: 12; strong: true; color: cell.selected ? Theme.accent : Theme.muted; text: Theme.date(cell.modelData.created) }
                                Type {
                                    size: 12
                                    color: cell.issue ? Theme.red : Theme.muted
                                    text: cell.issue ? cell.modelData.status : Theme.duration(cell.modelData.bytes / 32000)
                                }
                            }
                            Type {
                                Layout.fillWidth: true; Layout.fillHeight: true
                                text: (cell.modelData.preview || cell.modelData.error || (cell.modelData.status === "completed" ? "Audio only" : cell.modelData.status)).trim().replace(/\s+/g," ")
                                wrapMode: Text.Wrap; maximumLineCount: 2
                                verticalAlignment: Text.AlignTop
                                lineHeight: 1.2
                            }
                        }
                    }
                    Info { anchors.centerIn: parent; visible: !list.count; text: search.text ? "No results" : "No dictations yet" }
                }
                RowLayout {
                    visible: root.offset > 0 || root.rows.length > 40
                    Tap { compact: true; glyph: "back"; tip: "Newer"; enabled: root.offset > 0 && !root.editing; onClicked: { root.offset -= 40; root.reload() } }
                    Type { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; color: Theme.muted; text: (root.offset + 1) + "–" + (root.offset + Math.min(40,root.rows.length)) }
                    Tap { compact: true; glyph: "next"; tip: "Older"; enabled: root.rows.length > 40 && !root.editing; onClicked: { root.offset += 40; root.reload() } }
                }
            }
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            ColumnLayout {
                visible: !root.entry.id
                width: Math.min(360, parent.width - 48)
                anchors.centerIn: parent
                spacing: 14
                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 70; implicitHeight: 70; radius: 24; color: Theme.shade
                    Glyph { anchors.centerIn: parent; width: 38; thickness: 2; name: search.text ? "search" : "wave"; color: Theme.accent }
                }
                Type {
                    Layout.alignment: Qt.AlignHCenter; size: 22; strong: true
                    text: search.text ? "No matches" : "Ready when you are"
                }
                Info {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    size: 15
                    text: search.text ? "Try another word or model." : root.hint ? "Press " + root.hint + " to start talking. Press it again to paste into the app you’re using." : "Choose Dictate, or assign a shortcut in Settings."
                }
                Tap { Layout.alignment: Qt.AlignHCenter; visible: !search.text; text: "Transcribe a file"; glyph: "file"; onClicked: root.host.switchTo("transcribe") }
            }
            ColumnLayout {
                visible: !!root.entry.id
                anchors.fill: parent
                anchors.margins: root.width < 900 ? 18 : 30
                spacing: 16
                RowLayout {
                    Layout.fillWidth: true
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 5
                        Type { Layout.fillWidth: true; size: 20; strong: true; text: root.entry.created ? Theme.date(root.entry.created) : "" }
                        Type { Layout.fillWidth: true; color: Theme.muted; size: 13; text: root.entry.model ? Theme.provider(root.entry.provider) + "  ·  " + root.entry.model : "" }
                    }
                    Tap {
                        glyph: "save"; tip: "Export text"; enabled: !root.editing && !!root.shown
                        onClicked: root.host.exportAs("kol-" + root.entry.created + ".txt", root.shown)
                    }
                    Tap {
                        text: "Copy"; glyph: "copy"; kind: "active"
                        enabled: !!editor.text
                        onClicked: root.host.copy(editor.text)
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
                    visible: root.needsRetry || !!root.entry.error || !!root.retryId
                    color: root.needsRetry ? Theme.red : Theme.warn
                    text: root.retryId ? "Transcribing with " + Theme.provider(root.host.config.provider) + "…" : root.entry.error || "This recording was interrupted."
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
                                enabled: !root.editing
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
                                visible: !root.editing && root.entry.status === "completed" && root.version === "Latest"
                                onClicked: { root.editing = true; editor.forceActiveFocus() }
                            }
                            Tap {
                                text: "Cancel"; kind: "quiet"; compact: true; visible: root.editing
                                onClicked: { root.editing = false; editor.text = root.shown }
                            }
                            Tap {
                                text: "Save"; kind: "primary"; compact: true; visible: root.editing
                                enabled: root.dirty && !!editor.text.trim()
                                onClicked: root.host.call("history.edit", {id:root.entry.id, text:editor.text}, () => {
                                    root.editing = false
                                    root.reload(true)
                                    root.host.flash("Changes saved")
                                })
                            }
                        }
                        ScrollView {
                            Layout.fillWidth: true; Layout.fillHeight: true
                            clip: true
                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                            Area {
                                id: editor
                                framed: false
                                font.pixelSize: 16
                                readOnly: !root.editing
                                placeholderText: root.entry.keepText ? (root.needsRetry ? "No transcript yet." : "Working…") : "No text saved for this recording."
                                rightPadding: 12
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: !root.editing && !root.host.status.busy && !root.requesting
                    Tap {
                        visible: root.needsRetry && !!root.entry.audio
                        text: "Retry with " + Theme.provider(root.host.config.provider)
                        tip: "Use " + root.host.config.model + " with current settings. Provider charges may apply."
                        glyph: "retry"; kind: "primary"; onClicked: root.retry(false)
                    }
                    Tap {
                        visible: !!root.entry.audio && !root.needsRetry
                        text: "Transcribe again with " + Theme.provider(root.host.config.provider)
                        tip: "Use " + Theme.provider(root.host.config.provider) + " · " + root.host.config.model + " and keep the original."
                        kind: "normal"; onClicked: root.retry(true)
                    }
                    Item { Layout.fillWidth: true }
                    Tap {
                        glyph: "trash"; tip: "Delete dictation"; kind: "delete"
                        onClicked: {
                            const id = root.entry.id
                            root.host.ask("Delete dictation", "Permanently delete the saved audio and all text for this dictation?", () => {
                                sound.removing = true
                                root.host.call("history.delete", {id,confirmed:true}, () => {
                                    root.entry = {}
                                    sound.removing = false
                                    root.reload()
                                    root.host.flash("Dictation deleted")
                                }, () => sound.removing = false)
                            }, true)
                        }
                    }
                }
            }
        }
    }
    onShownChanged: if (!editing) { editor.text = shown; editor.cursorPosition = 0 }
}
