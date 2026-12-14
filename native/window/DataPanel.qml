pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
ColumnLayout {
    id: dataPanel
    required property var host
    readonly property var cfg: host.config
    Layout.fillWidth: true; spacing: 16
    Panel {
        title: "Dictation history"
        Info {
            Layout.fillWidth: true
            text: "New dictations are stored on this computer. Turning off saving affects future recordings only. Shorter time limits also remove existing completed items. File transcription projects have separate storage."
        }
        Repeater {
            model: [["Text","keepText","textDays"],["Audio","keepAudio","audioDays"]]
            delegate: Setting {
                id: line
                required property var modelData
                readonly property string flag: modelData[1]
                readonly property string days: modelData[2]
                readonly property int age: dataPanel.cfg[days] || 0
                label: "Save " + modelData[0].toLowerCase()
                help: flag === "keepText" ? "Includes original and edited versions." : "Keep recordings to listen or retry."
                Tap {
                    text: line.age ? line.age + " days" : "Forever"
                    kind: "quiet"; compact: true
                    onClicked: daysField.forceActiveFocus()
                }
                Field {
                    id: daysField
                    implicitWidth: 72; text: String(line.age)
                    validator: IntValidator { bottom: 0; top: 36500 }
                    onEditingFinished: {
                        const n = Number(text)
                        text = Qt.binding(() => String(line.age))
                        if (n === line.age) return
                        const save = () => dataPanel.host.save({[line.days]:n})
                        if (n > 0 && (!line.age || n < line.age)) {
                            dataPanel.host.ask("Shorten retention", "Permanently remove saved " + line.modelData[0].toLowerCase() + " for completed dictations older than " + n + " days?", save, true)
                        } else save()
                    }
                }
                Toggle {
                    checked: dataPanel.cfg[line.flag]
                    onClicked: dataPanel.host.save({[line.flag]:checked})
                }
            }
        }
        Info {
            Layout.fillWidth: true
            text: "Enter a number of days, or 0 for no expiry. Failed items are kept for recovery according to your save settings. Deleting a dictation removes both text and audio."
        }
    }
    Panel {
        title: "Diagnostics"
        Setting {
            label: "Export local events"
            help: "Timing and status codes only. No audio, transcripts, API keys or automatic reports."
            Tap { glyph: "save"; text: "Export"; onClicked: dataPanel.host.call("diagnostics", {}, result => dataPanel.host.exportAs("kol-diagnostics.json",dataPanel.host.bridge.pretty(result))) }
        }
    }
}
