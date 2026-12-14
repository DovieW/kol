pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtMultimedia
Rectangle {
    id: root
    required property var host
    required property string audio
    required property real seconds
    property var bars: []
    color: Theme.canvas
    radius: 11
    implicitHeight: 66
    function load() {
        player.stop()
        bars = []
        if (audio) host.bridge.waveformFor(audio)
    }
    Component.onCompleted: load()
    onAudioChanged: if (host) load()
    Connections {
        target: root.host.bridge
        function onWaveformReady(url, data) { if (url === root.audio) root.bars = data }
    }
    MediaPlayer {
        id: player
        source: root.audio
        audioOutput: AudioOutput {}
        onErrorOccurred: root.host.notice = "This recording couldn’t be played. Check your audio output."
    }
    RowLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 14
        Tap {
            readonly property bool playing: player.playbackState === MediaPlayer.PlayingState
            glyph: playing ? "pause" : "play"
            tip: playing ? "Pause" : "Play"
            kind: "active"
            onClicked: playing ? player.pause() : player.play()
        }
        Item {
            id: timeline
            Layout.fillWidth: true; Layout.fillHeight: true
            readonly property real progress: player.duration > 0 ? player.position / player.duration : 0
            readonly property int count: Math.max(1, Math.floor(width / 4))
            Repeater {
                model: timeline.count
                Rectangle {
                    required property int index
                    height: Math.max(3, 34 * (root.bars[Math.floor(index * root.bars.length / timeline.count)] || 0))
                    anchors.verticalCenter: parent.verticalCenter
                    width: 2.5; radius: 1.25
                    x: index * 4
                    color: index / timeline.count < timeline.progress ? Theme.accent : Theme.muted
                    opacity: index / timeline.count < timeline.progress ? 1 : 0.56
                }
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onPressed: mouse => player.setPosition(Math.floor(mouse.x / width * player.duration))
                onPositionChanged: mouse => { if (pressed) player.setPosition(Math.max(0,Math.min(1,mouse.x / width)) * player.duration) }
            }
        }
        Type {
            size: 12; color: Theme.muted
            text: Theme.duration(player.position / 1000) + " / " + Theme.duration(root.seconds)
        }
    }
}
