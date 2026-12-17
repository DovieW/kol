pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ApplicationWindow {
    id: app
    required property var bridge
    title: "Kol"
    width: Math.min(1060, Screen.desktopAvailableWidth)
    height: Math.min(720, Screen.desktopAvailableHeight)
    minimumWidth: 760
    minimumHeight: 540
    color: Theme.canvas
    font.pixelSize: 14
    palette.window: Theme.paper
    palette.windowText: Theme.ink
    palette.base: Theme.paper
    palette.text: Theme.ink
    palette.button: Theme.hover
    palette.buttonText: Theme.ink
    palette.highlight: Theme.solid
    palette.highlightedText: "white"
    property var config: ({})
    property var status: ({})
    property var devices: []
    readonly property var defaultMic: devices.find(d => d.default)
    readonly property var selectedMic: config.device ? devices.find(d => d.id === config.device) : defaultMic
    readonly property string micLabel: selectedMic ? selectedMic.name : config.device ? "Disconnected" : "No microphone"
    readonly property var micOptions: ["System default" + (defaultMic ? " · " + defaultMic.name : "")].concat(devices.map(d => d.name))
    readonly property int micIndex: config.device ? devices.findIndex(d => d.id === config.device) : -1
    function selectMic(index) {
        if (index < 0 || index > devices.length) return
        save({device: index ? devices[index - 1].id : ""}, () => {
            flash(status.busy ? "Next recording · " + micLabel : "Microphone · " + micLabel)
        })
    }
    property var keys: ({})
    property var input: ({})
    property var catalog: []
    readonly property var models: {
        const out=catalog.filter(m=>!Theme.managed(m.provider))
        for(const id of Theme.forTask("transcribe").filter(id=>Theme.managed(id))){
            for(const model of Theme.options(id,"transcribe")){
                const old=catalog.find(m=>m.provider===Theme.accounts[id].kind && m.id===model)
                out.push(Object.assign({label:model,prompt:false,live:false},old || {},{provider:id,id:model}))
            }
        }
        return out
    }
    property var levels: ({})
    property string view: ""
    property string previous: "history"
    property string notice: ""
    readonly property var currentPage: body.item
    property string hint: ""
    property int seq: 1
    property var pending: ({})
    property var confirmAction: null
    property string exportText: ""
    signal refreshHistory()
    signal jobUpdate(var job)
    signal profileSaved()
    onActiveChanged: {
        if (active && input.backend === "macOS")
            call("paste.status",{},state => input = state)
    }
    Binding { target: Theme; property: "baseAccent"; value: app.config.accentColor || "#58a6ff" }
    Binding { target: Theme; property: "dark"; value: app.config.theme === "dark" || (app.config.theme !== "light" && app.bridge.systemDark) }
    function flash(message) {
        hint = message
        hintTimer.restart()
    }
    function ask(label, message, action, destructive=false) {
        confirmTitle.text = label
        confirmMessage.text = message
        accept.text = label
        accept.kind = destructive ? "delete" : "primary"
        confirmAction = action
        confirm.open()
    }
    function call(action, params={}, done=null, failed=null, quiet=false) {
        const id = seq++
        if (bridge.request(id, action, params)) pending[id] = {done, failed, quiet}
        else {
            notice = "Could not send this request. Check the input size and connection."
            if (failed) failed(notice)
        }
    }
    function setSnapshot(data) {
        status = data.state
        devices = data.devices
        Theme.writing = data.writing || []
        Theme.custom = data.settings.customProviders || []
        Theme.sources=data.settings
        catalog = data.models.concat(Theme.custom.filter(c=>c.speech).map(c=>({provider:c.id,id:c.speech,label:c.speech,prompt:false,live:false})))
        keys = data.shortcuts
        input = data.input
        config = data.settings
        notice = data.notice
    }
    function save(params, done=null) {
        call("settings.save", params, data => {
            setSnapshot(data)
            profileSaved()
            if (done) done()
        })
    }
    function copy(text) { bridge.copy(text); flash("Copied to clipboard") }
    function exportAs(name, text) {
        exportText = text
        exportDialog.currentFile = name
        exportDialog.open()
    }
    property string openingId: ""
    function switchTo(page, recordId="") {
        if (page?.startsWith("history:")) {
            recordId = page.substring(8)
            page = "history"
        }
        if (!page || (page === view && !recordId)) return
        const leaving = currentPage
        function go() {
            if (app.view === "history" || app.view === "transcribe" || app.view === "library") app.previous = app.view
            if (page === "history" && app.view === page) {
                app.currentPage.openRecording(recordId)
            } else if (page.startsWith("library:")) {
                app.view = "library"
                app.currentPage?.load(page.substring(8))
            } else {
                // Loader creates the destination synchronously. Let its first
                // list request select the requested item, even on a later page.
                app.openingId = recordId
                app.view = page
                app.openingId = ""
            }
        }
        if (leaving && leaving.dirty) ask("Discard edits", "Leave without saving your changes?", go, true)
        else go()
    }
    function present(page) {
        switchTo(config.onboarded ? page : "setup")
        if (visibility === Window.Minimized) showNormal()
        show()
        raise()
        requestActivate()
    }
    property bool closingNow: false
    function finish(quitApp) {
        function end() {
            if (quitApp) app.call("quit")
            else { app.closingNow = true; app.close() }
        }
        if (currentPage && currentPage.dirty) ask("Discard edits", "Close without saving your changes?", end, true)
        else end()
    }
    onClosing: event => {
        if (!closingNow && currentPage && currentPage.dirty) {
            event.accepted = false
            finish(false)
        }
    }
    Connections {
        target: app.bridge
        function onMessage(packet) {
            if (packet.id > 0) {
                const cb = app.pending[packet.id]
                delete app.pending[packet.id]
                if (!cb) return
                if (!packet.ok) {
                    if (!cb.quiet) app.notice = packet.error
                    if (cb.failed) cb.failed(packet.error)
                } else if (cb.done) cb.done(packet.data)
                return
            }
            const data = packet.data
            switch(packet.event) {
            case "status":
                app.status = data
                if (!data.recording) app.levels = {}
                break
            case "history": app.refreshHistory(); break
            case "settings": app.setSnapshot(data); break
            case "shortcuts": app.keys = data; break
            case "shortcuts.taken": app.flash("Already assigned to “" + data + "”. Clear it there first."); break
            case "devices": app.devices = data; break
            case "input": app.input = data; break
            case "levels": app.levels = data; break
            case "notice": app.notice = data; break
            case "show": app.present(data); break
            case "workbench": if (data.notice) app.notice = data.notice; app.jobUpdate(data); break
            case "quit": app.finish(true); break
            case "exit": Qt.quit(); break
            }
        }
    }
    Component.onCompleted: call("init", {}, data => {
        setSnapshot(data)
        present(config.onboarded ? (data.page || "history") : "setup")
    }, () => Qt.exit(1))
    Shortcut { sequences: [StandardKey.Close]; onActivated: app.close() }
    Shortcut { sequences: [StandardKey.Preferences]; enabled: app.config.onboarded === true; onActivated: app.switchTo("settings") }
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 68
            color: Theme.paper
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 25; anchors.rightMargin: 22; spacing: 9
                Rectangle {
                    implicitWidth: 31; implicitHeight: 31; radius: 10; color: Theme.solid
                    Glyph { name: "wave"; anchors.centerIn: parent; width: 20; color: "white"; thickness: 2.4 }
                }
                Type { text: "Kol"; size: 22; strong: true; font.letterSpacing: -0.7 }
                Item { Layout.preferredWidth: 16 }
                Repeater {
                    model: app.config.onboarded ? ["history","transcribe","library"] : []
                    Tap {
                        required property string modelData
                        text: modelData === "history" ? "Dictations" : modelData === "library" ? "Library" : "Files & YouTube"
                        glyph: modelData === "history" ? "clock" : modelData === "library" ? "library" : "file"
                        kind: app.view === modelData ? "active" : "quiet"
                        onClicked: app.switchTo(modelData)
                    }
                }
                Item { Layout.fillWidth: true }
                Choice {
                    id: micPicker
                    visible: app.config.onboarded === true
                    Layout.preferredWidth: Math.max(42, Math.min(200, app.width - (app.status.busy ? 920 : 800)))
                    Layout.minimumWidth: 42
                    Accessible.name: "Microphone · " + app.micLabel
                    model: app.micOptions
                    currentIndex: !app.config.device ? 0 : app.micIndex < 0 ? -1 : app.micIndex + 1
                    leftPadding: 32
                    displayText: width < 100 ? "" : app.micLabel
                    Glyph { name: "mic"; x: 9; anchors.verticalCenter: parent.verticalCenter; width: 17; color: Theme.accent }
                    popup.width: Math.max(width, 440)
                    popup.x: width - popup.width
                    hoverEnabled: true
                    ToolTip.visible: hovered && !down
                    ToolTip.text: (app.status.busy ? "Next recording · " : "Microphone · ") + currentText
                    onActivated: index => app.selectMic(index)
                }
                Type {
                    visible: !!app.status.busy
                    color: Theme.accent
                    text: app.status.recording ? Theme.duration(app.levels.ms / 1000) : app.status.state || ""
                    strong: true
                }
                Tap {
                    visible: !!app.status.busy
                    text: "Cancel"; kind: "quiet"
                    onClicked: app.call("record", {command:"cancel"})
                }
                Tap {
                    visible: app.config.onboarded === true && (!app.status.busy || !!app.status.recording)
                    text: app.status.recording ? "Stop" : "Dictate"
                    glyph: app.status.recording ? "stop" : "mic"
                    kind: "primary"
                    onClicked: app.call("record", {command:"toggle"})
                }
                Tap {
                    visible: app.config.onboarded === true
                    glyph: "settings"; tip: "Settings"
                    kind: app.view === "settings" ? "active" : "quiet"
                    onClicked: app.switchTo(app.view === "settings" ? app.previous : "settings")
                }
                Type { text: "First steps"; color: Theme.muted; visible: !app.config.onboarded }
            }
            Rectangle { width: parent.width; height: 1; color: Theme.line; anchors.bottom: parent.bottom }
        }
        Rectangle {
            Layout.fillWidth: true
            visible: app.notice !== ""
            implicitHeight: noticeRow.implicitHeight + 14
            color: Theme.shade
            RowLayout {
                id: noticeRow
                anchors.centerIn: parent
                width: parent.width - 48
                Info { text: app.notice; color: Theme.ink; Layout.fillWidth: true }
                Tap { glyph: "close"; compact: true; tip: "Dismiss"; kind: "quiet"; onClicked: { app.notice = ""; app.call("notice.clear") } }
            }
        }
        Loader {
            id: body
            Layout.fillHeight: true
            Layout.fillWidth: true
            sourceComponent: app.view === "history" ? history : app.view === "transcribe" ? workbench : app.view === "library" ? speechLibrary : app.view ? settings : null
        }
    }
    Component { id: speechLibrary; SpeechLibrary { host: app } }
    Component { id: history; History { host: app } }
    Component { id: settings; Preferences { host: app; setup: app.view === "setup" } }
    Component { id: workbench; Transcribe { host: app } }
    Popup {
        id: confirm
        anchors.centerIn: parent
        width: 400; padding: 24
        modal: true; focus: true
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.paper; radius: 15; border.color: Theme.line }
        contentItem: ColumnLayout {
            spacing: 14
            Type { id: confirmTitle; strong: true; size: 18 }
            Info { id: confirmMessage; Layout.fillWidth: true; size: 14; color: Theme.ink }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Tap { text: "Cancel"; onClicked: confirm.close() }
                Tap {
                    id: accept
                    onClicked: {
                        const action = app.confirmAction
                        app.confirmAction = null
                        confirm.close()
                        action()
                    }
                }
            }
        }
    }
    FileDialog {
        id: exportDialog
        title: "Export"
        fileMode: FileDialog.SaveFile
        onAccepted: {
            if (app.bridge.saveText(selectedFile, app.exportText)) app.flash("File saved")
            else app.notice = "Could not save the file. Check the destination."
            app.exportText = ""
        }
        onRejected: app.exportText = ""
    }
    Rectangle {
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        anchors.horizontalCenter: parent.horizontalCenter
        visible: app.hint.length > 0
        width: hintText.implicitWidth + 32; height: 38
        radius: 19; color: Theme.ink
        Type { id: hintText; anchors.centerIn: parent; text: app.hint; color: Theme.paper; strong: true; size: 13 }
    }
    Timer { id: hintTimer; interval: 2100; onTriggered: app.hint = "" }
}
