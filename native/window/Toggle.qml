import QtQuick
import QtQuick.Controls
Switch {
    id: root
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
        border.color: root.visualFocus ? Theme.accent : "transparent"
        border.width: 2
        Rectangle { x: root.checked ? 20 : 3; y: 3; width: 17; height: 17; radius: 9; color: "white" }
    }
    contentItem: Type { text: root.text; leftPadding: 50 }
}
