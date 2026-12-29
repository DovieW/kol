pragma ComponentBehavior: Bound
import QtQuick
import "ShortcutGuide.mjs" as Guide
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ApplicationWindow {
    id: app
    required property var bridge
    title: "Kol"
    width: Math.min(1060, Screen.desktopAvailableWidth)
    height: Math.min(720, Screen.desktopAvailableHeight)
    minimumWidth: Math.min(760, Screen.desktopAvailableWidth)
    minimumHeight: Math.min(540, Screen.desktopAvailableHeight)
    color: Theme.paper
    background:Rectangle {
        gradient: Gradient {
            GradientStop { position:0; color:Theme.canvas }
            GradientStop { position:Theme.backgroundStops.length===3?.5:1; color:Theme.canvasMid }
            GradientStop { position:1; color:Theme.canvasEnd }
        }
    }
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
    property var managedFeatures: ({})
    property var profileData: ({})
    function beforeProfileChange(action) {
        if (view === "settings") {
            if (currentPage.dirty) {
                flash("Finish or discard your edits before switching profiles.")
                return
            }
            currentPage.flush()
        }
        whenSaved(action)
    }
    property var status: ({})
    property var devices: []
    property var offlineMics: []
    property string liveMic: ""
    property var microphoneOrder: []
    property string automaticMic: ""
    function setDevices(data) {
        offlineMics = data.offlineMics || []
        devices = data.devices
        microphoneOrder = data.microphoneOrder || devices.map(d=>d.id)
        automaticMic = data.automaticMic ?? microphoneOrder[0] ?? ""
    }
    function micName(device) {
        return config.microphones?.find(d=>d.id===device.id)?.name || device.name
    }
    readonly property var enabledMics: devices.filter(d=>!config.microphones?.some(m=>m.id===d.id && !m.enabled))
    readonly property var selectedMic: devices.find(d=>d.id===(liveMic || microphoneOrder[0]))
    readonly property string micLabel: selectedMic ? micName(selectedMic) : config.device ? "Disconnected" : "No microphone"
    function micUsage(device) {
        const count = device?.uses || 0
        return count + (count === 1 ? " use" : " uses")
    }
    readonly property var micOptions: ["Automatic"].concat(enabledMics.map(d=>micName(d)))
    readonly property var defaultMic: !config.device && liveMic ? selectedMic : devices.find(d=>d.id===automaticMic)
    readonly property var micCounts: [defaultMic ? micUsage(defaultMic) : ""]
        .concat(enabledMics.map(d=>micUsage(d)))
    readonly property int micIndex: config.device ? enabledMics.findIndex(d=>d.id===config.device) : -1
    function findMic() { micFinder.openForTest() }
    MicFinder {
        id:micFinder
        host:app
        onOpened:if (app.bridge.micSetupShown) app.bridge.micSetupShown()
    }
    function selectMic(index) {
        if (index < 0 || index > enabledMics.length) return
        const device=index ? enabledMics[index - 1] : null
        const name=device ? micName(device) : "Automatic"
        save({device:device?.id || ""}, ()=>flash((status.recording ? "Next recording · " : "Microphone · ") + name))
    }
    property var formatReport: ({})
    property var importProgress: ({})
    property var checkedKeys: ({})
    property var fileJobs:[]
    property var keys: ({})
    signal shortcutCaptured(string combo)
    property var input: ({})
    property bool imageCapable:false
    property var appearanceDefaults: ({})
    property var overlayInitial: ({})
    property bool systemReducedMotion: false
    property string defaultPasteMode:"standard"
    property bool needsPasteAccess: false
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
    property var meeting: ({})
    property var meetingLevels: ({})
    property string liveCaption: ""
    readonly property bool inMeeting: !!meeting.recording
    signal meetingLine(var line)
    signal meetingPicture(var picture)
    function setMeeting(state) {
        if (!state.recording || state.id!==meeting.id) {
            meetingLevels={}
            liveCaption=""
        }
        meeting=state
    }
    function muteMeeting(computer) {
        call("meeting.mute",{id:meeting.id,computer,muted:computer?!meeting.computerMuted:!meeting.muted})
    }
    property bool capturingScreen: false
    function takePicture() {
        if (!inMeeting || capturingScreen || config.featureScreenshots===false) return
        capturingScreen=true
        call("meeting.screenshot",{id:meeting.id},()=>{
            capturingScreen=false
            flash("Screenshot saved to this meeting")
        },()=>{capturingScreen=false})
    }
    property var mini: null
    function updateMini() {
        if (inMeeting && visibility===Window.Minimized && config.meetingMini) {
            if (!mini) mini=miniWindow.createObject(app)
            if (mini && !mini.hidden) mini.present()
        } else if (mini) {
            mini.hide()
            mini.hidden=false
            if (!inMeeting) { mini.destroy(); mini=null }
        }
    }
    Component { id:miniWindow; MeetingMini { host:app } }
    onVisibilityChanged: Qt.callLater(app.updateMini)
    onInMeetingChanged: Qt.callLater(app.updateMini)
    property string view: ""
    property var libraryState: ({})
    property var opening: null
    readonly property bool allowFiles: !!config.featureFiles
    readonly property bool allowYouTube: !!config.featureYouTube
    readonly property bool showNew: config.onboarded===true
    readonly property var blocked: status.jobs?.[0]?.state==="NeedsAttention" ? status.jobs[0] : null
    readonly property bool retryInEditor: blocked?.issue === "Paste" || blocked?.issue === "Enter"
    property bool accessDismissed:false
    property int settingsPage: 0
    property var settingsJump: null
    SettingHighlight { id:profileGlow; parent:app.contentItem }
    function highlightProfile() { profileGlow.show(topProfile) }
    function checkMacPaste() { Guide.checkMacPaste(app) }
    function configurePage(index,result=null) {
        if (view==="settings") { currentPage.setSection(index,result); return }
        settingsPage = index
        settingsJump = result
        switchTo("settings")
    }
    readonly property bool copyOnly: config.plasmaPaste === "copy"
    readonly property string delivery: Guide.delivery(config)
    property string notice: ""
    readonly property var currentPage: view==="library" ? library.item : body.item
    property string hint: ""
    property int seq: 1
    property var pending: ({})
    property var afterSave: null
    function whenSaved(action) {
        if (Object.values(pending).some(cb => cb.write)) afterSave = action
        else { afterSave = null; action() }
    }
    property var confirmAction: null
    property string exportText: ""
    signal refreshHistory()
    signal jobUpdate(var job)
    signal profileSaved()
    onActiveChanged: {
        if (bridge) call("window.active",{active},null,null,true)
        if (active && input.backend === "macOS")
            call("paste.status",{},state => input = state)
    }
    Binding { target: Theme; property: "baseAccent"; value: (app.config.accentColor || "#48bc78").split(",")[0] }
    Binding { target: Theme; property: "animate"; value: !app.systemReducedMotion }
    Binding { target: Theme; property: "dark"; value: app.config.colorsLinked===false && !!app.config.backgroundColor ?
        Theme.luminance(Qt.color(app.config.backgroundColor.split(",")[0]))<.24 :
        app.config.theme==="dark" || (app.config.theme!=="light" && app.bridge.systemDark) }
    function flash(message) {
        hint = message
        hintTimer.restart()
    }
    function ask(label, message, action, destructive=false) {
        confirmTitle.text = label
        confirmMessage.text = message
        confirmScroll.contentItem.contentY = 0
        accept.text = label
        accept.kind = destructive ? "delete" : "primary"
        confirmAction = action
        confirm.open()
    }
    function call(action, params={}, done=null, failed=null, quiet=false) {
        const id = seq++
        pending[id] = {done, failed, quiet, write:action==="settings.save"}
        // A local send failure must cancel deferred navigation just like a
        // server rejection, even if flush() triggered the write in this turn.
        if (!bridge.request(id, action, params))
            Qt.callLater(()=>app.reply({id,ok:false,error:"Could not send this request. Check the input size and connection."}))
    }
    function reply(packet) {
        const cb = pending[packet.id]
        delete pending[packet.id]
        if (!cb) return
        if (!packet.ok) {
            if (cb.write) afterSave=null
            if (!cb.quiet) notice = packet.error
            if (cb.failed) cb.failed(packet.error)
        } else if (cb.done) cb.done(packet.data)
        if (cb.write && afterSave) whenSaved(afterSave)
    }
    function setSnapshot(data) {
        managedFeatures = data.managedFeatures || {}
        Theme.modsInstalled = !!data.modsInstalled
        if (!Theme.modsInstalled) Theme.accounts = ({})
        importProgress = data.importProgress || {}
        status = data.state
        setMeeting(data.meeting || {})
        liveMic = data.activeMic || ""
        fileJobs = data.fileJobs || []
        setDevices(data)
        Theme.writing = data.writing || []
        Theme.custom = (data.settings.customProviders || []).filter(row => data.settings.featureMods !== false || row.source !== "mods")
        Theme.sources=data.settings
        catalog = data.models.concat(Theme.speechCatalog())
        keys = data.shortcuts
        input = data.input
        imageCapable=!!data.imageCapable
        appearanceDefaults=data.appearanceDefaults || {}
        overlayInitial=data.overlayInitial || {}
        systemReducedMotion=!!data.systemReducedMotion
        defaultPasteMode=data.defaultPasteMode || "standard"
        needsPasteAccess=data.needsPasteAccess ?? (data.settings.paste && data.settings.plasmaPaste!=="copy")
        profileData = {sources:data.profileSources, profileKeys:data.profileKeys, cleanupKeys:data.cleanupKeys,
                       overlayKeys:data.overlayKeys, loadingKeys:data.loadingKeys, overlayDefaults:data.overlayDefaults}
        config = data.settings
        notice = data.notice
        if (view==="meeting" && !config.featureMeetings && !inMeeting && currentPage &&
                !currentPage.busy && !currentPage.dirty && !currentPage.needsSave) switchTo("library")
    }
    function save(params, done=null, failed=null) {
        const patch = Object.assign({profileScope:config.activeProfile || ""}, params)
        call("settings.save", patch, data => {
            setSnapshot(data)
            profileSaved()
            if (done) done()
        },failed)
    }
    function resolve(action) {
        if (blocked) call("queue.resolve",{id:blocked.id,action})
    }
    function copy(text) { bridge.copy(text); flash("Copied to clipboard") }
    function exportTo(file, suffix, save) {
        const target = bridge.exportTarget(file, suffix)
        if (!target.path) {
            notice = "Choose a local file to export."
            return
        }
        if (target.exists)
            ask("Replace file", "Replace the existing file at " + target.path + "?", () => save(target, true), true)
        else save(target, false)
    }
    function exportAs(name, text) {
        exportText = text
        exportDialog.defaultSuffix = name.includes(".") ? name.split(".").pop() : "txt"
        exportDialog.nameFilters = [exportDialog.defaultSuffix.toUpperCase() + " files (*." + exportDialog.defaultSuffix + ")"]
        exportDialog.selectedFile = bridge.suggestedFile(name)
        exportDialog.open()
    }
    function switchTo(page) {
        if (!page) return
        if (view==="library" && currentPage?.locked) {
            flash("Wait for the current request to finish.")
            return
        }
        if (!config.onboarded) page="setup"
        if (page==="transcribe") page=allowFiles ? "file" : "youtube"
        let item=null
        if (page.startsWith("history:")) item={source:"history",id:page.substring(8)}
        else if ((page.startsWith("file:") && allowFiles) || (page.startsWith("youtube:") && allowYouTube))
            item={source:page.split(":")[0], id:page.substring(page.indexOf(":")+1)}
        else if (page.startsWith("library:") && config.featureShared) {
            const parts = page.split(":")
            item={source:"shared",id:parts[1]}
            if (parts[2]) item.scope=parts[2]
        }
        else if ((page==="file" && allowFiles) || (page==="youtube" && allowYouTube)) item={source:page,id:""}
        const meetingPage=config.featureMeetings && (page==="meeting" || page.startsWith("meeting:"))
        if (meetingPage) item={source:"meeting",id:page.startsWith("meeting:")?page.slice(8):""}
        const destination=meetingPage ? "meeting" : ["setup","settings","stats"].includes(page) ? page : "library"
        if (view==="meeting") {
            if (meetingPage && currentPage.meetingId===item.id) return
            if (inMeeting || currentPage.busy) { flash("Pause or finish the meeting first."); return }
            if (currentPage.needsSave) { currentPage.flush(()=>app.switchTo(page)); return }
        }
        if (destination===view) {
            if (meetingPage) currentPage.openMeeting(item.id)
            else if (item?.id) currentPage.activate(item)
            else if (item) currentPage.create(item.source)
            return
        }
        function go() {
            if (app.view==="library") app.currentPage.remember()
            if (app.view==="settings") app.currentPage.flush()
            app.whenSaved(()=>{
                app.opening=item
                const returning=destination==="library" && !!library.item
                app.view=destination
                if (returning && item) {
                    if (item.id) library.item.activate(item)
                    else library.item.create(item.source)
                }
                app.opening=null
            })
        }
        if (currentPage?.dirty) ask("Discard edits","Leave without saving your changes?",go,true)
        else go()
    }
    function present(page) {
        if (config.onboarded && page === "providers") {
            configurePage(7)
        } else if (config.onboarded && config.featureRules && config.featureBrowser!==false && page?.startsWith("siteRules:")) {
            configurePage(6,{page:6,expand:"sites",anchor:"New site rule",address:page.slice(10)})
        } else if (config.onboarded && config.featureRules && page==="appRules") {
            configurePage(6)
        } else switchTo(config.onboarded ? page : "setup")
        bridge.presentLibrary(app)
    }
    property bool closingNow: false
    function finish(quitApp) {
        if (inMeeting) {
            if (quitApp) flash("Pause or finish the meeting before quitting.")
            else showMinimized()
            return
        }
        if (view==="meeting") {
            if (currentPage.busy) { flash("Wait for the meeting to save."); return }
            if (currentPage.needsSave) { currentPage.flush(()=>app.finish(quitApp)); return }
        }
        if (view==="library" && currentPage?.locked) {
            flash("Wait for the current request to finish.")
            return
        }
        if (view==="settings") currentPage.flush()
        function end() {
            app.whenSaved(()=>{
                if (quitApp) app.call("quit")
                else { app.closingNow = true; Qt.callLater(() => app.close()) }
            })
        }
        if (currentPage && currentPage.dirty) ask("Discard edits", "Close without saving your changes?", end, true)
        else end()
    }
    onClosing: event => {
        const quitOnClose = config.closeToTray === false
        if (!closingNow && (quitOnClose || view==="meeting" || view==="settings" || (view==="library" && currentPage?.locked) || currentPage?.dirty || Object.values(pending).some(cb=>cb.write))) {
            event.accepted = false
            finish(quitOnClose)
        }
    }
    Connections {
        target: app.bridge
        function onMessage(packet) {
            if (packet.id > 0) { app.reply(packet); return }
            const data = packet.data
            switch(packet.event) {
            case "status":
                app.status = data
                if (data.pasteStatus?.backend === "macOS" && app.input.ready !== data.pasteStatus.ready)
                    app.input = data.pasteStatus
                if (!data.recording) { app.levels = {}; app.liveMic = "" }
                break
            case "session.away": micFinder.reset(); micFinder.close(); break
            case "test.formats": app.formatReport=data; break
            case "import.progress": app.importProgress=data; break
            case "history": app.refreshHistory(); break
            case "settings":
                app.setSnapshot(data)
                if (app.view==="setup" && app.config.onboarded) app.switchTo("library")
                break
            case "shortcuts": app.keys = data; break
            case "shortcuts.taken": app.shortcutCaptured(data); break
            case "devices": app.setDevices(data); break
            case "microphone": app.liveMic=data; break
            case "input": app.input = data; break
            case "levels": app.levels = data; break
            case "meeting.status": app.setMeeting(data); break
            case "meeting.levels": if (data.id===app.meeting.id) app.meetingLevels=data; break
            case "meeting.line": app.meetingLine(data); break
            case "meeting.picture": app.meetingPicture(data); break
            case "meeting.preview": if (data.id===app.meeting.id) app.liveCaption=data.text; break
            case "notice": app.notice = data; break
            case "show": app.present(data); break
            case "workbench": app.fileJobs=data.jobs || []; if (data.notice) app.notice = data.notice; app.jobUpdate(data); break
            case "quit": app.finish(true); break
            case "exit": Qt.quit(); break
            }
        }
    }
    Component.onCompleted: call("init", {}, data => {
        setSnapshot(data)
        if (Theme.modsInstalled && config.onboarded && (Theme.managed(config.provider) || Theme.managed(config.cleanupProvider)))
            call("mods.status",{},result=>Theme.discover(result),null,true)
        present(config.onboarded ? (inMeeting ? "meeting:"+meeting.id : (data.page || "history")) : "setup")
        if (bridge.firstMicSetup && bridge.firstMicSetup() && !inMeeting && !status.recording)
            Qt.callLater(()=>micFinder.open())
    }, () => Qt.exit(1))
    Shortcut { sequences: [StandardKey.Close]; onActivated: app.close() }
    Shortcut { sequences: [StandardKey.Quit]; onActivated: app.finish(true) }
    Shortcut { sequences: [StandardKey.Preferences]; enabled: app.config.onboarded === true; onActivated: app.configurePage(0) }
    Shortcut { sequence:"Escape"; enabled:app.view==="stats" && !app.currentPage?.popupOpen && !confirm.visible; onActivated:app.switchTo("library") }
    Shortcut { sequence:"Escape"; enabled:app.view==="settings" && !confirm.visible && !app.currentPage?.popupOpen; onActivated:app.currentPage?.searching ? app.currentPage.clearSearch() : app.switchTo("library") }
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            Layout.fillWidth: true
            visible: app.view!=="meeting"
            implicitHeight: 60
            color: Theme.paper
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 18; anchors.rightMargin: 16; spacing: 8
                id: headerRow
                readonly property bool showBrand: !app.status.busy || app.width >= (app.fileJobs.length ? 1060 : 800)
                Tap {
                    visible:app.view==="settings" || app.view==="stats"
                    glyph:"back"; tip:"Back to transcripts"; kind:"quiet"
                    onClicked:app.switchTo("library")
                }
                Image {
                    id: logo
                    source:"qrc:/kol.svg"
                    sourceSize.width:64; sourceSize.height:64
                    Layout.preferredWidth:32; Layout.preferredHeight:32
                    visible:app.view!=="settings" && headerRow.showBrand
                    NumberAnimation {
                        target: logo; property: "scale"; from: 0.7; to: 1
                        duration: 320; easing.type: Easing.OutBack; easing.overshoot: 1.15
                        running: app.visible && logo.visible && Theme.animate
                    }
                }
                Type { visible:headerRow.showBrand; text:"Kol"; size:21; strong:true; font.letterSpacing:-.7 }
                Item { Layout.preferredWidth:10 }
                Tap {
                    id:newButton
                    visible:app.showNew
                    glyph:"plus"
                    text:"New"
                    compact:app.width<860
                    onClicked: createMenu.open()
                    Popup {
                        id:createMenu
                        enter: Appear {}
                        y:newButton.height+6
                        padding:6; focus:true
                        background:Rectangle { color:Theme.paper; border.color:Theme.line; radius:12 }
                        contentItem:ColumnLayout {
                            spacing:2
                            Tap {
                                text:"Quick transcribe"; glyph:"mic"; alignLeft:true; kind:"quiet"; Layout.fillWidth:true
                                tip:"Dictate without showing the recording overlay"
                                enabled:!!app.status.canStart
                                onClicked:{createMenu.close();app.call("record",{command:"quick"})}
                            }
                            Tap {
                                visible:!!app.config.featureMeetings
                                text:"Meeting"; glyph:"meeting"; alignLeft:true; kind:"quiet"; Layout.fillWidth:true
                                enabled:!app.status.busy
                                onClicked:{createMenu.close();app.switchTo("meeting")}
                            }
                            Tap {
                                visible:app.allowFiles
                                text:"Transcribe a file"; glyph:"file"; alignLeft:true; kind:"quiet"; Layout.fillWidth:true
                                onClicked:{createMenu.close();app.switchTo("file")}
                            }
                            Tap {
                                visible:app.allowYouTube
                                text:"YouTube link"; glyph:"video"; alignLeft:true; kind:"quiet"; Layout.fillWidth:true
                                onClicked:{createMenu.close();app.switchTo("youtube")}
                            }
                        }
                    }
                }
                Tap {
                    id:jobsButton
                    visible:app.fileJobs.length>0
                    compact:true; text:app.fileJobs.length+" active"
                    tip:"Show active transcriptions"
                    onClicked:jobsMenu.open()
                    Popup {
                        id:jobsMenu
                        enter: Appear {}
                        y:jobsButton.height+6; width:340
                        padding:8; focus:true
                        background:Rectangle { color:Theme.paper; border.color:Theme.line; radius:12 }
                        onVisibleChanged:if (visible && !app.fileJobs.length) close()
                        contentItem:ColumnLayout {
                            ListView {
                                Layout.fillWidth:true
                                Layout.preferredHeight:Math.min(app.height-165,Math.min(count,6)*54)
                                clip:true
                                model:app.fileJobs
                                onCountChanged:if (!count) jobsMenu.close()
                                ScrollIndicator.vertical:ScrollIndicator{}
                                delegate:ItemDelegate {
                                    id:jobButton
                                    required property var modelData
                                    width:ListView.view.width; height:54
                                    hoverEnabled:true
                                    contentItem:ColumnLayout {
                                        Type { Layout.fillWidth:true; strong:true; text:jobButton.modelData.name || "Untitled" }
                                        Type { Layout.fillWidth:true; size:12; color:Theme.muted
                                            text:jobButton.modelData.pausing ? "Pausing…" : jobButton.modelData.message || "Queued" }
                                    }
                                    background:Rectangle { radius:8; color:jobButton.hovered ? Theme.hover : "transparent" }
                                    onClicked:{ jobsMenu.close(); app.switchTo(modelData.kind+":"+modelData.id) }
                                }
                            }
                            Tap { text:"Pause all"; Layout.fillWidth:true; compact:true
                                onClicked:{ jobsMenu.close(); app.call("workbench.pauseAll") } }
                        }
                    }
                }
                Item { Layout.fillWidth: true }
                ProfilePicker {
                    id:topProfile
                    enabled:!app.status.importing
                    host:app; group:"profiles"
                    visible:app.config.onboarded === true
                    narrow:app.width < (app.status.busy || app.fileJobs.length ? 1110 : 844)
                }
                Choice {
                    id: micPicker
                    enabled: !app.status.importing
                    visible: app.config.onboarded === true && !(app.status.busy && app.fileJobs.length && app.width < 850)
                    Layout.fillWidth: true
                    Layout.preferredWidth: 268
                    Layout.maximumWidth: 268
                    Layout.minimumWidth: 62
                    Accessible.name: "Microphone · " + app.micLabel
                    model: app.micOptions.concat(["Find my microphone…"])
                    dividerBefore:app.micOptions.length
                    details: app.micCounts
                    currentIndex: !app.config.device ? 0 : app.micIndex < 0 ? -1 : app.micIndex + 1
                    leftPadding: 32
                    displayText: width < 100 ? "" : app.micLabel
                    Glyph { name: "mic"; x: 9; anchors.verticalCenter: parent.verticalCenter; width: 17; color: Theme.accent }
                    popup.width: Math.max(width, 440)
                    popup.x: width - popup.width
                    tip: app.status.recording ? "Recording with "+app.micLabel+". Changes apply to the next recording." :
                                  (app.config.device ? "Microphone · " : "Automatic · ")+app.micLabel
                    onActivated: index => {
                        if (index===app.micOptions.length) {
                            currentIndex=Qt.binding(()=>!app.config.device ? 0 : app.micIndex<0 ? -1 : app.micIndex+1)
                            app.findMic()
                        } else app.selectMic(index)
                    }
                }
                Tap {
                    visible: !!app.status.warm && !app.status.recording
                    text: app.width > 920 ? "Mic warm" : ""
                    glyph: "mic"
                    tip: "The microphone is still open. Click to release it now."
                    kind: "active"
                    onClicked: app.call("record",{command:"cool"})
                }
                Rectangle {
                    visible: !!app.status.busy || (app.config.onboarded === true && !!app.config.showDictate && !!app.status.canStart)
                    implicitWidth: transport.implicitWidth + 8
                    implicitHeight: transport.implicitHeight + 8
                    color: app.status.busy ? Theme.canvas : "transparent"
                    border.color: app.status.busy ? Theme.line : "transparent"
                    radius: 12
                    RowLayout {
                        id: transport
                        readonly property bool importing: !!app.status.importing
                        readonly property bool returning: app.importProgress.operation === "import.restore"
                        readonly property string progress: app.importProgress.stopping ? "Stopping…" :
                            (returning ? "Returning" : "Importing") + (app.importProgress.total > 1 ?
                                " " + Math.floor(app.importProgress.done * 100 / app.importProgress.total) + "%" : "")
                        anchors.centerIn: parent
                        spacing: 4
                        Type {
                            visible: !!app.status.busy
                            Layout.preferredWidth: transport.importing ? 118 : app.status.recording ? 76 : 105
                            Layout.minimumWidth: Layout.preferredWidth
                            Layout.maximumWidth: Layout.preferredWidth
                            horizontalAlignment: Text.AlignHCenter
                            color: Theme.accent
                            size: 13
                            text: transport.importing ? transport.progress :
                                  app.status.comparing ? "Testing…" :
                                  app.status.state === "Starting" ? "Starting…" :
                                  app.status.recording ? Theme.duration((app.levels.ms || 0) / 1000) :
                                  app.status.jobs?.length>1 ? app.status.jobs.length+" queued" :
                                  app.blocked ? "Paused" : app.status.state || ""
                            strong: true
                        }
                        Tap {
                            visible: transport.importing
                            text: "Stop"; glyph: "stop"; kind: "quiet"; compact: app.width<860
                            tip: (transport.returning ? "Stop returning recordings" : "Stop import") + ". Completed items will be kept."
                            enabled: !app.importProgress.stopping
                            onClicked: app.call("import.cancel")
                        }
                        Tap {
                            visible: !transport.importing && !!app.status.busy && (!app.status.test || !app.config.onboarded) && (!app.blocked || !!app.status.recording)
                            text: app.width<900 ? "" : "Cancel"
                            glyph:"close"; tip:app.status.test ? "Cancel microphone test" : "Cancel dictation"; kind: "quiet"; compact:app.width<860
                            property string targetId: ""
                            onPressed: targetId=app.status.id || ""
                            onCanceled: targetId=""
                            onClicked: {
                                app.call("record",{command:"cancel",dictationId:targetId || app.status.id})
                                targetId=""
                            }
                        }
                        Tap {
                            visible: app.config.onboarded === true && (!!app.status.recording || (!!app.config.showDictate && !!app.status.canStart))
                            compact:app.width<860
                            text: app.status.test ? "Stop test" :
                                  app.status.recording ? (app.status.route?.enter ? "Stop & send" : app.status.route?.delivery==="copy" ? "Stop & copy" : "Stop") : "Dictate"
                            glyph: app.status.recording ? "stop" : "mic"
                            kind: "primary"
                            // A shortcut can stop or replace the recording while the
                            // mouse is down. Keep the action the user actually pressed.
                            readonly property var controlAction: app.status.recording ?
                                {command:"stop",dictationId:app.status.id} : {command:"start"}
                            property var target: null
                            onPressed: target=controlAction
                            onCanceled: target=null
                            onClicked: {
                                app.call("record",target || controlAction)
                                target=null
                            }
                        }
                    }
                }
                Tap {
                    visible: app.config.onboarded === true
                    glyph: "chart-column"; tip: "Dictation stats"
                    kind: app.view === "stats" ? "active" : "quiet"
                    onClicked: app.switchTo(app.view === "stats" ? "library" : "stats")
                }
                Tap {
                    visible: app.config.onboarded === true
                    objectName: "headerSettings"
                    glyph: "settings"; tip: "Settings"
                    kind: app.view === "settings" ? "active" : "quiet"
                    onClicked: app.view === "settings" ? app.switchTo("library") : app.configurePage(0)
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
                Tap {
                    visible:/only silence|no speech|no audio received/i.test(app.notice)
                    text:"Find my microphone"; compact:true; onClicked:app.findMic()
                }
                Tap { glyph: "close"; compact: true; tip: "Dismiss"; kind: "quiet"; onClicked: { app.notice = ""; app.call("notice.clear") } }
            }
        }
        Info {
            visible: !!app.status.update?.belowMinimum
            Layout.fillWidth:true
            Layout.leftMargin:16; Layout.rightMargin:16
            text: "Your organization requests Kol " + (app.status.update?.minimum || "") + " or later. " +
                (app.status.update?.externallyManaged ? "Your software manager installs Kol updates." :
                 !app.status.update?.supported ? "Update your Linux package." :
                 app.status.update.eligible && app.status.update.auto ? "Kol will prioritize the next idle update." :
                 "Check update settings under Appearance.") + " You can keep dictating."
        }
        RowLayout {
            visible: !!app.status.organization?.pending
            Layout.fillWidth:true
            Layout.leftMargin:16; Layout.rightMargin:16
            Info {
                Layout.fillWidth:true
                text:"Waiting for organization settings · " + (app.status.organization?.pendingUrl || "") +
                    (app.status.organization?.error ? " · "+app.status.organization.error : "")
            }
            Tap { text:"Stop sharing health"; visible:!!app.status.organization?.sharing
                onClicked:app.call("stats.sharing",{enabled:false,provider:app.status.organization.reportingProvider}) }
            Tap { text:"Retry"; enabled:!app.status.organization?.checking; onClicked:app.call("organization.refresh") }
            Tap { visible:!app.status.organization?.enrollmentRequired; text:"Stop waiting"; onClicked:app.ask("Cancel enrollment","Stop checking for these organization settings?",()=>app.call("organization.cancelPending")) }
        }
        Rectangle {
            visible: !!app.blocked
            Layout.fillWidth:true; implicitHeight:recovery.implicitHeight+14
            color:Theme.paper
            RowLayout {
                id:recovery
                anchors.centerIn:parent; width:parent.width-36
                Info {
                    Layout.fillWidth:true
                    color:Theme.warn
                    text:(app.blocked?.message || "") + (app.retryInEditor ? " Focus your editor and click Retry on the recording bar." : "")
                }
                Tap {
                    visible:app.blocked?.issue==="WeakSignal" || app.blocked?.failure==="NoSpeech"
                    text:"Find my microphone"; compact:true
                    onClicked:app.findMic()
                }
                Tap {
                    visible:app.blocked?.failure==="MissingKey"
                    text:"AI providers"; compact:true
                    onClicked:app.configurePage(7)
                }
                Tap {
                    objectName:"changeSpeech"
                    visible:!!app.blocked?.canChangeSpeech
                    readonly property bool different:app.blocked?.missingProvider !== app.config.provider ||
                        !!app.blocked?.missingMods !== Theme.managed(app.config.provider || "")
                    text:different ? "Use " + Theme.provider(app.config.provider) : "Choose model"
                    compact:true; kind:"active"
                    onClicked:{
                        if (!different) { app.configurePage(0); return }
                        const args = {id:app.blocked.id,provider:app.config.provider,model:app.config.model,
                                      mods:Theme.managed(app.config.provider)}
                        app.ask("Retry with current model", "Send this recording to " +
                            Theme.provider(args.provider) + " · " + args.model +
                            (args.mods ? " via Desktop Mods" : "") +
                            "? Kol will resume delivery.", () => app.call("queue.changeSpeech",args))
                    }
                }
                Tap {
                    text:app.blocked?.issue==="WeakSignal" ? "Transcribe anyway" :
                         app.retryInEditor ? "Minimize Kol" :
                         app.blocked?.canChangeSpeech ? "Retry " + Theme.provider(app.blocked.missingProvider) :
                         app.blocked?.issue==="Clipboard" ? "Copy next" :
                         app.blocked?.hasImage && app.blocked?.issue==="Screenshot" ? "Use screenshot" : "Retry"
                    compact:true; kind:"active"
                    onClicked:app.retryInEditor ? app.showMinimized() : app.resolve("retry")
                }
                Tap { text:"Copy instead"; compact:true; visible:app.blocked?.issue==="Paste"; onClicked:app.resolve("copy") }
                Tap { text:"Continue without screenshot"; compact:true; visible:app.blocked?.issue==="Screenshot"; onClicked:app.resolve("omit") }
                Tap { text:"Use original"; compact:true; visible:app.blocked?.issue==="Cleanup"; onClicked:app.resolve("raw") }
                Tap { text:"Skip"; compact:true; onClicked:app.resolve("skip") }
            }
        }
        Rectangle {
            visible: app.view!=="meeting" && app.config.onboarded===true && app.delivery==="paste" && !app.accessDismissed &&
                     !app.input.ready && !app.input.pending &&
                     (app.input.backend==="Wayland" || (app.input.backend==="macOS" && app.view==="library" && !app.config.macPasteHintDismissed)) &&
                     (!app.blocked || !app.notice)
            Layout.fillWidth:true; implicitHeight:access.implicitHeight+14
            color:Theme.shade
            RowLayout {
                id:access
                anchors.centerIn:parent; width:parent.width-36
                readonly property bool mac: app.input.backend==="macOS"
                Info { Layout.fillWidth:true; color:Theme.ink; text:access.mac ? "Automatic paste is unavailable. You can still copy text from Kol." : "Allow keyboard and clipboard access to paste dictations at the cursor." }
                Tap { text:access.mac ? "Check access" : "Allow access"; compact:true; onClicked:access.mac ? app.checkMacPaste() : app.call("paste.grant") }
                Tap {
                    tip:access.mac ? "Dismiss · Check again in Settings → Shortcuts" : "Dismiss"
                    glyph:"close"; kind:"quiet"; compact:true
                    onClicked: {
                        if (access.mac) app.save({macPasteHintDismissed:true})
                        else app.accessDismissed=true
                    }
                }
            }
        }
        Loader {
            id: library
            Layout.fillHeight: true
            Layout.fillWidth: true
            visible: app.view==="library"
            active: false
            function syncView() {
                if (app.view==="library") active=true
                else if (!app.config.onboarded || item?.selected?.source!=="history") active=false
            }
            Component.onCompleted: syncView()
            Connections {
                target: app
                function onViewChanged() { library.syncView() }
            }
            sourceComponent: speechLibrary
        }
        Loader {
            id: body
            visible: app.view!=="library"
            Layout.fillHeight: true
            Layout.fillWidth: true
            sourceComponent: app.view === "stats" ? statsPage : app.view === "library" ? null : app.view === "meeting" ? meetingPage : app.view ? settings : null
        }
    }
    Component { id: meetingPage; MeetingPage { host:app } }
    Component { id: speechLibrary; SpeechLibrary { host: app } }
    Component { id: statsPage; Stats { host: app } }
    Component { id: settings; Preferences { host: app; setup: app.view === "setup" } }
    Popup {
        id: confirm
        enter: Appear {}
        onAboutToHide: app.confirmAction = null
        anchors.centerIn: parent
        width: Math.min(500,app.width-40); padding: 24
        modal: true; focus: true
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { color: Theme.paper; radius: 15; border.color: Theme.line }
        contentItem: ColumnLayout {
            spacing: 14
            Type { id: confirmTitle; strong: true; size: 18 }
            ScrollView {
                id: confirmScroll
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(confirmMessage.implicitHeight, Math.max(84, app.height-180))
                contentWidth: availableWidth
                contentHeight: confirmMessage.implicitHeight
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                Info { id: confirmMessage; width: confirmScroll.availableWidth-8; size: 14; color: Theme.ink }
            }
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
        options: FileDialog.DontConfirmOverwrite
        onAccepted: {
            const text = app.exportText
            app.exportText = ""
            app.exportTo(selectedFile, defaultSuffix, target => {
                if (app.bridge.saveText(target.url, text)) app.flash("File saved")
                else app.notice = "Could not save the file. Check the destination."
            })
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
