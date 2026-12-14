import QtQuick
import QtQuick.Controls
TextArea {
    id: root
    property bool framed: true
    wrapMode: TextEdit.Wrap
    textFormat: TextEdit.PlainText
    font.pixelSize: 15
    padding: framed ? 12 : 0
    color: Theme.ink
    placeholderTextColor: Theme.muted
    selectByMouse: true
    selectionColor: Theme.solid
    selectedTextColor: "white"
    opacity: enabled ? 1 : 0.5
    background: Rectangle {
        color: root.framed ? Theme.paper : "transparent"
        radius: 9
        border.color: root.activeFocus && !root.readOnly ? Theme.accent : Theme.line
        border.width: root.framed ? 1 : 0
    }
}
