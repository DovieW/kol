import QtQuick

Transition {
    enabled: Theme.animate
    NumberAnimation { property: "opacity"; from: 0.45; to: 1; duration: 115; easing.type: Easing.OutQuad }
}
