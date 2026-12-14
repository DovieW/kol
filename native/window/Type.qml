import QtQuick
import QtQuick.Controls
Label {
    property int size: 14
    property bool strong: false
    textFormat: Text.PlainText
    font.pixelSize: size
    font.weight: strong ? Font.DemiBold : Font.Normal
    color: Theme.ink
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
}
