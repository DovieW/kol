pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
ComboBox {
    id: root
    wheelEnabled: false
    implicitWidth: 200
    implicitHeight: 38
    leftPadding: 12
    rightPadding: 34
    font.pixelSize: 14
    opacity: enabled ? 1 : 0.48
    property var icons: []
    property string fallbackIcon: ""
    property var details: []
    property string savedLabel: ""
    contentItem: Type { leadingIcon: root.icons[root.currentIndex] || root.fallbackIcon; text: root.currentIndex < 0 && root.savedLabel ? root.savedLabel : root.displayText }
    delegate: ItemDelegate {
        id: option
        required property int index
        width: ListView.view.width
        height: 36
        highlighted: root.highlightedIndex === option.index
        contentItem: RowLayout {
            spacing: 8
            Type {
                Layout.fillWidth: true
                leadingIcon: root.icons[option.index] || ""
                text: root.textAt(option.index)
                color: root.currentIndex === option.index ? Theme.accent : Theme.ink
                strong: root.currentIndex === option.index
            }
            Type {
                visible: !!text
                text: root.details?.[option.index] || ""
                size: 12; color: Theme.muted
            }
        }
        background: Rectangle {
            color: option.highlighted ? Theme.hover : Theme.paper
            radius: 6
        }
    }
    indicator: Glyph {
        name: "down"
        x: root.width - width - 10
        y: (root.height - height) / 2
    }
    background: Rectangle {
        color: Theme.paper
        radius: 9
        border.width: root.visualFocus ? 2 : 1
        border.color: root.visualFocus || root.down ? Theme.accent : Theme.line
    }
    popup: Popup {
        y: root.height + 4
        width: root.width
        padding: 5
        margins: 10
        implicitHeight: Math.min(contentItem.implicitHeight + padding * 2, 340)
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: root.popup.visible ? root.delegateModel : null
            currentIndex: root.highlightedIndex
            highlightMoveDuration: 0
            ScrollIndicator.vertical: ScrollIndicator {}
        }
        background: Rectangle { color: Theme.paper; border.color: Theme.line; radius: 10 }
    }
}
