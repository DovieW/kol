pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
Panel {
    id: panel
    required property var host
    property bool expanded: false
    property bool working: false
    property var result: null
    property var picks: ({settings:true, shortcuts:true, words:true, history:false, audio:false})
    readonly property var options: Object.assign({folder: folder.text.trim()}, picks, {
        history: !!picks.history && !!host.config.keepText,
        audio: !!picks.audio && !!host.config.keepAudio
    })
    readonly property var labels: ({provider:"Provider",model:"Model",language:"Language",theme:"Theme",
        toggle:"Toggle recording",send:"Stop and send",open:"Open Kol",hold:"Hold to record",pasteLast:"Paste last"})
    onOptionsChanged: result = null
    Connections {
        target: panel.host
        function onProfileSaved() { panel.result = null }
    }
    function run(apply) {
        const args = {options:options}
        if (apply) args.token = result.token
        working = true
        host.call(apply ? "import.apply" : "import.preview",args,value => {
            working = false
            if (apply || args.options===options) result = value
            if (apply) host.flash("Import complete")
        }, () => { working = false; result = null })
    }
    function description() {
        if (!result) return ""
        const lines = []
        const changes = result.changes || {}
        for (const key in changes) lines.push((labels[key] || key) + ": " + changes[key])
        if (picks.words) lines.push((result.words || 0) + " new spelling hints")
        if (options.history || options.audio) {
            lines.push(result.entries + " new history entries · " + result.edits + " corrections")
            if (options.audio) lines.push(result.audioFiles + " audio files · " + (result.audioBytes / 1048576).toFixed(1) + " MiB")
            if (result.duplicates) lines.push(result.duplicates + " already present or repeated")
            if (result.missingAudio) lines.push(result.missingAudio + " unavailable or incompatible recordings")
            if (result.skipped) lines.push(result.skipped + " empty, unfinished or expired entries skipped")
        }
        if (result.unsupported) lines.push(result.unsupported + " incompatible or conflicting settings skipped")
        return lines.join("\n") || "No changes to import."
    }
    Setting {
        label: "Import from Kolboo"
        help: "Preview a local copy. Your original data stays in place."
        Tap { text: panel.expanded ? "Hide" : "Choose what to copy"; kind:"quiet"
            onClicked: panel.expanded = !panel.expanded }
    }
    ColumnLayout {
        visible: panel.expanded
        enabled: !panel.working && !panel.host.status.busy
        Layout.fillWidth: true; spacing: 10
        RowLayout {
            Layout.fillWidth: true
            Field { id: folder; Layout.fillWidth: true; placeholderText: "Default Kolboo data folder" }
            Tap { text: "Browse"; onClicked: directory.open() }
        }
        FolderDialog {
            id: directory
            title: "Choose Kolboo’s data folder"
            onAccepted: folder.text = panel.host.bridge.path(selectedFolder)
        }
        Repeater {
            model: [["settings","Dictation model, language and theme"],["shortcuts","Compatible shortcuts"],
                    ["words","Spelling hints"],["history","History text and corrections"],["audio","Recordings"]]
            delegate: Setting {
                id: choice
                required property var modelData
                readonly property string key: modelData[0]
                active: (key !== "history" || !!panel.host.config.keepText) && (key !== "audio" || !!panel.host.config.keepAudio)
                label: modelData[1]
                help: active ? "" : "Disabled by your history settings."
                Toggle {
                    checked: !!panel.picks[choice.key] && choice.active
                    onClicked: panel.picks = Object.assign({},panel.picks,{[choice.key]:checked})
                }
            }
        }
        Info {
            Layout.fillWidth: true
            text: "No accounts, credentials or request logs. Existing entries are skipped, so choose text and audio together if you want both. Your retention limits apply."
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: preview.implicitHeight + 28
            visible: !!panel.result
            color: Theme.line; radius: 10
            ColumnLayout {
                id: preview
                x: 14; y: 14; width: parent.width - 28; spacing: 6
                Type { strong: true; text: panel.result?.applied ? "Imported" : "Preview" }
                Info { Layout.fillWidth: true; text: panel.description(); color: Theme.ink }
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            Tap { text: panel.working ? "Working…" : "Preview"; onClicked: panel.run(false) }
            Tap {
                text: "Import"; kind:"primary"
                enabled: !!panel.result?.token && (!!panel.result?.entries || !!panel.result?.words || !!Object.keys(panel.result?.changes || {}).length)
                onClicked: panel.host.ask("Import","Copy the selected items into Kol? This applies the settings shown in the preview.", () => panel.run(true))
            }
        }
    }
}
