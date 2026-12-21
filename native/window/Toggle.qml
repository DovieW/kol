import QtQuick
import QtQuick.Controls
Switch {
    id: root
    Accessible.name: text || (parent ? parent.Accessible.name : "")
    Accessible.description: parent ? parent.Accessible.description : ""
    implicitWidth: text ? implicitContentWidth + 54 : 42
    implicitHeight: 32
    padding: 0
    spacing: 10
    opacity: enabled ? 1 : 0.48
    indicator: Rectangle {
        implicitWidth: 40; implicitHeight: 23
        anchors.verticalCenter: parent.verticalCenter
        radius: 12
        color: root.checked ? Theme.solid : Theme.muted
        Rectangle {
            anchors.fill: parent
            anchors.margins: -4
            radius: 16
            color: "transparent"
            border.color: Theme.ink
            border.width: 2
            visible: root.visualFocus
        }
        Rectangle {
            x: root.checked ? 20 : 3; y: 3; width: 17; height: 17; radius: 9; color: "white"
            Behavior on x { enabled: Theme.animate && root.visible; NumberAnimation { duration: 130; easing.type: Easing.OutCubic } }
        }
    }
    contentItem: Type { text: root.text; leftPadding: 50 }
}
