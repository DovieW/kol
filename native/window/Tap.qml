import QtQuick
import QtQuick.Controls
Button {
    id: root
    property string glyph: ""
    property string kind: "normal"
    property string tip: ""
    property bool compact: false
    property bool alignLeft: false
    readonly property color fg: kind === "primary" ? "white" : kind === "delete" ? Theme.red : kind === "active" ? Theme.accent : kind === "quiet" ? Theme.muted : Theme.ink
    implicitWidth: Math.max(implicitHeight, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: compact ? 30 : 38
    horizontalPadding: text ? (compact ? 10 : 14) : 0
    verticalPadding: 0
    hoverEnabled: true
    opacity: enabled ? 1 : 0.46
    Accessible.name: text || tip
    Hint { target: root; text: root.tip; suppressed: root.down }
    contentItem: Item {
        implicitWidth: row.implicitWidth
        implicitHeight: row.implicitHeight
        Row {
            id: row; anchors.verticalCenter: parent.verticalCenter
            x:root.alignLeft ? 0 : (parent.width-width)/2
            spacing: root.alignLeft ? 11 : 7
            Glyph { visible: root.glyph !== ""; name: root.glyph; color: root.fg; width: root.compact ? 16 : 18; anchors.verticalCenter: parent.verticalCenter }
            Type { visible: root.text !== ""; text: root.text; size: root.compact ? 13 : 14; strong: true; color: root.fg; anchors.verticalCenter: parent.verticalCenter }
        }
    }
    background: Rectangle {
        radius: 9
        Behavior on color { enabled: Theme.animate && root.visible; ColorAnimation { duration: 90 } }
        scale: root.down && !root.alignLeft ? 0.97 : 1
        Behavior on scale { enabled: Theme.animate; NumberAnimation { duration: 80; easing.type: Easing.OutQuad } }
        gradient: root.kind==="primary" && !root.down && !root.hovered && Theme.accentStops.length>1 ? primaryFill : null
        Gradient {
            id:primaryFill
            orientation:Gradient.Horizontal
            GradientStop { position:0; color:Theme.solid }
            GradientStop { position:Theme.accentStops.length===3?.5:1; color:Theme.solidMid }
            GradientStop { position:1; color:Theme.solidEnd }
        }
        color: {
            if (root.kind === "primary") return root.down ? Qt.darker(Theme.solid,1.3) : root.hovered ? Qt.darker(Theme.solid,1.1) : Theme.solid
            if (root.kind === "active" || root.down) return Theme.shade
            if (root.hovered) return Theme.hover
            return root.kind === "normal" ? Theme.paper : "transparent"
        }
        border.width: root.visualFocus ? 2 : root.kind === "normal" ? 1 : 0
        border.color: root.visualFocus ? Theme.accent : Theme.line
    }
}
