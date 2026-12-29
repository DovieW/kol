pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Window {
    id: mini
    required property var host
    property bool hidden: false
    property bool collapsed: false
    property bool moved: false
    readonly property var state: host.meeting
    readonly property bool computer: state.system!=="off" && !!state.system
    readonly property bool ready: state.phase==="recording"
    title: "Kol meeting controls"
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.WindowDoesNotAcceptFocus
    transientParent: null
    color: "transparent"
    width: controls.implicitWidth+20
    height: 54
    function position() {
        const area=host.bridge.availableArea(moved ? mini : host)
        const pos=(host.config.meetingPosition || "bottomRight").toLowerCase()
        const left=area.x+16, top=area.y+16
        const right=area.x+area.width-width-16, bottom=area.y+area.height-height-16
        x=moved ? Math.max(left,Math.min(x,right)) : pos.endsWith("left") ? left :
                pos.endsWith("right") ? right : (left+right)/2
        y=moved ? Math.max(top,Math.min(y,bottom)) : pos.startsWith("top") ? top :
                pos.startsWith("bottom") ? bottom : (top+bottom)/2
    }
    function present() { position(); host.bridge.showMeetingControls(mini) }
    onWidthChanged: if (visible) Qt.callLater(mini.position)
    onClosing: event=>{ event.accepted=false; hidden=true; hide() }
    Rectangle {
        anchors.fill:parent; radius:15; color:Theme.paper; border.color:Theme.line
        RowLayout {
            id:controls
            anchors.centerIn:parent; spacing:4
            Item {
                implicitWidth:22; implicitHeight:38
                Glyph { name:"grip-horizontal"; anchors.centerIn:parent }
                MouseArea {
                    anchors.fill:parent
                    cursorShape:Qt.SizeAllCursor
                    onPressed:{ mini.moved=true; mini.startSystemMove() }
                }
            }
            Tap {
                kind:"active"
                compact:true
                Layout.preferredWidth:108
                glyph:mini.state.muted ? "mic-off" : "meeting"
                text:mini.ready ? Theme.duration(Math.floor((mini.host.meetingLevels.bytes ?? mini.state.bytes ?? 0)/32000)) :
                     mini.state.phase==="starting" ? "Starting" : "Saving"
                tip:"Return to meeting"
                onClicked:mini.host.present("meeting:"+mini.state.id)
            }
            Tap {
                visible:!mini.collapsed
                kind:mini.state.muted ? "delete" : "quiet"
                glyph:mini.state.muted ? "mic-off" : "mic"
                tip:mini.state.muted ? "Unmute microphone" : "Mute microphone"
                onClicked:mini.host.muteMeeting(false)
            }
            Tap {
                visible:!mini.collapsed && mini.computer
                kind:mini.state.computerMuted ? "delete" : "quiet"
                glyph:mini.state.computerMuted ? "volume-x" : "volume-2"
                tip:mini.state.system==="failed" ? "Reconnect computer audio" :
                    mini.state.computerMuted ? "Unmute computer audio" : "Mute computer audio"
                onClicked:mini.host.muteMeeting(true)
            }
            Tap {
                visible:!mini.collapsed && mini.host.config.featureScreenshots!==false
                enabled:!mini.host.capturingScreen && mini.ready
                glyph:"camera"; tip:"Save a screenshot of this display to the meeting"; kind:"quiet"
                onClicked:mini.host.takePicture()
            }
            Tap {
                glyph:mini.collapsed ? "expand" : "shrink"; compact:true; kind:"quiet"
                tip:mini.collapsed ? "Expand controls" : "Collapse controls"
                onClicked:mini.collapsed=!mini.collapsed
            }
            Tap {
                glyph:"close"; compact:true; kind:"quiet"; tip:"Hide controls and keep recording"
                onClicked:mini.close()
            }
        }
    }
}
