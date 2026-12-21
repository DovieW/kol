pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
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
        stop()
        seekFraction = 0
        bars = []
        if (audio) host.bridge.waveformFor(audio)
    }
    Component.onCompleted: load()
    onAudioChanged: if (host) load()
    Connections {
        target: root.host.bridge
        function onWaveformReady(url, data) { if (url === root.audio) root.bars = data }
    }
    // Browsing history only needs PCM peaks. Start the multimedia backend
    // on demand, keeping the playhead usable before the first Play.
    property MediaPlayer player: null
    property real seekFraction: 0
    function seek(fraction) {
        seekFraction = Math.max(0, Math.min(1, fraction))
        if (player && player.duration) player.setPosition(seekFraction * player.duration)
    }
    function stop() {
        if (player) {
            player.stop()
            player.source = ""
            player.destroy()
            player = null
        }
    }
    function play() {
        if (!player) player = backend.createObject(root, {source:audio})
        if (player) player.play()
    }
    Component {
        id: backend
        MediaPlayer {
            audioOutput: AudioOutput {}
            onMediaStatusChanged: {
                if (mediaStatus === MediaPlayer.LoadedMedia && root.seekFraction > 0)
                    setPosition(root.seekFraction * duration)
            }
            onErrorOccurred: root.host.notice = "This recording couldn’t be played. Check your audio output."
        }
    }
    RowLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 14
        Tap {
            readonly property bool playing: !!root.player && root.player.playbackState === MediaPlayer.PlayingState
            glyph: playing ? "pause" : "play"
            tip: playing ? "Pause" : "Play"
            kind: "active"
            onClicked: playing ? root.player.pause() : root.play()
        }
        Slider {
            id: timeline
            padding: 0
            from: 0
            to: Math.max(0.001,root.seconds)
            value: progress * to
            stepSize: Math.min(5,to / 10)
            Accessible.name: "Recording position"
            Accessible.description: elapsed.text
            onMoved: root.seek(value/to)
            Keys.onPressed:event=>{
                if (event.key===Qt.Key_Home || event.key===Qt.Key_End) {
                    root.seek(event.key===Qt.Key_Home ? 0 : 1)
                    event.accepted=true
                }
            }
            Keys.onSpacePressed: {
                if (root.player?.playing) root.player.pause()
                else root.play()
            }
            handle: Item {}
            background: Rectangle {
                color:"transparent"
                radius:5
                border.width:timeline.visualFocus ? 2 : 0
                border.color:Theme.ink
            }
            Layout.fillWidth: true; Layout.fillHeight: true
            readonly property real progress: root.player && root.player.duration > 0 ? root.player.position / root.player.duration : root.seekFraction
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
            HoverHandler { cursorShape: Qt.PointingHandCursor }
        }
        Type {
            id:elapsed
            size: 12; color: Theme.muted
            text: Theme.duration(timeline.progress * root.seconds) + " / " + Theme.duration(root.seconds)
        }
    }
}
