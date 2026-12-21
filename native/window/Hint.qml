pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T

// Only construct a tooltip when its owner is hovered. The popup lives in
// that window's overlay so clipped lists and nested dialogs use the same UI.
Loader {
    id: hint
    required property T.Control target
    required property string text
    property int delay: 480
    property bool suppressed: false
    active: !!text && !suppressed && !!target && target.visible && target.hovered && !!target.Window.window?.active
    sourceComponent: ToolTip {
        id: bubble
        parent: hint.target
        visible: true
        delay: hint.delay
        timeout: 7000
        margins: 8
        padding: 8
        horizontalPadding: 12
        x: Math.round((hint.target.width-width)/2)
        y: -height-7
        width: Math.min(implicitWidth, 320, (hint.target.Window.window?.width || 336)-16)
        contentItem: Text {
            text: hint.text
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font.pixelSize: 13
            color: Theme.ink
        }
        background: Rectangle {
            radius: 9
            color: Theme.paper
            border.color: Theme.line
        }
        enter: Appear {}
    }
}
