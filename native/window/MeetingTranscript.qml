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
    property bool gettingEarlier: false
    property bool more: false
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
    function reset() {
        lines.clear()
        if (entry.lines) for (const line of entry.lines) lines.append(asLine(line))
        more=lines.count===80
        if (recording) Qt.callLater(view.positionViewAtEnd)
        else view.positionViewAtBeginning()
    }
    function earlier() {
        if (!lines.count || gettingEarlier) return
        const id=entry.id
        gettingEarlier=true
        host.call("meeting.lines",{id,before:lines.get(0).position}, data=>{
            if (detached) return
            gettingEarlier=false
            if (entry.id!==id) return
            for(let i=data.length-1;i>=0;--i) lines.insert(0,asLine(data[i]))
            more=data.length===80
        },()=>gettingEarlier=false)
    }
    function receive(line) {
        if (line.id!==entry.id) return
        if (lines.count && lines.get(lines.count-1).position>=line.position) return
        const follow=view.atYEnd || view.contentHeight<=view.height
        lines.append(asLine(line))
        if (follow) {
            // Bound the live model even on multi-hour calls. Earlier pages
            // stay in SQLite and are fetched only when explicitly requested.
            if (lines.count>240 && !edit.opened && !gettingEarlier) {
                lines.remove(0,80)
                more=true
            }
            Qt.callLater(view.positionViewAtEnd)
        }
    }
    onEntryChanged: reset()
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
                visible:transcript.more; compact:true; enabled:!transcript.gettingEarlier; kind:"quiet"
                text:"Earlier"; glyph:"up"; tip:"Load earlier captions"
                onClicked:transcript.earlier()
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
            visible:transcript.recording && !view.atYEnd && view.contentHeight>view.height
            Layout.alignment:Qt.AlignHCenter
            glyph:"down"; text:"Latest"; compact:true; kind:"active"; onClicked:view.positionViewAtEnd()
        }
    }
    Popup {
        id:edit
        property real position
        property string prior: ""
        parent:Overlay.overlay; anchors.centerIn:parent; width:Math.min(544,parent.width-36)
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
