import QtQuick
import QtQuick.Layouts
Panel {
    id: form
    required property var host
    readonly property var microphones: host.devices
    readonly property bool testing: !!host.status.test && !!host.status.recording
    title: "Microphone"
    RowLayout {
        Layout.fillWidth: true
        spacing: 10
        Choice {
            Layout.fillWidth: true
            enabled: !form.host.status.busy
            model: ["System default"].concat(form.microphones.map(d => d.name))
            currentIndex: !form.host.config.device ? 0 : model.length && form.microphones.some(d => d.id === form.host.config.device) ? 1 + form.microphones.findIndex(d => d.id === form.host.config.device) : -1
            displayText: currentIndex < 0 ? "Microphone disconnected" : currentText
            onActivated: index => form.host.save({device:index ? form.microphones[index-1].id : ""})
        }
        Tap {
            text: form.testing ? "Stop test" : "Test mic"
            glyph: form.testing ? "stop" : "mic"
            enabled: form.testing || !form.host.status.busy
            onClicked: form.host.call("record", {command:form.testing ? "stop" : "test"})
        }
    }
    Rectangle {
        color: Theme.line; radius: 3; implicitHeight: 6
        Layout.fillWidth: true
        visible: form.testing
        Rectangle { height: parent.height; radius: 3; color: Theme.solid; width: parent.width * Math.min(1,Math.max(0,...(form.host.levels.bars || []))) }
    }
    Info { Layout.fillWidth: true; text: "10-second test · No upload. Test audio is discarded." }
    onVisibleChanged: if (!visible && testing) host.call("test.end")
    Component.onDestruction: if (host && testing) host.call("test.end")
}
