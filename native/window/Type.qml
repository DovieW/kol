pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
Label {
    id: label
    property string leadingIcon: ""
    leftPadding: leadingIcon ? size + 11 : 0
    Loader {
        anchors.verticalCenter: parent.verticalCenter
        active: !!label.leadingIcon
        sourceComponent: Glyph {
            name: label.leadingIcon
            width: label.size + 4
            color: label.color
        }
    }
    property int size: 14
    property bool strong: false
    textFormat: Text.PlainText
    font.pixelSize: size
    font.weight: strong ? Font.DemiBold : Font.Normal
    color: strong ? Theme.heading : Theme.ink
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
}
