pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: finder
    required property var host
    anchors.centerIn: parent
    width: Math.min(628, host.width-36)
    height: Math.min(host.height-32, 526, (review ? 264 : poll.running ? 286 : 182)
                     + Math.max(1,host.enabledMics.length)*(review ? 108 : 70) + (warning ? 40 : 0))
    padding: 22
    modal: true
    focus: true
    closePolicy: saving ? Popup.NoAutoClose : Popup.CloseOnEscape
    background: Rectangle { radius:16; color:Theme.paper; border.color:Theme.line }
    property var results: []
    property var tested: []
    property var edits: ({})
    property string selected: ""
    property string warning: ""
    property bool saving: false
    property int elapsed: 0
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
        edits={}
        warning=""
        elapsed=0
        rank.checked=true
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
        elapsed=sample.elapsed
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
        const order=[selected].concat(results.filter(r=>r.id!==selected && r.clear).map(r=>r.id))
        const next=saved.slice()
        for (const d of tested)
            if (!next.some(m=>m.id===d.id)) next.push({id:d.id,name:"",enabled:true})
        const edited=next.map(m=>Object.assign({},m,edits[m.id] || {}))
        const priority=rank.checked ? order.map(id=>edited.find(m=>m.id===id))
                         .concat(edited.filter(m=>!order.includes(m.id))) : edited
        const patch={device:selected}
        if (rank.checked || Object.keys(edits).length) patch.microphones=priority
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
            Tap { text:poll.running || finder.review ? "Close" : "Skip"; compact:true; enabled:!finder.saving; onClicked:finder.close() }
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
                    text:"The quick brown fox jumps over the lazy dog."
                }
                Rectangle {
                    Layout.fillWidth:true; implicitHeight:4; color:Theme.line; radius:2
                    Rectangle { height:parent.height; width:parent.width*Math.min(1,finder.elapsed/7500); radius:2; color:Theme.solid }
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
                        readonly property bool use:(finder.edits[key]?.enabled ?? true)
                        function change(patch) {
                            const next=Object.assign({},finder.edits)
                            next[key]=Object.assign({},next[key] || {},patch)
                            finder.edits=next
                        }
                        Layout.fillWidth:true; implicitHeight:finder.review?100:62
                        radius:11; color:Theme.canvas
                        border.color:finder.selected===key ? Theme.accent : Theme.line
                        ColumnLayout {
                            anchors.fill:parent; anchors.margins:11; spacing:5
                            RowLayout {
                                Layout.fillWidth:true
                                Type {
                                    visible:!finder.review; Layout.fillWidth:true; strong:true
                                    text:row.device ? finder.host.micName(row.device) : ""
                                }
                                Field {
                                    visible:finder.review; Layout.fillWidth:true; maximumLength:100
                                    Accessible.name:"Name for "+placeholderText
                                    placeholderText:row.device?.name || ""
                                    text:finder.host.config.microphones?.find(m=>m.id===row.key)?.name || ""
                                    onTextEdited:row.change({name:text.trim()})
                                }
                                Tap {
                                    visible:finder.review; glyph:"play"; text:"Listen"; compact:true
                                    enabled:!!row.result?.playable
                                    onClicked:finder.host.bridge.listenMic(row.key)
                                }
                                Tap {
                                    visible:finder.review; compact:true
                                    enabled:row.use && !!row.result?.playable
                                    text:finder.selected===row.key ? "Selected" : "Select"
                                    kind:finder.selected===row.key?"active":"normal"
                                    onClicked:finder.selected=row.key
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
                                Type { text:row.use?"Enabled":"Hidden"; size:13; color:Theme.muted }
                                Toggle {
                                    checked:row.use; enabled:finder.selected!==row.key
                                    Accessible.name:"Enable "+row.device?.name
                                    onClicked:row.change({enabled:checked})
                                }
                            }
                        }
                    }
                }
            }
        }
        RowLayout {
            visible:finder.review
            Toggle { id:rank; checked:true; Accessible.name:"Update mic priority" }
            Type { text:"Put my pick first, then other clear mics by quality"; size:13; Layout.fillWidth:true }
        }
        Info {
            visible:finder.warning.length>0
            Layout.fillWidth:true; color:Theme.warn
            text:finder.warning
        }
        RowLayout {
            Layout.fillWidth:true
            Item { Layout.fillWidth:true }
            Tap {
                enabled:!finder.saving && !finder.busy && finder.host.enabledMics.length>0
                kind:finder.review || poll.running ? "normal":"primary"
                text:poll.running?"Cancel test":finder.review?"Try again":"Start test"
                onClicked:poll.running ? finder.reset() : finder.start()
            }
            Tap {
                visible:finder.review; text:"Use this microphone"; kind:"primary"
                enabled:!!finder.selected && !finder.saving && !finder.busy
                onClicked:finder.apply()
            }
        }
    }
}
