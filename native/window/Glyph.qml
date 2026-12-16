import QtQuick
import QtQuick.Shapes
Item {
    id: item
    required property string name
    property color color: Theme.muted
    property real thickness: 1.8
    implicitWidth: 18
    implicitHeight: width
    readonly property var paths: ({
        library: "M4 4H8V20H4Z M8 4H12V20H8 M14 5L18 4L22 19L18 20Z",
        clock: "M4 6 A10 10 0 1 1 2 13 M2 3 V8 H7 M12 6 V12 L16 14",
        file: "M5 3H14 L19 8V21H5Z M14 3V8H19 M8 14V16 M11 11V19 M14 12V18 M17 14V16",
        mic: "M8 6 A4 4 0 0 1 16 6 V11 A4 4 0 0 1 8 11Z M4 10V11 A8 8 0 0 0 20 11 V10 M12 19V22",
        wave: "M2 10V14M7 6V18M12 2V22M17 7V17M22 10V14",
        settings: "M3 6H9M15 6H21 M3 12H15M21 12H21 M3 18H6M12 18H21 M9 6 A2.5 2.5 0 1 0 14 6A2.5 2.5 0 1 0 9 6 M15 12 A2.5 2.5 0 1 0 20 12 A2.5 2.5 0 1 0 15 12 M6 18 A2.5 2.5 0 1 0 11 18 A2.5 2.5 0 1 0 6 18",
        search: "M17 10 A7 7 0 1 0 3 10 A7 7 0 1 0 17 10 M15 15L21 21",
        down: "M6 9L12 15L18 9", next: "M9 6L15 12L9 18", back: "M15 6L9 12L15 18",
        close: "M6 6L18 18M6 18L18 6", plus: "M5 12H19M12 5V19", check:"M4 12L9 17L20 6",
        copy: "M8 8H20V21H8Z M4 16V3H15",
        stop: "M6 6H18V18H6Z", play:"M7 4L20 12L7 20Z", pause:"M8 5V19M16 5V19",
        trash: "M3 6H21M9 6V3H15V6 M6 6L7 21H17L18 6M10 10V17M14 10V17",
        save: "M12 3V15 M7 10L12 15L17 10 M4 16V21H20V16",
        edit: "M4 16L17 3L21 7L8 20L3 21Z M14 6L18 10",
        retry: "M4 6 A10 10 0 1 1 2 13 M2 3 V8 H7",
        lock: "M5 10H19V21H5Z M8 10V6 A4 4 0 1 1 16 6V10 M12 14V16"
    })
    Shape {
        width: 24; height: 24
        transformOrigin: Item.TopLeft
        scale: item.width / 24
        ShapePath {
            strokeColor: item.color
            strokeWidth: item.thickness
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            fillColor: ["play","stop"].includes(item.name) ? item.color : "transparent"
            PathSvg { path: item.paths[item.name] || "" }
        }
    }
}
