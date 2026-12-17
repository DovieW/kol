pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root
    required property var host
    property bool setup: false
    property int section: 0
    property var providerAccess: ({})
    Component.onCompleted: host.call("mods.status",{},data=>{
        providerAccess = data
        Theme.discover(data)
    },()=>Theme.discover({}),true)
    readonly property var cfg: host.config
    readonly property bool dirty: !setup && section === 1 && (cleanup.item as CleanupPanel)?.dirty === true
    // Keep visited panels alive for unsaved fields, but defer their first layout.
    component Section: Loader {
        required property int page
        property bool visited: false
        Layout.fillWidth: true
        visible: root.section === page
        active: visible || visited
        onLoaded: visited = true
    }
    Loader {
        id: comparison
        active: false
        sourceComponent: IndicatorComparison { host: root.host }
    }
    function refresh(file) {
        host.call("catalog.refresh",{file},data=>{host.setSnapshot(data);host.flash("Updated rewrite models.")})
    }
    FileDialog { id:catalogFile; nameFilters:["JSON files (*.json)"]; onAccepted: root.refresh(root.host.bridge.path(selectedFile)) }
    function setSection(next) {
        function go() { root.section = next; scroll.contentItem.contentY = 0 }
        if (dirty) host.ask("Discard edits", "Leave without saving your cleanup instructions?", () => { (cleanup.item as CleanupPanel).reset(); go() }, true)
        else go()
    }
    RowLayout {
        anchors.fill: parent; spacing: 0
        Rectangle {
            Layout.fillHeight: true; Layout.preferredWidth: 196
            visible: !root.setup
            color: Theme.paper
            Rectangle { anchors.right: parent.right; height: parent.height; width: 1; color: Theme.line }
            ColumnLayout {
                anchors.fill: parent; anchors.margins: 16; spacing: 6
                Type { text: "Settings"; size: 19; strong: true; Layout.leftMargin: 10; Layout.bottomMargin: 12 }
                Repeater {
                    model: ["Dictation","Cleanup","Vocabulary","Shortcuts","Appearance","Data & privacy","App rules","AI providers"]
                    delegate: Tap {
                        required property int index
                        required property string modelData
                        Layout.fillWidth: true
                        text: modelData
                        kind: root.section === index ? "active" : "quiet"
                        onClicked: root.setSection(index)
                    }
                }
                Item { Layout.fillHeight: true }
                Tap { text: "Done"; Layout.fillWidth: true; onClicked: root.host.switchTo(root.host.previous) }
                Type { Layout.alignment: Qt.AlignHCenter; size: 12; color: Theme.muted; text: "Kol " + (root.host.status.version || "") }
            }
        }
        ColumnLayout {
            Layout.fillHeight: true; Layout.fillWidth: true; spacing: 0
            ScrollView {
                id: scroll
                Layout.fillHeight: true; Layout.fillWidth: true
                clip: true
                contentWidth: availableWidth
                contentHeight: column.implicitHeight + 48
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    id: column
                    x: (scroll.availableWidth - width) / 2; y: 24
                    width: Math.min(630, scroll.availableWidth - 40)
                    spacing: 16
                    ColumnLayout {
                        visible: root.setup
                        Layout.fillWidth: true; spacing: 7
                        Type { text: "Make Kol yours"; strong: true; size: 26; font.letterSpacing: -0.6 }
                        Info {
                            Layout.fillWidth: true; size: 14
                            text: "No account required. Use your provider’s key for dictation, or skip setup for now. Text and audio are saved locally by default."
                        }
                    }
                    VoiceSetup { setup: root.setup; onManage:root.setSection(7); host: root.host; visible: root.section === 0 }
                    AudioSetup { host: root.host; visible: root.section === 0 }
                    Panel {
                        visible: !root.setup && root.section === 0
                        Setting {
                            label: "Language hint"
                            help: "Auto-detect, or enter a two-letter language code such as en or he."
                            Field {
                                id: language
                                implicitWidth: 96; text: root.cfg.language
                                maximumLength: 4
                                onEditingFinished: {
                                    const value = text.trim().toLowerCase() || "auto"
                                    if (value !== root.cfg.language) root.host.save({language:value})
                                    text = Qt.binding(() => root.cfg.language)
                                }
                            }
                        }
                    }
                    Section { page: root.setup ? 0 : 3; sourceComponent: Component { ShortcutsPanel { host: root.host; setup: root.setup } } }
                    Loader { Layout.fillWidth:true; active:root.section===7; visible:active; sourceComponent:Component { ProviderPanel { host:root.host; access:root.providerAccess } } }
                    Section { id: cleanup; page: 1; sourceComponent: Component { CleanupPanel { onManage:root.setSection(7); host: root.host } } }
                    Panel {
                        visible:root.section===7
                        title:"Model catalog"
                        Setting {
                            label:"Check on launch"
                            help:"Fetch model metadata from models.dev once a day. No keys or recordings are sent."
                            Toggle { checked:root.cfg.autoCatalog; onClicked:root.host.save({autoCatalog:checked}) }
                        }
                        RowLayout {
                            Tap { text:"Update now"; onClicked:root.refresh("") }
                            Tap { text:"Import JSON"; onClicked:catalogFile.open() }
                        }
                    }
                    Section { page: 2; sourceComponent: Component { Words { host: root.host } } }
                    Section { page: 6; sourceComponent: Component { AppRules { host: root.host } } }
                    Panel {
                        visible: root.section === 4
                        title: "Appearance"
                        Setting {
                            label: "Theme"
                            Choice {
                                model: ["System","Light","Dark"]
                                currentIndex: ["system","light","dark"].indexOf(root.cfg.theme)
                                onActivated: index => root.host.save({theme:model[index].toLowerCase()})
                            }
                        }
                        ColorSetting { host:root.host; key: "accentColor"; label: "App accent" }
                        Setting {
                            label: "Recording overlay"
                            help: root.cfg.overlay==="off" ? "Off" : "Compare styles, colors, shape and controls."
                            Tap { text:"Style overlay"; glyph:"wave"; onClicked:{ comparison.active=true; (comparison.item as IndicatorComparison).open() } }
                        }
                        Setting {
                            label: "Start Kol at login"
                            help: "Keep shortcuts ready without opening a window."
                            Toggle { checked: root.cfg.startAtLogin; onClicked: root.host.save({startAtLogin:checked}) }
                        }
                    }
                    Section { page: 5; sourceComponent: Component { DataPanel { host: root.host } } }
                    Section { page: root.setup ? 0 : 5; sourceComponent: Component { ImportPanel { host: root.host } } }
                }
            }
            Rectangle {
                visible: root.setup
                implicitHeight: 74; Layout.fillWidth: true; color: Theme.paper
                Rectangle { width: parent.width; height: 1; color: Theme.line }
                RowLayout {
                    anchors.centerIn: parent
                    width: column.width
                    Info { Layout.fillWidth: true; text: "You can change these anytime in Settings." }
                    Tap {
                        text: "Continue"; kind: "primary"
                        enabled: !root.host.status.busy
                        onClicked: root.host.save({onboarded:true}, () => root.host.switchTo("history"))
                    }
                }
            }
        }
    }
}
