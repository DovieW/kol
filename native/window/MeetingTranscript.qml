pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: transcript
    required property var host
    required property var entry
    property bool editable: false
    property bool detached: false
    property bool fetching: false
    property int generation: 0
    property bool hasEarlier: false
    property bool hasLater: false
    property bool saving: false
    readonly property bool current: !!entry.id && host.meeting?.id===entry.id
    readonly property bool recording: current && !!host.meeting.recording
    readonly property var tx: current ? host.meeting.transcription || {} : ({})
    readonly property string preview: recording ? host.liveCaption : ""
    readonly property bool dirty: edit.opened && correction.text!==edit.prior
    signal corrected()
    signal seek(int part, real position)
    radius:14; color:Theme.paper; border.color:Theme.line
    ListModel { id: lines }
    function asLine(line) { return {position:Number(line.position),part:Number(line.part),caption:line.text} }
    function showPage(data, end) {
        const key=++generation
        prefetch.stop()
        fetching=true
        lines.clear()
        if (data.lines) for (const line of data.lines) lines.append(asLine(line))
        hasEarlier=!!data.hasEarlier
        hasLater=!!data.hasLater
        Qt.callLater(()=>{
            if (detached || key!==generation) return
            view.forceLayout()
            if (end) view.positionViewAtEnd()
            else view.positionViewAtBeginning()
            fetching=false
        })
    }
    function fetch(forward, jump=false) {
        if (fetching || !lines.count) return
        const key=generation
        const args={id:entry.id}
        args[forward ? "after":"before"]=jump ? -1 : lines.get(forward ? lines.count-1 : 0).position
        fetching=true
        host.call("meeting.lines",args,data=>{
            if (detached || key!==generation) return
            if (jump) {
                showPage(data,!forward)
                return
            }
            // Keep the scrolled-to captions in view and unload the opposite end.
            const rows=data.lines
            if (forward) {
                hasLater=data.hasLater
                for (const row of rows) lines.append(asLine(row))
                if (lines.count>240) {
                    lines.remove(0,80)
                    hasEarlier=true
                }
            } else {
                hasEarlier=data.hasEarlier
                for(let i=rows.length-1;i>=0;--i) lines.insert(0,asLine(rows[i]))
                if (lines.count>240) {
                    lines.remove(lines.count-80,80)
                    hasLater=true
                }
            }
            fetching=false
        },()=>{ if (!detached && key===generation) fetching=false })
    }
    function jump(end) {
        if (end ? hasLater : hasEarlier) fetch(!end,true)
        else if (end) view.positionViewAtEnd()
        else view.positionViewAtBeginning()
    }
    function receive(line) {
        if (line.id!==entry.id || hasLater) return
        if (lines.count && lines.get(lines.count-1).position>=line.position) return
        const follow=view.atYEnd || view.contentHeight<=view.height
        if (lines.count>=240) {
            if (!follow || edit.opened || fetching) {
                hasLater=true
                return
            }
            lines.remove(0,80)
            hasEarlier=true
        }
        lines.append(asLine(line))
        if (follow) Qt.callLater(view.positionViewAtEnd)
    }
    Timer {
        id:prefetch
        interval:20
        onTriggered:{
            if (transcript.fetching || edit.opened) return
            const top=view.contentY-view.originY
            if (transcript.hasEarlier && top<view.height) transcript.fetch(false)
            else if (transcript.hasLater && top+2*view.height>view.contentHeight) transcript.fetch(true)
        }
    }
    onEntryChanged: showPage(entry,entry.status==="recording")
    Component.onDestruction: detached=true
    Connections {
        target:transcript.host
        function onMeetingLine(line) { transcript.receive(line) }
    }
    ColumnLayout {
        anchors.fill:parent; anchors.margins:16; spacing:10
        RowLayout {
            Layout.fillWidth:true
            Type { leadingIcon:"captions"; text:transcript.recording ? "Live transcript" : "Transcript"; size:16; strong:true; Layout.fillWidth:true }
            Tap {
                visible:lines.count>=80; compact:true; enabled:!transcript.fetching && (transcript.hasEarlier || !view.atYBeginning)
                kind:"quiet"; glyph:"up"; tip:"Jump to first caption"
                onClicked:transcript.jump(false)
            }
            Tap {
                visible:lines.count>=80; compact:true; enabled:!transcript.fetching && (transcript.hasLater || !view.atYEnd)
                kind:"quiet"; glyph:"down"; tip:"Jump to latest caption"
                onClicked:transcript.jump(true)
            }
            Tap {
                compact:true; glyph:"copy"; tip:"Copy transcript"; kind:"quiet"; enabled:lines.count>0
                onClicked:transcript.host.call("meeting.text",{id:transcript.entry.id},text=>transcript.host.copy(text))
            }
            Tap {
                compact:true; glyph:"save"; tip:"Export transcript with timestamps"; kind:"quiet"; enabled:lines.count>0
                onClicked:transcript.host.call("meeting.text",{id:transcript.entry.id,timestamps:true},
                    text=>transcript.host.exportAs("Meeting.txt",text))
            }
        }
        Rectangle { Layout.fillWidth:true; implicitHeight:1; color:Theme.line }
        ListView {
            id:view
            objectName:"meetingCaptions"
            onContentYChanged:{
                if (!transcript.fetching && (transcript.hasEarlier || transcript.hasLater) && !prefetch.running)
                    prefetch.start()
            }
            Layout.fillHeight:true; Layout.fillWidth:true
            clip:true
            model:lines; reuseItems:true
            boundsBehavior:Flickable.StopAtBounds
            ScrollBar.vertical:ScrollBar {}
            Component.onCompleted: if ("acceptedButtons" in view) view["acceptedButtons"]=Qt.NoButton
            delegate:Item {
                id:row
                required property int index
                required property real position
                required property int part
                required property string caption
                width:view.width
                height:line.implicitHeight+16
                RowLayout {
                    id:line
                    width:parent.width-12; y:8; spacing:8
                    Tap {
                        compact:true; kind:"quiet"; text:Theme.duration(Math.floor(row.position/32000))
                        Layout.preferredWidth:78; Layout.alignment:Qt.AlignTop
                        enabled:transcript.editable && !transcript.recording
                        tip:"Play from this timestamp"
                        onClicked:transcript.seek(row.part,row.position)
                    }
                    Area {
                        Layout.fillWidth:true; Layout.alignment:Qt.AlignTop
                        text:row.caption; framed:false; readOnly:true
                        topPadding:5; bottomPadding:4
                        selectByKeyboard:true
                    }
                    Tap {
                        visible:transcript.editable
                        glyph:"edit"; kind:"quiet"; compact:true; tip:"Edit caption"
                        Layout.alignment:Qt.AlignTop
                        onClicked:{
                            edit.prior=row.caption
                            edit.position=row.position
                            correction.text=row.caption
                            edit.open()
                            correction.forceActiveFocus()
                        }
                    }
                }
            }
            Info {
                anchors.centerIn:parent; width:Math.min(310,parent.width-32)
                horizontalAlignment:Text.AlignHCenter
                visible:!lines.count && !transcript.preview
                text:!transcript.entry.captions && !transcript.entry.pending ? "Audio only · Live transcription is off." :
                     transcript.tx.reconnecting ? "Reconnecting. Audio is saved locally." :
                     transcript.tx.sending ? "Transcribing…" :
                     transcript.recording && transcript.tx.active ? "Captions will appear as people speak." :
                     transcript.entry.pending ? "Some captions are still pending." : "No captions yet."
            }
        }
        Type {
            visible:!!text; Layout.fillWidth:true; text:transcript.preview
            wrapMode:Text.Wrap; maximumLineCount:3; color:Theme.accent; size:15
        }
        Tap {
            visible:transcript.recording && (transcript.hasLater || (!view.atYEnd && view.contentHeight>view.height))
            Layout.alignment:Qt.AlignHCenter
            glyph:"down"; text:"Latest"; compact:true; kind:"active"; onClicked:transcript.jump(true)
        }
    }
    Popup {
        id:edit
        property real position
        property string prior: ""
        parent:Overlay.overlay; anchors.centerIn:parent; width:Math.min(620,parent.width-36)
        enter: Appear {}
        padding:20; modal:true; focus:true; closePolicy:Popup.NoAutoClose
        background:Rectangle { radius:14; color:Theme.paper; border.color:Theme.line }
        contentItem:ColumnLayout {
            spacing:14
            Type { text:"Edit caption · "+Theme.duration(edit.position/32000); strong:true; size:17 }
            ScrollView {
                Layout.fillWidth:true; Layout.preferredHeight:152; clip:true
                Area { id:correction; Accessible.name:"Caption"; enabled:!transcript.saving }
            }
            RowLayout {
                Layout.alignment:Qt.AlignRight
                Tap { text:"Cancel"; enabled:!transcript.saving; onClicked:edit.close() }
                Tap {
                    text:"Save"; kind:"primary"
                    enabled:!transcript.saving && !!correction.text.trim() && correction.text.length<=12000
                    onClicked:{
                        const text=correction.text.trim()
                        transcript.saving=true
                        transcript.host.call("meeting.revise",{id:transcript.entry.id,position:edit.position,prior:edit.prior,text},()=>{
                            for (let i=0;i<lines.count;++i) if (lines.get(i).position===edit.position) {
                                lines.setProperty(i,"caption",text)
                                break
                            }
                            transcript.saving=false
                            edit.close()
                            transcript.corrected()
                        },()=>transcript.saving=false)
                    }
                }
            }
        }
    }
}
