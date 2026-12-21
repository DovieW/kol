import QtQuick
import QtQuick.Layouts
Rectangle {
    id: panel
    objectName: title
    default property alias contents: column.data
    property int inset: 22
    property string glyph: ""
    property string title: ""
    Layout.fillWidth: true
    color: Theme.paper
    radius: 14
    border.color: Theme.line
    implicitHeight: column.implicitHeight + inset * 2
    implicitWidth: column.implicitWidth + inset * 2
    children: [
        ColumnLayout {
            id: column
            width: panel.width - panel.inset * 2
            x: panel.inset
            y: panel.inset
            spacing: 16
            Type { leadingIcon: panel.glyph; text: panel.title; visible: !!text; strong: true; size: 17 }
        }
    ]
}
