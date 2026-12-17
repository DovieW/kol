import QtQuick
import QtQuick.Layouts
Panel {
    id: form
    required property var host
    readonly property bool testing: !!host.status.test && !!host.status.recording
    title: "Microphone"
    RowLayout {
        Layout.fillWidth: true
        spacing: 10
        Choice {
            Layout.fillWidth: true
            model: form.host.micOptions
            currentIndex: !form.host.config.device ? 0 : form.host.micIndex < 0 ? -1 : form.host.micIndex + 1
            displayText: currentIndex < 0 ? "Microphone disconnected" : currentText
            onActivated: index => form.host.selectMic(index)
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
    Info { Layout.fillWidth: true; text: form.host.status.busy ? "Changes apply to the next recording." : "Choose a microphone to keep using it when the system default changes." }
    onVisibleChanged: if (!visible && testing) host.call("test.end")
    Component.onDestruction: if (host && testing) host.call("test.end")
}
