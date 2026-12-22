import QtQuick
import QtQuick.Layouts

GridLayout {
    id: item
    objectName: label
    required property string label
    property string glyph: ""
    property string help: ""
    property bool active: true
    property bool rightAlignControls: false
    default property alias options: controls.data
    Layout.fillWidth: true
    columns: width > 0 && width < controls.implicitWidth + 150 && controls.implicitWidth > 100 ? 1 : 2
    columnSpacing: 16
    rowSpacing: 8
    children: [
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 130
            spacing: 4
            Type { Layout.fillWidth: true; text: item.label; leadingIcon: item.glyph; strong: true; wrapMode: Text.Wrap }
            Info { Layout.fillWidth: true; text: item.help; visible: !!text }
        },
        RowLayout {
            id: controls
            Layout.alignment: item.rightAlignControls ? Qt.AlignRight : Qt.AlignLeft
            spacing: 6
            enabled: item.active
            Accessible.name: item.label
            Accessible.description: item.help
        }
    ]
}
