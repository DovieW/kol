pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: panel
    required property var host
    readonly property var styles: ["wave","sine","dots","level","studio","line"]
    readonly property var names: ["Waveform","Sine wave","Pulsing dots","Level meter","Studio bars","Dotted line"]
    property string recording
    property string loading
    property int frame: 0
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(640,parent.width-24); padding: 18
    modal: true; focus: true
    onAboutToShow: {
        recording = host.config.style || "wave"
        loading = host.config.loadingStyle || "sine"
    }
    NumberAnimation on frame {
        running: panel.visible && !panel.host.config.reduceMotion
        from: 0; to: 3000; duration: 3000; loops: Animation.Infinite
    }
    background: Rectangle { color: Theme.paper; radius: 16; border.color: Theme.line }
    contentItem: ColumnLayout {
        spacing: 8
        Type { text: "Compare styles"; strong:true; size:20 }
        Info { text: "Pick one per column. Recording previews use simulated audio." }
        RowLayout {
            Item { Layout.preferredWidth: 120 }
            Repeater {
                model: ["Recording","Loading"]
                delegate: Type {
                    required property string modelData
                    text: modelData; strong:true; horizontalAlignment:Text.AlignHCenter
                    Layout.fillWidth:true; Layout.preferredWidth:200
                }
            }
        }
        Repeater {
            model: panel.styles
            delegate: RowLayout {
                id: row
                required property string modelData
                required property int index
                Type { Layout.preferredWidth:120; text:panel.names[row.index] }
                Repeater {
                    model: ["record","load"]
                    delegate: Button {
                        id: cell
                        required property string modelData
                        readonly property bool recording: modelData==="record"
                        readonly property string colors: (recording ? panel.host.config.recordingColor : panel.host.config.loadingColor) || Theme.baseAccent.toString()
                        Layout.fillWidth:true; Layout.preferredWidth:200; implicitHeight:48
                        highlighted: row.modelData === (recording ? panel.recording : panel.loading)
                        Accessible.name: panel.names[row.index] + (recording ? " for recording" : " for loading")
                        Accessible.checked: highlighted
                        background: Rectangle {
                            radius:10
                            color: cell.highlighted ? Theme.shade : cell.hovered ? Theme.hover : Theme.paper
                            border.color: cell.highlighted || cell.visualFocus ? Theme.accent : Theme.line
                            border.width: cell.visualFocus ? 2 : 1
                            Rectangle {
                                anchors.centerIn:parent; width:146; height:32; radius:17; color:"#161b22"
                                Image {
                                    anchors.fill:parent; cache:false
                                    source: panel.visible ? "image://indicator/" + row.modelData + "/" + cell.modelData
                                        + "/" + panel.frame + "/" + cell.colors.replace(/#/g,"x") + "/wide" : ""
                                }
                            }
                            Glyph {
                                anchors.right:parent.right; anchors.rightMargin:9; anchors.verticalCenter:parent.verticalCenter
                                visible:cell.highlighted; name:"check"; color:Theme.accent
                            }
                        }
                        onClicked: {
                            if (recording) panel.recording = row.modelData
                            else panel.loading = row.modelData
                        }
                    }
                }
            }
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            Tap { text:"Cancel"; onClicked:panel.close() }
            Tap {
                text:"Apply styles"; kind:"primary"
                onClicked: panel.host.save({style:panel.recording, loadingStyle:panel.loading},()=>panel.close())
            }
        }
    }
}
