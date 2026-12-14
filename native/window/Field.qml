import QtQuick
import QtQuick.Controls
TextField {
    id: root
    implicitHeight: 38
    font.pixelSize: 14
    leftPadding: 12
    rightPadding: 12
    color: Theme.ink
    placeholderTextColor: Theme.muted
    selectByMouse: true
    selectionColor: Theme.solid
    selectedTextColor: "white"
    opacity: enabled ? 1 : 0.5
    background: Rectangle {
        color: Theme.paper
        radius: 9
        border.color: root.activeFocus ? Theme.accent : Theme.line
        border.width: root.activeFocus ? 2 : 1
    }
}
