import QtQuick
import QtQuick.Layouts

GridLayout {
    id: item
    objectName: label
    required property string label
    property string glyph: ""
    property string help: ""
    property Component leadingActions
    property bool active: true
    property bool rightAlignControls: false
    // Editors with action buttons can reserve the same row width for every
    // control type. Short inputs stay against the right edge of that column.
    property real controlsWidth: 0
    default property alias options: inputs.data
    Layout.fillWidth: true
    columns: width > 0 && width < (controlsWidth || controls.implicitWidth) + (controlsWidth ? 146 : 150) &&
             (controlsWidth || controls.implicitWidth) > 100 ? 1 : 2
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
            Layout.alignment: item.controlsWidth || item.rightAlignControls ? Qt.AlignRight : Qt.AlignLeft
            Layout.preferredWidth: item.controlsWidth || -1
            Layout.maximumWidth: item.controlsWidth || -1
            Layout.minimumWidth: item.controlsWidth || -1
            spacing: item.controlsWidth ? 0 : 6
            Loader {
                active: !!item.leadingActions
                visible: active
                sourceComponent: item.leadingActions
            }
            Item { visible:item.controlsWidth>0; Layout.fillWidth:true }
            RowLayout {
                id: inputs; spacing: 6
                Accessible.name: item.label
                Accessible.description: item.help
            }
            enabled: item.active
            Accessible.name: item.label
            Accessible.description: item.help
        }
    ]
}
