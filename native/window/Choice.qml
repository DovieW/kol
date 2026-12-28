pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
ComboBox {
    id: root
    wheelEnabled: false
    implicitWidth: 200
    implicitHeight: 38
    verticalPadding: 0
    leftPadding: 12
    rightPadding: 34
    font.pixelSize: 14
    opacity: enabled ? 1 : 0.48
    property var icons: []
    property string fallbackIcon: ""
    property var details: []
    property int dividerBefore: -1
    property string savedLabel: ""
    property string tip: ""
    hoverEnabled: true
    Hint { target: root; text: root.tip; suppressed: root.down }
    contentItem: Type { leadingIcon: root.icons[root.currentIndex] || root.fallbackIcon; text: root.currentIndex < 0 && root.savedLabel ? root.savedLabel : root.displayText }
    delegate: ItemDelegate {
        id: option
        required property int index
        width: ListView.view.width
        height: 36
        // Basic.ItemDelegate pads all four sides by 12. Without this override
        // a 36px row has only 12px for the text and its baseline is displaced.
        verticalPadding: 0
        horizontalPadding: 12
        Accessible.name: root.textAt(index) + (root.details?.[index] ? ", " + root.details[index] : "")
        highlighted: root.highlightedIndex === option.index
        contentItem: RowLayout {
            spacing: 8
            Type {
                Layout.fillHeight: true
                Layout.fillWidth: true
                leadingIcon: root.icons[option.index] || ""
                text: root.textAt(option.index)
                color: root.currentIndex === option.index ? Theme.accent : Theme.ink
                strong: root.currentIndex === option.index
            }
            Type {
                Layout.fillHeight: true
                visible: !!text
                text: root.details?.[option.index] || ""
                size: 12; color: Theme.muted
            }
        }
        background: Rectangle {
            color: option.highlighted ? Theme.hover : Theme.paper
            radius: 6
            Rectangle {
                visible: option.index === root.dividerBefore
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width-16; height: 1
                color: Theme.line
            }
        }
    }
    indicator: Glyph {
        name: "down"
        x: root.width - width - 10
        y: (root.height - height) / 2
    }
    background: Rectangle {
        color: root.hovered ? Theme.hover : Theme.buttonFill
        radius: 9
        border.width: root.visualFocus || root.down ? 2 : 0
        border.color: root.visualFocus || root.down ? Theme.accent : Theme.line
    }
    popup: Popup {
        enter: Appear {}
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
