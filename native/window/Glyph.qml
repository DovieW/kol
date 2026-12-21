import QtQuick

Item {
    id: glyph
    required property string name
    property color color: Theme.muted
    implicitWidth: 18
    implicitHeight: width
    readonly property string icon: ({
        clock:"history", file:"file-audio", wave:"audio-lines", appearance:"palette",
        rules:"workflow", features:"sliders-horizontal", cleanup:"sparkles", provider:"server",
        up:"chevron-up", down:"chevron-down", next:"chevron-right", back:"chevron-left",
        close:"x", stop:"square", trash:"trash-2", save:"download", edit:"pencil",
        retry:"rotate-ccw", meeting:"users", shared:"layers", filter:"list-filter"
    })[name] || name
    Image {
        anchors.fill: parent
        source: !glyph.icon ? "" : Theme.nativeIcons ?
            "image://glyph/" + glyph.icon + "/" + glyph.color.toString().slice(1) :
            Qt.resolvedUrl("icons/" + glyph.icon + ".svg")
        sourceSize.width: Math.ceil(glyph.width * Math.max(2,Screen.devicePixelRatio))
        sourceSize.height: Math.ceil(glyph.height * Math.max(2,Screen.devicePixelRatio))
        fillMode: Image.PreserveAspectFit
        mipmap: true
    }
}
