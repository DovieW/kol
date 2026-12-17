pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Setting {
    id: picker
    required property var host
    required property string key
    readonly property bool globalAccent: key === "accentColor"
    readonly property string value: host.config[key] || (globalAccent ? "#58a6ff" : "")
    readonly property var stops: (value || Theme.baseAccent.toString()).split(",")
    readonly property var presets: [
        ["Blue","#58a6ff"], ["Teal","#25b5ae"], ["Green","#48bc78"], ["Amber","#f5ae42"],
        ["Coral","#ff785f"], ["Rose","#ee70a2"], ["Violet","#a78bfa"], ["Silver","#c6ced8"]
    ]
    function choose(index) {
        menu.close()
        dialog.index = index
        dialog.selectedColor = stops[Math.max(0,index)]
        dialog.open()
    }
    function save(color) {
        menu.close()
        host.save({[key]:color})
    }
    ColorDialog {
        id: dialog
        property int index: 0
        title: picker.label
        onAccepted: {
            const colors = index < 0 ? [] : picker.stops.slice()
            colors[Math.max(0,index)] = selectedColor.toString()
            picker.save(colors.join(","))
        }
    }
    Button {
        id: trigger
        implicitWidth: picker.globalAccent ? 200 : 154; implicitHeight: 38
        text: !picker.value ? "App accent" : picker.stops.length > 1 ? "Gradient"
            : picker.presets.find(entry=>entry[1]===picker.value)?.[0] || "Custom"
        Accessible.name: picker.label + " · " + text
        background: Rectangle {
            color: trigger.hovered ? Theme.hover : Theme.paper
            border.color: trigger.visualFocus ? Theme.accent : Theme.line
            radius: 9
        }
        contentItem: RowLayout {
            spacing: 7
            Repeater {
                model: picker.stops
                delegate: Rectangle {
                    required property string modelData
                    implicitWidth: 18; implicitHeight: 18; radius: 9
                    color: modelData; border.color: Theme.line
                }
            }
            Type { Layout.fillWidth: true; text: trigger.text }
            Glyph { name: "down" }
        }
        onClicked: menu.open()
    }
    Popup {
        id: menu
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 408; padding: 20; modal: true; focus: true
        background: Rectangle { color: Theme.paper; border.color: Theme.line; radius: 14 }
        contentItem: ColumnLayout {
            spacing: 12
            RowLayout {
                Type { Layout.fillWidth: true; text: picker.label; size: 18; strong: true }
                Tap { glyph:"close"; tip:"Close"; kind:"quiet"; compact:true; onClicked:menu.close() }
            }
            Tap {
                visible: !picker.globalAccent
                Layout.fillWidth: true
                text: "Follow app accent"
                kind: !picker.value ? "active" : "normal"
                onClicked: picker.save("")
            }
            GridLayout {
                columns: 4; rowSpacing: 6; columnSpacing: 6
                Repeater {
                    model: picker.presets
                    delegate: Button {
                        id: swatch
                        required property var modelData
                        Layout.fillWidth: true; Layout.preferredWidth: 84; implicitHeight: 70
                        text: modelData[0]
                        highlighted: picker.value === modelData[1]
                        background: Rectangle {
                            radius: 10
                            color: swatch.highlighted ? Theme.shade : swatch.hovered ? Theme.hover : Theme.paper
                            border.color: swatch.visualFocus || swatch.highlighted ? Theme.accent : Theme.line
                        }
                        contentItem: ColumnLayout {
                            spacing: 4
                            Rectangle {
                                Layout.alignment: Qt.AlignHCenter
                                implicitWidth: 27; implicitHeight: 27; radius: 14
                                color: swatch.modelData[1]
                                Glyph { anchors.centerIn: parent; name:"check"; color:"#101820"; visible:swatch.highlighted }
                            }
                            Type { Layout.alignment: Qt.AlignHCenter; size: 13; text: swatch.text }
                        }
                        onClicked: picker.save(modelData[1])
                    }
                }
            }
            RowLayout {
                visible: !picker.globalAccent
                Repeater {
                    model: [["Ocean","#38d5cb,#599aff"],["Sunset","#ffae52,#ee629c"],["Aurora","#77d9eb,#58a6ff,#aa9aff"]]
                    delegate: Button {
                        id: gradientButton
                        required property var modelData
                        Layout.fillWidth: true; implicitHeight: 52
                        text: modelData[0]
                        readonly property var colors: modelData[1].split(",")
                        background: Rectangle {
                            radius: 9; color: gradientButton.hovered ? Theme.hover : Theme.paper
                            border.color: gradientButton.visualFocus || picker.value === gradientButton.modelData[1] ? Theme.accent : Theme.line
                        }
                        contentItem: ColumnLayout {
                            Rectangle {
                                Layout.fillWidth: true; implicitHeight: 10; radius: 5
                                gradient: Gradient {
                                    orientation: Gradient.Horizontal
                                    GradientStop { position: 0; color: gradientButton.colors[0] }
                                    GradientStop { position: gradientButton.colors.length === 3 ? .5 : 1; color: gradientButton.colors[1] }
                                    GradientStop { position: 1; color: gradientButton.colors[2] || gradientButton.colors[1] }
                                }
                            }
                            Type { Layout.alignment: Qt.AlignHCenter; text: gradientButton.text; size: 13 }
                        }
                        onClicked: picker.save(modelData[1])
                    }
                }
            }
            RowLayout {
                Tap { text:"Custom…"; Layout.fillWidth:true; onClicked:picker.choose(-1) }
                Repeater {
                    model: picker.stops.length > 1 ? picker.stops : []
                    delegate: Button {
                        id: stop
                        required property int index
                        required property string modelData
                        implicitWidth: 32; implicitHeight: 32
                        Accessible.name: "Edit gradient color " + (index+1)
                        ToolTip.visible: hovered; ToolTip.text: Accessible.name
                        background: Rectangle { radius:16; color:stop.modelData; border.color:stop.visualFocus ? Theme.ink : Theme.line }
                        onClicked: picker.choose(index)
                    }
                }
            }
        }
    }
}
