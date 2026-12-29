pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: finder
    required property var host
    anchors.centerIn: parent
    width: Math.min(628, host.width-36)
    height: Math.min(host.height-32, 526, (review ? 160 + (recommended ? 0 : 52) : poll.running ? 236 : 182)
                     + Math.max(1,host.enabledMics.length)*(review ? 84 : 70) + (warning ? 40 : 0))
    padding: 22
    modal: true
    focus: true
    closePolicy: saving ? Popup.NoAutoClose : Popup.CloseOnEscape
    background: Rectangle { radius:16; color:Theme.paper; border.color:Theme.line }
    property var results: []
    property var tested: []
    property string selected: ""
    property string warning: ""
    property bool saving: false
    property real progress: 0
    readonly property bool review: !poll.running && results.length>0
    readonly property bool busy: !!host.status.recording || !!host.inMeeting
    readonly property string recommended: review && results[0].clear ? results[0].id : ""
    readonly property string ids: JSON.stringify(host.enabledMics.map(d=>d.id).sort())
    onIdsChanged: if (visible && !saving && (poll.running || review)) {
        reset()
        warning="Microphones changed. Run the test again."
    }
    onBusyChanged: if (visible && busy) close()
    onClosed: reset()
    function reset() {
        poll.stop()
        host.bridge.endMicSetup()
        results=[]
        tested=[]
        selected=""
        warning=""
        progress=0
    }
    function openForTest() {
        open()
        start()
    }
    function start() {
        reset()
        if (busy || !host.enabledMics.length) return
        tested=host.enabledMics.slice()
        if (host.status.warm) host.call("record",{command:"cool"})
        warning=host.bridge.compareMics(tested.map(d=>d.id))
        if (!warning) poll.start()
    }
    function update(sample) {
        progress=sample.done ? 1 : Math.min(1,sample.elapsed/sample.durationMs)
        if (!sample.done) { results=sample.rows; return }
        poll.stop()
        const rows=tested.map(d=>sample.rows.find(r=>r.id===d.id) ||
                             {id:d.id,clear:false,score:-999,detail:"Unavailable",playable:false})
        rows.sort((a,b)=>Number(b.clear)-Number(a.clear) || b.score-a.score)
        results=rows
        selected=rows[0]?.clear ? rows[0].id : ""
    }
    function apply() {
        if (!selected || busy || saving) return
        const saved=(host.config.microphones || []).slice()
        const pick=saved.find(m=>m.id===selected) || {id:selected,name:"",enabled:true}
        const patch={device:selected,microphones:[pick].concat(saved.filter(m=>m.id!==selected))}
        saving=true
        host.save(patch,()=>{
            saving=false
            close()
            host.flash("Microphone saved")
        },error=>{ saving=false; warning=error })
    }
    Timer {
        id:poll
        interval:75; repeat:true
        onTriggered:finder.update(finder.host.bridge.micProgress())
    }
    contentItem:ColumnLayout {
        spacing:12
        RowLayout {
            Layout.fillWidth:true
            Type { Layout.fillWidth:true; text:"Find my microphone"; size:21; strong:true }
            Tap { objectName:"closeFinder"; glyph:"close"; tip:"Close"; kind:"quiet"; compact:true; enabled:!finder.saving; onClicked:finder.close() }
        }
        Rectangle {
            visible:poll.running
            Layout.fillWidth:true
            implicitHeight:prompt.implicitHeight+32
            color:Theme.canvas; border.color:Theme.accent; radius:12
            ColumnLayout {
                id:prompt
                anchors.centerIn:parent; width:parent.width-32; spacing:6
                Type {
                    Layout.fillWidth:true; color:Theme.accent; strong:true; leadingIcon:"mic"
                    text:"Read aloud"
                }
                Info {
                    Layout.fillWidth:true; size:21; strong:true; color:Theme.heading
                    text:"Testing my microphone, one two three."
                }
                Rectangle {
                    Layout.fillWidth:true; implicitHeight:4; color:Theme.line; radius:2
                    Rectangle { height:parent.height; width:parent.width*finder.progress; radius:2; color:Theme.solid }
                }
            }
        }
        Info {
            visible:text.length>0
            Layout.fillWidth:true; size:15; color:Theme.ink
            text:finder.busy ? "Finish recording to test microphones." :
                 !finder.host.enabledMics.length ? "Connect a microphone or enable one in Names & priority." :
                 finder.review && !finder.recommended ? "No clear voice detected. Check mute and input volume, then try again." : ""
        }
        ScrollView {
            id:scroll
            Layout.fillWidth:true; Layout.fillHeight:true; clip:true
            contentWidth:availableWidth
            ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
            ColumnLayout {
                width:scroll.availableWidth-12; spacing:8
                Repeater {
                    model:finder.review ? finder.results.length : finder.host.enabledMics.length
                    delegate:Rectangle {
                        id:row
                        required property int index
                        readonly property var device:finder.review ? finder.tested.find(d=>d.id===finder.results[index]?.id) :
                                                             finder.host.enabledMics[index]
                        readonly property var result:finder.results.find(r=>r.id===device?.id)
                        readonly property string key:device?.id || ""
                        readonly property bool playing:finder.host.bridge.playingMic===key
                        Layout.fillWidth:true; implicitHeight:finder.review?76:62
                        radius:11; color:Theme.canvas
                        border.color:finder.selected===key ? Theme.accent : Theme.line
                        ColumnLayout {
                            anchors.fill:parent; anchors.margins:11; spacing:5
                            RowLayout {
                                Layout.fillWidth:true
                                CheckBox {
                                    id:pick
                                    objectName:"pick-"+row.key
                                    visible:finder.review
                                    enabled:!!row.result?.playable && !finder.saving
                                    Layout.fillWidth:true
                                    padding:0
                                    checked:finder.selected===row.key
                                    nextCheckState:()=>Qt.Checked
                                    onClicked:finder.selected=row.key
                                    Accessible.name:label.text
                                    indicator:null
                                    contentItem:RowLayout {
                                        spacing:10
                                        Rectangle {
                                            implicitWidth:18; implicitHeight:18; radius:5
                                            color:pick.checked ? Theme.solid : Theme.canvas
                                            border.color:pick.visualFocus || pick.hovered ? Theme.accent : Theme.muted
                                            border.width:pick.visualFocus ? 2 : pick.checked ? 0 : 1
                                            Glyph { anchors.centerIn:parent; name:"check"; color:"white"; width:14; visible:pick.checked }
                                        }
                                        Type {
                                            id:label
                                            Layout.fillWidth:true; strong:true
                                            text:row.device ? finder.host.micName(row.device) : ""
                                        }
                                    }
                                }
                                Type {
                                    visible:!finder.review; Layout.fillWidth:true; strong:true
                                    text:label.text
                                }
                                Tap {
                                    objectName:"listen-"+row.key
                                    visible:finder.review; compact:true
                                    glyph:row.playing ? "pause" : "play"
                                    text:row.playing ? "Pause" : "Listen"
                                    kind:row.playing ? "active" : "normal"
                                    enabled:!!row.result?.playable
                                    onClicked:finder.host.bridge.listenMic(row.key)
                                }
                            }
                            Rectangle {
                                visible:!finder.review; Layout.fillWidth:true; implicitHeight:6; radius:3; color:Theme.line
                                Rectangle { height:parent.height; width:parent.width*(row.result?.level || 0); radius:3; color:Theme.solid }
                            }
                            RowLayout {
                                visible:finder.review; Layout.fillWidth:true
                                Type {
                                    Layout.fillWidth:true; size:13
                                    color:finder.recommended===row.key ? Theme.accent : Theme.muted
                                    text:(finder.recommended===row.key?"Recommended · ":"")+(row.result?.detail || "")
                                }
                            }
                        }
                    }
                }
            }
        }
        Info {
            visible:finder.warning.length>0
            Layout.fillWidth:true; color:Theme.warn
            text:finder.warning
        }
        RowLayout {
            visible:!poll.running
            Layout.fillWidth:true
            Item { Layout.fillWidth:true }
            Tap {
                enabled:!finder.saving && !finder.busy && finder.host.enabledMics.length>0
                kind:finder.review ? "normal":"primary"
                text:finder.review?"Try again":"Start test"
                onClicked:finder.start()
            }
            Tap {
                visible:finder.review; text:"Use this microphone"; kind:"primary"
                enabled:!!finder.selected && !finder.saving && !finder.busy
                onClicked:finder.apply()
            }
        }
    }
}
