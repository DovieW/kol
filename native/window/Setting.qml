import QtQuick
import QtQuick.Layouts

RowLayout {
    id: item
    required property string label
    property string help: ""
    property bool active: true
    default property alias options: controls.data
    Layout.fillWidth: true
    spacing: 16
    children: [
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 130
            spacing: 4
            Type { Layout.fillWidth: true; text: item.label; strong: true; wrapMode: Text.Wrap }
            Info { Layout.fillWidth: true; text: item.help; visible: !!text }
        },
        RowLayout { id: controls; spacing: 6; enabled: item.active }
    ]
}
