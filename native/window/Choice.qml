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
    property var details: []
    property string savedLabel: ""
    contentItem: Type { text: root.currentIndex < 0 && root.savedLabel ? root.savedLabel : root.displayText }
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
    // Simple primitives obey the scroll clip even in Qt's software renderer.
    indicator: Item {
        implicitWidth: 18
        implicitHeight: 18
        x: root.width - width - 10
        y: (root.height - height) / 2
        Rectangle { x: 3.2; y: 8; width: 7.5; height: 1.6; radius: 0.8; rotation: 45; color: Theme.muted }
        Rectangle { x: 7.4; y: 8; width: 7.5; height: 1.6; radius: 0.8; rotation: -45; color: Theme.muted }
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
