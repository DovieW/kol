pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
ColumnLayout {
    id: dataPanel
    required property var host
    readonly property var cfg: host.config
    Layout.fillWidth: true; spacing: 16
    readonly property var org: host.status?.organization || {}
    property string reportStatus: ""
    property var usage: ({})
    property var recentErrors: []
    function refreshErrors() {
        host.call("diagnostics.recent", {}, data => {
            recentErrors = (data.events || []).slice().reverse()
            reportStatus = data.lastReport || ""
        })
    }
    function refresh() {
        host.call("history.usage",{},data=>usage=data || {})
        refreshErrors()
    }
    Component.onCompleted:refresh()
    Connections { target:dataPanel.host; function onRefreshHistory(){dataPanel.refresh()} }
    Panel {
        title: "Dictation history"
        Info { visible:dataPanel.usage.bytes!==undefined; text:"Saved audio · "+(Number(dataPanel.usage.bytes || 0)/1048576).toFixed(1)+" MB" }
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
                help: flag === "keepText" && !dataPanel.cfg.paste ? "Required for history-only dictation. Choose paste or copy in Shortcuts before turning this off." :
                      flag === "keepText" ? "Includes original and edited versions." : "Keep recordings to listen or retry."
                function changeAge(n) {
                    if (n===age) return
                    const save=()=>dataPanel.host.save({[days]:n},()=>dataPanel.refresh())
                    if (n>0 && (!age || n<age)) {
                        dataPanel.host.call("history.usage",{days:n},counts=>{
                            const extra=days==="audioDays" && counts?.expiringOriginals ?
                                " This also deletes "+counts.expiringOriginals+" original recording(s) moved from Kolboo. Return them to Kolboo first if you want to keep them." : ""
                            dataPanel.host.ask("Shorten retention","Permanently remove saved "+modelData[0].toLowerCase()+" for "+(counts?.[days] ?? "all matching")+" completed dictations older than "+n+" days?"+extra,save,true)
                        })
                    } else save()
                }
                Choice {
                    implicitWidth:145
                    model:["Never expire","7 days","30 days","90 days","Custom…"]
                    currentIndex:[0,7,30,90].includes(line.age)?[0,7,30,90].indexOf(line.age):4
                    onActivated:i=>{
                        currentIndex=Qt.binding(()=>[0,7,30,90].includes(line.age)?[0,7,30,90].indexOf(line.age):4)
                        if(i===4){daysField.visible=true;daysField.forceActiveFocus();daysField.selectAll()}
                        else line.changeAge([0,7,30,90][i])
                    }
                }
                Field {
                    id:daysField
                    implicitWidth:68; text:String(line.age)
                    visible:![0,7,30,90].includes(line.age)
                    validator:IntValidator{bottom:1;top:36500}
                    onEditingFinished:{
                        if(acceptableInput) line.changeAge(Number(text))
                        text=Qt.binding(()=>String(line.age))
                        visible=Qt.binding(()=>![0,7,30,90].includes(line.age))
                    }
                }
                Toggle {
                    checked: dataPanel.cfg[line.flag]
                    onClicked: dataPanel.host.save({[line.flag]:checked})
                }
            }
        }
        Setting {
            label: "Save canceled recordings"
            help: dataPanel.cfg.keepAudio ?
                "Keep canceled dictations as audio only. Choose Transcribe in history when you’re ready." :
                "Turn on Save audio to keep canceled recordings."
            Toggle {
                enabled: !!dataPanel.cfg.keepAudio
                checked: !!dataPanel.cfg.keepAudio && dataPanel.cfg.keepCanceledAudio !== false
                onClicked: dataPanel.host.save({keepCanceledAudio:checked})
            }
        }
        Info {
            Layout.fillWidth: true
            text: "Custom limits are in days. Failed items are kept for recovery according to your save settings. Deleting a dictation removes both text and audio."
        }
    }
    Panel {
        title: "Diagnostics"
        Setting {
            label: "Recent errors"
            help: "Local events remain available after retry until the log rotates."
            Tap { text: "Refresh"; onClicked: dataPanel.refreshErrors() }
        }
        Repeater {
            model: dataPanel.recentErrors.slice(0, 5)
            delegate: Info {
                required property var modelData
                Layout.fillWidth: true
                text: new Date(modelData.timestamp).toLocaleString() + " · " + modelData.event +
                      (modelData.reason === "Unknown" ? "" : " · " + modelData.reason) +
                      (modelData.context ? "\n" + modelData.context.split("/").join(" · ") : "")
            }
        }
        Setting {
            visible: !!dataPanel.org.diagnosticsAvailable
            label: "Send errors automatically"
            help: "Share your organization account ID (system username or custom ID, if configured), new Kol error codes, times, app version, OS and delivery details (Kol shortcut, action, focus checks and stage) with " + (dataPanel.org.name || "your organization") + ". Reports exclude transcripts, audio, clipboard contents and API keys. Paused when organization sync is off."
            Toggle {
                checked: !!dataPanel.org.providerId && dataPanel.cfg.diagnosticsProvider === dataPanel.org.providerId
                onClicked: dataPanel.host.save({diagnosticsProvider: checked ? dataPanel.org.providerId : "off"})
            }
        }
        Setting {
            visible: !!dataPanel.org.diagnosticsAvailable && !!dataPanel.org.enabled
            label: "Send recent errors"
            help: dataPanel.reportStatus || "Send up to 20 errors once, even if automatic reporting is off."
            Tap {
                text: "Send…"
                onClicked: {
                    const id = dataPanel.org.providerId
                    dataPanel.host.ask("Send recent errors?", "Share your current organization account ID (system username or custom ID, if configured) and up to 20 recent error codes, times, current Kol version, OS and delivery details including Kol shortcuts with " + dataPanel.org.name + "? No audio, transcripts or clipboard contents.", () => {
                        dataPanel.reportStatus = ""
                        dataPanel.host.call("diagnostics.send", {provider:id}, () => dataPanel.refreshErrors())
                    })
                }
            }
        }
        Setting {
            label: "Export local events"
            help: "Timing and status codes only. No audio, transcripts, clipboard contents or API keys."
            Tap { glyph: "save"; text: "Export"; onClicked: dataPanel.host.call("diagnostics", {}, result => dataPanel.host.exportAs("kol-diagnostics.json",dataPanel.host.bridge.pretty(result))) }
        }
    }
}
