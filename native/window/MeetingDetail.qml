pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Item {
    id: detail
    required property var host
    required property var workspace
    property var entry: ({})
    property bool detached: false
    readonly property bool dirty:false
    readonly property bool saving:false
    readonly property bool loading:false
    function refreshRow(row) {
        if (row.id===entry.id && row.revision!==entry.revision) load()
    }
    function load() {
        const id=workspace.selected.id
        host.call("meeting.detail",{id},item=>{ if (!detached) entry=item })
    }
    function open() { host.switchTo("meeting:"+entry.id) }
    Component.onCompleted:load()
    Component.onDestruction:detached=true
    ColumnLayout {
        anchors.fill:parent; anchors.margins:Math.min(24,parent.width/30)
        spacing:14
        visible:!!detail.entry.id
        RowLayout {
            Layout.fillWidth:true
            ColumnLayout {
                Layout.fillWidth:true
                spacing:6
                Type { text:detail.entry.title || ""; size:20; strong:true; Layout.fillWidth:true }
                Type {
                    Layout.fillWidth:true
                    text:(detail.entry.status==="draft"?"Draft":"Meeting")+"  ·  "+Theme.date(detail.entry.started || 0)+"  ·  "+Theme.duration(detail.entry.seconds)
                    size:13; color:Theme.muted
                }
            }
            Tap {
                text:detail.entry.status==="draft"?"Open draft":"Open meeting"
                kind:"active"; glyph:"expand"
                onClicked:detail.open()
            }
        }
        Info { visible:!!text; text:detail.entry.warning || ""; color:Theme.warn; Layout.fillWidth:true }
        Info {
            visible:!!text; color:Theme.muted; Layout.fillWidth:true
            text:detail.entry.pending ? "Open the meeting to review missing captions." : ""
        }
        MeetingTranscript {
            Layout.fillWidth:true; Layout.fillHeight:true
            host:detail.host; entry:detail.entry
        }
        RowLayout {
            Layout.fillWidth:true
            Type {
                Layout.fillWidth:true
                leadingIcon:detail.entry.provider ? Theme.providerIcon(detail.entry.provider) : "mic"
                text:detail.entry.provider ? Theme.provider(detail.entry.provider)+" · "+detail.entry.model : "Audio only"
                color:Theme.muted; size:13
            }
            Tap {
                visible:!!detail.entry.files?.length
                glyph:"folder-open"; tip:"Show recording in folder"; compact:true
                onClicked:detail.host.call("meeting.reveal",{id:detail.entry.id,part:detail.entry.files[0].part})
            }
            Tap {
                glyph:"trash"; tip:"Delete meeting"; kind:"delete"; compact:true
                onClicked:detail.host.ask("Delete meeting","Permanently delete this meeting, including its audio, notes, screenshots and captions?",
                    ()=>detail.host.call("meeting.delete",{id:detail.entry.id,confirmed:true},()=>detail.workspace.refresh(false)),true)
            }
        }
    }
}
