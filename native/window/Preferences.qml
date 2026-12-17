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
    readonly property bool dirty: !setup && section === 1 && cleanup.dirty
    component ColorSetting: Setting {
        id: picker
        required property string key
        readonly property bool globalAccent: key === "accentColor"
        readonly property string value: root.cfg[key] || ""
        readonly property var stops: (value || Theme.baseAccent.toString()).split(",")
        function choose(index) {
            dialog.index = index
            dialog.selectedColor = stops[index]
            dialog.open()
        }
        ColorDialog {
            id: dialog
            property int index: 0
            title: picker.label
            onAccepted: {
                const colors = picker.stops.slice()
                colors[index] = selectedColor.toString()
                root.host.save({[picker.key]:colors.join(",")})
            }
        }
        Repeater {
            model: picker.stops
            delegate: Button {
                id: swatch
                required property int index
                required property string modelData
                implicitWidth: 32; implicitHeight: 32
                Accessible.name: "Choose " + picker.label.toLowerCase() + " " + modelData
                ToolTip.visible: hovered
                ToolTip.text: "Choose color · " + modelData
                background: Rectangle {
                    radius: 16; color: swatch.modelData
                    border.width: swatch.visualFocus || swatch.hovered ? 3 : 1
                    border.color: swatch.visualFocus || swatch.hovered ? Theme.ink : Theme.line
                }
                onClicked: picker.choose(index)
            }
        }
        Tap {
            visible: picker.globalAccent
            text: "Choose color"
            onClicked: picker.choose(0)
        }
        Tap {
            visible: picker.globalAccent && !Theme.blue
            text: "Reset"
            onClicked: root.host.save({accentColor:"#58a6ff"})
        }
        Choice {
            visible: !picker.globalAccent
            implicitWidth: 150
            model: ["App accent","Solid color","Gradient"]
            currentIndex: !picker.value ? 0 : picker.stops.length > 1 ? 2 : 1
            onActivated: i => {
                if (i === 1) {
                    currentIndex = Qt.binding(() => !picker.value ? 0 : picker.stops.length > 1 ? 2 : 1)
                    picker.choose(0)
                }
                else if (i === 0) root.host.save({[picker.key]:""})
                else if (picker.stops.length === 1)
                    root.host.save({[picker.key]:picker.stops[0] + ",#aa9aff"})
            }
        }
    }
    function refresh(file) {
        host.call("catalog.refresh",{file},data=>{host.setSnapshot(data);host.flash("Updated rewrite models.")})
    }
    FileDialog { id:catalogFile; nameFilters:["JSON files (*.json)"]; onAccepted: root.refresh(root.host.bridge.path(selectedFile)) }
    function setSection(next) {
        function go() { root.section = next; scroll.contentItem.contentY = 0 }
        if (dirty) host.ask("Discard edits", "Leave without saving your cleanup instructions?", () => { cleanup.reset(); go() }, true)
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
                    ShortcutsPanel { host: root.host; setup: root.setup; visible: root.setup || root.section === 3 }
                    Loader { Layout.fillWidth:true; active:root.section===7; visible:active; sourceComponent:Component { ProviderPanel { host:root.host; access:root.providerAccess } } }
                    CleanupPanel { id: cleanup; onManage:root.setSection(7); host: root.host; visible: root.section === 1 }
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
                    Words { host: root.host; visible: root.section === 2 }
                    AppRules { host: root.host; visible: root.section === 6 }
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
                        ColorSetting { key: "accentColor"; label: "App accent" }
                        Setting {
                            label: "Recording pill"
                            Choice {
                                model: ["Top","Bottom","Off"]
                                currentIndex: ["top","bottom","off"].indexOf(root.cfg.overlay)
                                onActivated: index => root.host.save({overlay:model[index].toLowerCase()})
                            }
                        }
                        Repeater {
                            model: ["style", "loadingStyle"]
                            delegate: ColumnLayout {
                                id: visual
                                Layout.fillWidth: true
                                spacing: 10
                                required property string modelData
                                readonly property bool recording: modelData === "style"
                                readonly property string current: root.cfg[modelData] || (recording ? "wave" : "sine")
                                readonly property string colorKey: recording ? "recordingColor" : "loadingColor"
                                readonly property string paletteValue: root.cfg[colorKey] || Theme.baseAccent.toString()
                                Setting {
                                    label: visual.recording ? "Recording style" : "Loading indicator"
                                    Rectangle {
                                        implicitWidth: 104; implicitHeight: 32; radius: 16; color: "#161b22"
                                        Image {
                                            id: demo
                                            anchors.fill: parent
                                            cache: false
                                            property int frame: 0
                                            source: "image://indicator/" + visual.current + (visual.recording ? "/record/" : "/load/") + frame
                                                    + "/" + visual.paletteValue.replace(/#/g,"x")
                                            NumberAnimation on frame {
                                                running: demo.visible && !root.cfg.reduceMotion && root.section === 4
                                                from: 0; to: 3000; duration: 3000; loops: Animation.Infinite
                                            }
                                        }
                                    }
                                    Choice {
                                        readonly property var styles: ["wave","sine","dots","level","studio","line"]
                                        model: ["Waveform","Sine wave","Pulsing dots","Level meter","Studio bars","Dotted line"]
                                        currentIndex: styles.indexOf(visual.current)
                                        onActivated: i => root.host.save({[visual.modelData]:styles[i]})
                                    }
                                }
                                ColorSetting {
                                    key: visual.colorKey
                                    label: visual.recording ? "Recording color" : "Loading color"
                                }
                            }
                        }
                        Setting {
                            label:"Recording time"
                            Toggle {checked:!!root.cfg.timer;onClicked:root.host.save({timer:checked})}
                        }
                        Setting {
                            label:"Show controls on hover"
                            help:"Point at the pill to finish or cancel a recording."
                            Toggle {checked:root.cfg.hoverControls !== false;onClicked:root.host.save({hoverControls:checked})}
                        }
                        Setting {
                            label:"Audio activity"
                            Toggle {checked:root.cfg.meter !== false;onClicked:root.host.save({meter:checked})}
                        }
                        Setting {
                            label:"Show status words"
                            help:"Show “Transcribing…” and “Pasting…” beside the loading indicator."
                            Toggle {checked:!!root.cfg.statusWords;onClicked:root.host.save({statusWords:checked})}
                        }
                        Setting {
                            label:"Show dictated words"
                            help:"Show up to two lines of what you say as text becomes available."
                            Toggle {checked:root.cfg.preview;onClicked:root.host.save({preview:checked})}
                        }
                        Setting {
                            label: "Pill size"
                            active: root.cfg.overlay !== "off"
                            Slider {
                                id: scaleControl
                                from: 75; to: 200; stepSize: 5
                                value: root.cfg.scale
                                onPressedChanged: if (!pressed) root.host.save({scale: Math.round(value)})
                                onMoved: if (!pressed) root.host.save({scale: Math.round(value)})
                            }
                            Type { text: Math.round(scaleControl.value) + "%" }
                        }
                        Setting {
                            label: "Reduce motion"
                            Toggle { checked: root.cfg.reduceMotion; onClicked: root.host.save({reduceMotion:checked}) }
                        }
                        Setting {
                            label: "Start Kol at login"
                            help: "Keep shortcuts ready without opening a window."
                            Toggle { checked: root.cfg.startAtLogin; onClicked: root.host.save({startAtLogin:checked}) }
                        }
                    }
                    DataPanel { host: root.host; visible: root.section === 5 }
                    ImportPanel { host: root.host; visible: root.setup || root.section === 5 }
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
