pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    required property var host
    property string meetingId: ""
    property var entry: ({})
    property var images: []
    property int version: 0
    property bool detached: false
    property bool pending: false
    property bool writing: false
    property bool changed: false
    property string saveError: ""
    property string loadError: ""
    property var afterWrite: null
    property bool showNotes: true
    property int fileIndex: 0
    property bool retryOnly: false
    readonly property var player: playback.item
    readonly property var file: entry.files?.[fileIndex] || ({})
    readonly property bool ready: !!entry.id
    readonly property bool busy: pending || transcript.saving
    readonly property bool dirty: transcript.dirty
    readonly property bool needsSave: writing || changed
    readonly property var session: meetingId && meetingId===host.meeting.id ? host.meeting : ({})
    readonly property bool recording: !!session.recording
    readonly property var tx: session.transcription || ({})
    readonly property bool transcribing: !!tx.active
    readonly property bool draft: entry.status==="draft"
    readonly property bool stopping: ["pausing","finishing"].includes(session.phase)
    readonly property bool computer: !!session.system && session.system!=="off"
    readonly property bool narrow: width<880
    readonly property real elapsed: recording ? (host.meetingLevels.bytes ?? session.bytes ?? 0)/32000 : entry.seconds || 0
    readonly property var device: host.devices.find(d=>d.id===session.mic)
    readonly property string titleText: draft ? "Draft" : entry.status==="completed" ? "Completed" : "Meeting"
    readonly property string statusText: (recording ? stopping ? "Saving…" : session.phase==="starting" ? "Starting mic…" :
        session.muted ? session.system==="on" && !session.computerMuted ? "Computer audio only" : "Muted" : "Recording" : titleText)
    function openMeeting(id) {
        meetingId=id
        entry={}
        images=[]
        fileIndex=0
        changed=false
        saveError=""
        if (meetingId) load(true)
    }
    function load(initial=false) {
        const id=meetingId
        if (!id || detached) return
        loadError=""
        host.call("meeting.detail",{id},data=>{
            if (detached || id!==page.meetingId) return
            populate(data,initial)
        }, error=>{
            if (!detached && id===page.meetingId) {
                if (!page.ready) loadError=error
                else host.flash(error)
            }
        },true)
    }
    function populate(data,initial) {
        meetingId=data.id
        entry=data
        images=Array.from(data.images || [])
        if (initial) {
            version=data.version || 0
            titleField.text=data.title
            notes.text=data.notes || ""
            changed=false
            saveError=""
        }
        if (initial || fileIndex>=(data.files?.length || 0) || data.status==="recording")
            fileIndex=0
    }
    function flag() {
        if (!ready) return
        changed=true
        autoSave.restart()
    }
    function flush(done) {
        autoSave.stop()
        if (done) afterWrite=done
        if (writing) return
        if (!changed || !ready) {
            const next=afterWrite
            afterWrite=null
            if (next) next()
            return
        }
        if (!titleField.text.trim() || notes.length>100000) {
            saveError=notes.length>100000 ? "Keep notes under 100,000 characters." : "Add a meeting title to save."
            afterWrite=null
            return
        }
        saveError=""
        changed=false
        writing=true
        host.call("meeting.edit",{id:meetingId,version,title:titleField.text.trim(),notes:notes.text}, saved=>{
            if (detached) return
            version=saved
            writing=false
            if (afterWrite) flush()
            else if (changed) autoSave.restart()
        }, error=>{
            writing=false
            changed=true
            afterWrite=null
            saveError=error
        },true)
    }
    function start(options) {
        const retry=retryOnly && ready
        pending=true
        if (!retry && player) player.stop()
        host.call(retry ? "meeting.retry":"meeting.start",options,data=>{
            if (detached) return
            pending=false
            optionsDialog.close()
            if (!retry) populate(data,!ready)
            else host.flash("Transcribing missing audio")
        },()=>pending=false)
    }
    function configure(retry) {
        flush(()=>{
            retryOnly=retry
            optionsForm.defaults()
            optionsDialog.open()
        })
    }
    function stop(finish) {
        pending=true
        host.call(finish?"meeting.finish":"meeting.pause",{id:meetingId},data=>{
            pending=false
            if (data?.id) populate(data,false)
        },()=>pending=false)
        flush()
    }
    function discard() {
        const label=draft ? "Discard draft" : "Delete meeting"
        host.ask(label,"Permanently delete this meeting, including all recordings, notes, captions and screenshots?",()=>{
            if (player) player.stop()
            pending=true
            autoSave.stop()
            host.call("meeting.delete",{id:meetingId,confirmed:true},()=>{
                pending=false
                changed=false
                host.switchTo("library")
            },()=>pending=false)
        },true)
    }
    function playAt(part,position) {
        const index=entry.files?.findIndex(f=>f.part===part)
        if (index<0 || !entry.files[index]?.url) { host.flash("Audio unavailable"); return }
        fileIndex=index
        Qt.callLater(()=>{
            if (player) {
                player.seek((position-page.file.base)/page.file.bytes)
                player.play()
            }
        })
    }
    Timer { id:autoSave; interval:450; onTriggered:page.flush() }
    Timer {
        id:refresh; interval:45
        onTriggered:if (!page.detached && !page.recording && page.ready) page.load()
    }
    onRecordingChanged: if (!recording && ready) refresh.restart()
    onTranscribingChanged: if (!transcribing && ready) refresh.restart()
    Component.onCompleted:openMeeting(host.opening?.id || "")
    Component.onDestruction:detached=true
    Shortcut { sequences:[StandardKey.Save]; enabled:page.ready && !optionsDialog.visible; onActivated:page.flush() }
    Connections {
        target:page.host
        function onMeetingPicture(data) {
            if (data.id===page.meetingId) page.images=page.images.concat([data.photo])
        }
    }
    Loader {
        anchors.fill:parent
        active:!page.meetingId
        sourceComponent:Component {
            FocusScroll {
                id:newMeeting
                contentWidth:availableWidth
                contentHeight:setup.implicitHeight+48; clip:true
                ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
                Panel {
                    id:setup
                    width:Math.min(624,newMeeting.availableWidth-44)
                    x:(newMeeting.availableWidth-width)/2
                    y:Math.max(24,(newMeeting.availableHeight-height)/2)
                    MeetingSetup {
                        host:page.host; entry:page.entry; pending:page.pending
                        Layout.fillWidth:true
                        onStart:options=>page.start(options)
                        onCancel:page.host.switchTo("library")
                    }
                }
            }
        }
    }
    ColumnLayout {
        anchors.centerIn:parent
        width:Math.min(420,parent.width-48); spacing:16
        visible:!!page.meetingId && !page.ready
        Type {
            Layout.fillWidth:true
            text:page.loadError || "Opening meeting…"
            horizontalAlignment:Text.AlignHCenter; wrapMode:Text.Wrap
        }
        RowLayout {
            Layout.alignment:Qt.AlignHCenter
            visible:!!page.loadError
            Tap { visible:!page.recording; text:"Back to library"; glyph:"back"; onClicked:page.host.switchTo("library") }
            Tap { text:"Try again"; glyph:"refresh-cw"; kind:"active"; onClicked:page.load(true) }
        }
    }
    ColumnLayout {
        anchors.fill:parent
        visible:page.ready; spacing:0
        Rectangle {
            Layout.fillWidth:true; implicitHeight:66; color:Theme.paper
            RowLayout {
                anchors.fill:parent; anchors.leftMargin:16; anchors.rightMargin:16; spacing:10
                Tap {
                    glyph:page.recording ? "minimize-2" : "back"; kind:"quiet"
                    tip:page.recording ? "Minimize and keep recording" : "Back to library"
                    onClicked:page.recording ? page.host.showMinimized() : page.host.switchTo("library")
                }
                Field {
                    id:titleField
                    Accessible.name:"Meeting name"; maximumLength:160
                    font.pixelSize:17; font.weight:Font.DemiBold
                    Layout.fillWidth:true
                    onTextEdited:page.flag()
                    onEditingFinished:if (page.changed) page.flush()
                    background:Rectangle {
                        color:titleField.activeFocus ? Theme.canvas : "transparent"
                        radius:8; border.color:titleField.activeFocus ? Theme.accent : "transparent"
                    }
                }
                Type {
                    leadingIcon:page.saveError?"circle-alert":page.needsSave?"":"check"
                    size:12; color:page.saveError ? Theme.red : Theme.muted
                    text:page.saveError ? "Unsaved" : page.needsSave ? "Saving…" : "Saved"
                }
                Rectangle { implicitWidth:1; implicitHeight:23; color:Theme.line }
                Tap {
                    text:"Notes"; glyph:"file-text"; kind:page.showNotes?"active":"quiet"; compact:true
                    onClicked:page.showNotes=!page.showNotes
                }
                Tap {
                    visible:!page.recording; enabled:!page.busy && !page.writing && !page.transcribing
                    glyph:"trash"; kind:"delete"; tip:page.draft ? "Discard draft" : "Delete meeting"
                    onClicked:page.discard()
                }
            }
            Rectangle { width:parent.width; height:1; color:Theme.line; anchors.bottom:parent.bottom }
        }
        RowLayout {
            visible:!!issue.text
            Layout.leftMargin:20; Layout.rightMargin:20; Layout.topMargin:8; Layout.fillWidth:true
            Info {
                id:issue
                Layout.fillWidth:true; color:Theme.warn
                text:[page.saveError,page.session.issue || page.entry.warning,page.session.systemIssue,
                    page.tx.reconnecting ? "Connection lost. Kol will retry missing audio automatically." : page.tx.issue].filter(Boolean).join("  ·  ")
            }
            Tap { visible:!!page.saveError; text:"Retry save"; compact:true; onClicked:page.flush() }
        }
        RowLayout {
            Layout.fillHeight:true; Layout.fillWidth:true; Layout.margins:16; spacing:12
            MeetingTranscript {
                id:transcript
                host:page.host; entry:page.entry; editable:true
                Layout.fillWidth:true; Layout.fillHeight:true
                onSeek:(part,position)=>page.playAt(part,position)
            }
            Rectangle {
                Layout.preferredWidth:Math.min(380,Math.floor(page.width*.32))
                Layout.fillHeight:true; visible:page.showNotes; color:Theme.paper; radius:14; border.color:Theme.line
                ColumnLayout {
                    anchors.fill:parent; anchors.margins:16; spacing:10
                    RowLayout {
                        Layout.fillWidth:true; Layout.preferredHeight:30
                        Type { text:"Notes"; leadingIcon:"file-text"; size:16; strong:true; Layout.fillWidth:true }
                        Tap {
                            glyph:"copy"; tip:"Copy notes"; kind:"quiet"; compact:true; enabled:!!notes.length
                            onClicked:page.host.copy(notes.text)
                        }
                    }
                    Rectangle { Layout.fillWidth:true; implicitHeight:1; color:Theme.line }
                    ScrollView {
                        Layout.fillWidth:true; Layout.fillHeight:true; clip:true
                        Area {
                            id:notes; framed:false; placeholderText:"Add notes…"; Accessible.name:"Meeting notes"
                            rightPadding:12
                            onTextChanged:page.flag()
                        }
                    }
                    Type { text:"Screenshots · "+page.images.length; visible:page.images.length>0; strong:true; size:13 }
                    ListView {
                        Layout.fillWidth:true; Layout.preferredHeight:page.height<610?74:98; visible:count>0
                        clip:true; model:page.images; spacing:8
                        orientation:ListView.Horizontal
                        ScrollBar.horizontal:ScrollBar {}
                        delegate:Item {
                            id:photo
                            required property var modelData
                            width:height*1.55; height:ListView.view.height-10
                            Image {
                                anchors.fill:parent; source:photo.modelData.url || ""; asynchronous:true
                                sourceSize.width:320; sourceSize.height:180
                                fillMode:Image.PreserveAspectCrop; clip:true
                            }
                            Tap {
                                id:openPhoto
                                anchors.fill:parent; kind:"quiet"
                                background:Rectangle {
                                    color:"transparent"; radius:5
                                    border.width:openPhoto.visualFocus || openPhoto.hovered ? 2 : 0
                                    border.color:Theme.accent
                                }
                                tip:"Open screenshot"
                                onClicked:page.host.call("meeting.play",{id:page.meetingId,key:photo.modelData.id})
                            }
                            Rectangle {
                                anchors.left:parent.left; anchors.bottom:parent.bottom; radius:4
                                height:20; width:stamp.implicitWidth+12; color:"#bc000000"
                                Type { id:stamp; anchors.centerIn:parent; text:Theme.duration(photo.modelData.position/32000); size:11; color:"white" }
                            }
                            Tap {
                                anchors.top:parent.top; anchors.right:parent.right
                                glyph:"close"; compact:true; tip:"Delete screenshot"
                                onClicked:page.host.ask("Delete screenshot","Remove this screenshot from the meeting and disk?",()=>{
                                    const key=photo.modelData.id
                                    page.host.call("meeting.removeImage",{id:page.meetingId,key,confirmed:true},
                                        ()=>page.images=page.images.filter(p=>p.id!==key))
                                },true)
                            }
                        }
                        onCountChanged:Qt.callLater(positionViewAtEnd)
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth:true; Layout.leftMargin:16; Layout.rightMargin:16; Layout.bottomMargin:10
            visible:playback.active
            Choice {
                visible:(page.entry.files?.length || 0)>1
                Layout.preferredWidth:126
                model:(page.entry.files || []).map(f=>"Part "+f.part)
                currentIndex:page.fileIndex
                onActivated:index=>page.fileIndex=index
            }
            Loader {
                id:playback
                Layout.fillWidth:true
                active:!page.recording && !!page.file.url
                sourceComponent:Player { host:page.host; audio:page.file.url || ""; seconds:(page.file.bytes || 0)/32000 }
            }
            Tap {
                glyph:"external-link"; tip:"Open in player"; kind:"quiet"
                onClicked:page.host.call("meeting.play",{id:page.meetingId,part:page.file.part})
            }
            Tap {
                glyph:"folder-open"; tip:"Show recording in folder"; kind:"quiet"
                onClicked:page.host.call("meeting.reveal",{id:page.meetingId,part:page.file.part})
            }
        }
        RowLayout {
            visible:page.entry.captions===true || (page.entry.pending || 0)>0 || page.transcribing
            Layout.fillWidth:true; Layout.leftMargin:20; Layout.rightMargin:20; Layout.bottomMargin:10
            Type {
                Layout.fillWidth:true; color:Theme.muted; size:13
                leadingIcon:page.entry.provider ? Theme.providerIcon(page.entry.provider) : ""
                text:[Theme.provider(page.entry.provider) || "",page.entry.model,
                    page.tx.reconnecting ? "Reconnecting" : page.transcribing ?
                       page.tx.pending ? page.tx.pending+" pending" : page.tx.realtime ? "Live" : "Listening" :
                       page.recording ? "Transcription paused" :
                       page.entry.pending ? page.entry.pending+" pending" : ""].filter(Boolean).join("  ·  ")
            }
            Tap {
                visible:!!page.transcribing
                text:"Stop transcription"; glyph:"captions"; compact:true; kind:"quiet"
                onClicked:page.host.ask("Stop transcription",page.recording ?
                    "Audio will keep recording. You can fill missing captions later." :
                    "Any missing captions can be retried later.",()=>page.host.call("meeting.stopTranscription",{id:page.meetingId}))
            }
            Tap {
                visible:!page.transcribing && (!!page.entry.pending || (page.recording && !!page.entry.captions))
                text:page.recording ? "Resume captions" : "Fill missing captions"; glyph:"retry"; compact:true
                onClicked:page.configure(true)
            }
        }
        Rectangle {
            Layout.fillWidth:true; implicitHeight:74; color:Theme.paper
            Rectangle { width:parent.width; height:1; color:Theme.line }
            RowLayout {
                anchors.fill:parent; anchors.leftMargin:20; anchors.rightMargin:20; spacing:10
                ColumnLayout {
                    Layout.fillWidth:true
                    spacing:3
                    RowLayout {
                        Rectangle {
                            implicitWidth:9; implicitHeight:9; radius:5
                            color:page.recording ? page.session.phase==="starting" || page.session.muted ? Theme.warn : Theme.red : Theme.accent
                        }
                        Type {
                            text:Theme.duration(Math.floor(page.elapsed)); strong:true; size:17
                            Layout.preferredWidth:78
                        }
                        Type { text:page.statusText; Layout.fillWidth:true; strong:true; size:14 }
                    }
                    Type {
                        Layout.fillWidth:true; color:Theme.muted; size:12
                        text:page.recording ? page.device ? page.host.micName(page.device) : "Waiting for microphone…" :
                              page.entry.started ? Theme.date(page.entry.started) : ""
                    }
                }
                component SoundButton: ColumnLayout {
                    id:band
                    required property bool computer
                    readonly property bool muted:computer?!!page.session.computerMuted:!!page.session.muted
                    readonly property real level:computer?page.host.meetingLevels.computer || 0:page.host.meetingLevels.mic || 0
                    Layout.fillWidth:false; Layout.preferredWidth:sound.implicitWidth
                    spacing:4
                    Tap {
                        id:sound; Layout.fillWidth:true
                        kind:band.muted?"delete":"active"
                        compact:true; enabled:!page.stopping
                        glyph:band.computer ? band.muted?"volume-x":"volume-2" : band.muted?"mic-off":"mic"
                        text:band.computer ? page.session.system==="failed" ? "Retry" : page.session.system==="starting" ? "Opening…" : "Computer" : "Mic"
                        tip:band.computer && page.session.system==="failed" ? "Reconnect computer audio" :
                            (band.muted?"Unmute ":"Mute ")+(band.computer?"computer audio":"microphone")
                        onClicked:page.host.muteMeeting(band.computer)
                    }
                    Rectangle {
                        Layout.fillWidth:true; implicitHeight:3; radius:2; color:Theme.line
                        Rectangle {
                            height:3; radius:2; width:parent.width*(band.muted?0:band.level)
                            color:Theme.accent
                        }
                    }
                }
                SoundButton { visible:page.recording; computer:false }
                SoundButton { visible:page.recording && page.computer; computer:true }
                Tap {
                    visible:page.recording && page.host.config.featureScreenshots!==false
                    enabled:!page.host.capturingScreen && !page.stopping
                    glyph:"camera"; tip:"Save a screenshot of this display to the meeting"
                    onClicked:page.host.takePicture()
                }
                Tap {
                    visible:page.recording
                    enabled:!page.stopping && !page.busy
                    glyph:"pause"; text:"Pause"; tip:"Pause and keep a draft"
                    onClicked:page.stop(false)
                }
                Tap {
                    visible:!page.recording && page.draft; enabled:!page.busy
                    glyph:"mic"; text:"Resume"; kind:"primary"
                    onClicked:page.configure(false)
                }
                Tap {
                    visible:page.recording || page.draft
                    enabled:!page.stopping && !page.busy && (page.recording || !!page.entry.bytes)
                    glyph:"check"; text:"Finish"; kind:page.recording ? "primary" : "normal"
                    onClicked:page.stop(true)
                }
                Tap {
                    visible:!page.recording && !page.draft
                    glyph:"library"; text:"Back to library"; kind:"active"
                    onClicked:page.host.switchTo("library")
                }
            }
        }
    }
    Popup {
        id:optionsDialog
        parent:Overlay.overlay; anchors.centerIn:parent; width:Math.min(720,parent.width-26)
        enter: Appear {}
        height:Math.min(parent.height-24,optionsForm.implicitHeight+44)
        padding:20; modal:true; focus:true
        closePolicy:page.pending ? Popup.NoAutoClose : Popup.CloseOnEscape
        background:Rectangle { radius:14; color:Theme.paper; border.color:Theme.line }
        contentItem:FocusScroll {
            id:optionsScroll
            clip:true; contentWidth:availableWidth; contentHeight:optionsForm.implicitHeight
            ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
            MeetingSetup {
                id:optionsForm
                width:optionsScroll.availableWidth-8
                host:page.host; entry:page.entry; pending:page.pending; retryOnly:page.retryOnly
                onStart:options=>page.start(options)
                onCancel:optionsDialog.close()
            }
        }
    }
}
