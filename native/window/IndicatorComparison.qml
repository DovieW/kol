pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: panel
    required property var host
    readonly property var styles: ["wave","sine","dots","level","studio","line"]
    readonly property var names: ["Waveform","Sine wave","Pulsing dots","Level meter","Studio bars","Dotted line"]
    property var changes: ({})
    readonly property var config: Object.assign({pillShape:"capsule",visualSensitivity:100,hoverControls:true,
        loadingStyle:"sine",meter:true,timer:false,style:"wave",scale:100},host.config,changes)
    readonly property real rounding: config.pillShape==="square" ? .08 : config.pillShape==="rounded" ? .28 : .5
    property bool showRecording: true
    property int frame: 0
    property var levels: []
    property string notice: ""
    property int request: 0
    property bool saving: false
    function save(patch) {
        changes = Object.assign({}, changes, patch)
        if (patch.timer!==undefined || patch.meter!==undefined || patch.recordingColor!==undefined) showRecording=true
        if (patch.statusWords!==undefined || patch.loadingColor!==undefined) showRecording=false
    }
    function useRecording() {
        const token = ++request
        if (levels.length) { levels = []; notice = ""; return }
        showRecording = true
        notice = "Reading local levels…"
        host.call("overlay.levels",{},data=>{
            if (token !== request) return
            levels = data
            notice = data.length ? "Last dictation · local levels only" : "No saved audio. Using simulation."
        },()=>{if (token===request) notice="Audio unavailable. Using simulation."},true)
    }
    readonly property string peaks: {
        if (!levels.length || !visible) return ""
        const pos = (frame * .084) % levels.length
        let result = ""
        for (let i=0; i<28; ++i) {
            const t = pos + i
            const left = Math.floor(t)
            const a = levels[left % levels.length]
            const b = levels[(left+1) % levels.length]
            result += Math.round(a+(b-a)*(t-left)).toString(16).padStart(2,"0")
        }
        return result
    }
    function source(style, recording) {
        if (!visible) return ""
        const color = (recording ? config.recordingColor : config.loadingColor) || Theme.baseAccent.toString()
        return "image://indicator/"+style+(recording?"/record/":"/load/")+frame+"/"
            +color.replace(/#/g,"x")+"/wide/"+config.visualSensitivity+"/"+(recording ? peaks : "")
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(1016,parent.width-24); height: Math.min(660,parent.height-24)
    padding: 20; modal: true; focus: true
    closePolicy: saving ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onAboutToShow: {
        changes = {}; notice = ""; showRecording = true
        options.contentItem.contentY = 0
    }
    onClosed: { request++; levels = [] }
    NumberAnimation on frame {
        running: panel.visible && !panel.config.reduceMotion
        from: 0; to: 12000; duration: 12000; loops: Animation.Infinite
    }
    background: Rectangle { color: Theme.paper; radius: 16; border.color: Theme.line }
    component SwitchSetting: Setting {
        id: setting
        required property string key
        Toggle {
            checked: !!panel.config[setting.key]
            Accessible.name: setting.label
            onClicked: panel.save({[setting.key]:checked})
        }
    }
    contentItem: ColumnLayout {
        spacing: 12
        RowLayout {
            Type { text:"Style overlay"; strong:true; size:21; Layout.fillWidth:true }
            Info { text: panel.notice || "Simulated audio" }
            Tap {
                text: panel.levels.length ? "Use simulated audio" : "Use last recording"
                glyph: "wave"
                onClicked: panel.useRecording()
            }
        }
        RowLayout {
            Layout.fillWidth:true; Layout.fillHeight:true; spacing:16
            ColumnLayout {
                Layout.fillWidth:true; Layout.fillHeight:true; Layout.minimumWidth:330; spacing:6
                Rectangle {
                    id: stage
                    Layout.fillWidth:true; Layout.fillHeight:true
                    Layout.minimumHeight:76; Layout.preferredHeight:145
                    radius:14; color:Theme.canvas; border.color:Theme.line
                    Column {
                        anchors.centerIn:parent; spacing:5
                        anchors.verticalCenterOffset: panel.config.overlay==="off" ? 0 :
                            (panel.config.overlay==="top" ? -1 : 1)*Math.max(0,(stage.height-height*scale-24)/2)
                        scale:Math.min(panel.config.scale/100, (stage.width-12)/width, (stage.height-8)/height)
                        Info {
                            anchors.horizontalCenter:parent.horizontalCenter
                            visible:!!panel.config.preview && panel.config.overlay==="bottom"
                            text:"Your dictated words appear here."
                        }
                        Rectangle {
                            id: pill
                            width:230; height:50; radius:height*panel.rounding; color:"#161b22"
                            visible:panel.config.overlay!=="off"
                            readonly property bool controls: hover.hovered && !!panel.config.hoverControls
                            HoverHandler { id:hover }
                            Row {
                                anchors.centerIn:parent; spacing:10
                                Image {
                                    width: pill.controls ? 196 : status.visible ? (panel.showRecording ? 126 : 54) : 164
                                    height:pill.controls ? 43 : 32; cache:false
                                    visible:pill.controls || !panel.showRecording || panel.config.meter
                                    source:panel.source(pill.controls ? "controls" :
                                        panel.showRecording ? panel.config.style : panel.config.loadingStyle,panel.showRecording)
                                }
                                Type {
                                    id: status
                                    color:"white"; strong:true
                                    visible:!pill.controls && (panel.showRecording ? !!panel.config.timer : !!panel.config.statusWords)
                                    text:panel.showRecording ? ":"+String(Math.floor(panel.frame/1000)).padStart(2,"0") : "Transcribing…"
                                }
                            }
                        }
                        Info {
                            visible: panel.config.overlay==="off"
                            text:"Overlay off"
                        }
                        Info {
                            anchors.horizontalCenter:parent.horizontalCenter
                            visible:!!panel.config.preview && panel.config.overlay==="top"
                            text:"Your dictated words appear here."
                        }
                    }
                }
                RowLayout {
                    Item { Layout.preferredWidth:108 }
                    Repeater {
                        model:["Recording","Loading"]
                        delegate: Tap {
                            required property int index
                            required property string modelData
                            Layout.fillWidth:true; Layout.preferredWidth:160
                            compact:true; text:modelData
                            kind:panel.showRecording===(index===0) ? "active":"quiet"
                            onClicked:panel.showRecording=index===0
                        }
                    }
                }
                Repeater {
                    model:panel.styles
                    delegate: RowLayout {
                        id: row
                        required property string modelData
                        required property int index
                        Layout.fillHeight:true
                        Type { Layout.preferredWidth:108; text:panel.names[row.index]; size:13 }
                        Repeater {
                            model:["style","loadingStyle"]
                            delegate: Button {
                                id: cell
                                required property string modelData
                                readonly property bool recording: modelData==="style"
                                Layout.fillWidth:true; Layout.preferredWidth:160; Layout.fillHeight:true
                                Layout.minimumHeight:34; Layout.maximumHeight:50
                                highlighted:row.modelData===panel.config[modelData]
                                Accessible.name:panel.names[row.index]+(recording?" for recording":" for loading")
                                Accessible.checked:highlighted
                                background: Rectangle {
                                    radius:10; color:cell.highlighted ? Theme.shade : cell.hovered ? Theme.hover : Theme.paper
                                    border.color:cell.highlighted || cell.visualFocus ? Theme.accent : Theme.line
                                    border.width:cell.visualFocus?2:1
                                    Rectangle {
                                        anchors.centerIn:parent; width:Math.min(146,parent.width-22)
                                        height:Math.min(32,parent.height-6); radius:height*panel.rounding; color:"#161b22"
                                        Image { anchors.fill:parent; cache:false; source:panel.source(row.modelData,cell.recording) }
                                    }
                                }
                                onClicked:{
                                    panel.showRecording=recording
                                    panel.save({[modelData]:row.modelData})
                                }
                            }
                        }
                    }
                }
            }
            Rectangle { Layout.fillHeight:true; implicitWidth:1; color:Theme.line }
            ScrollView {
                id:options
                Layout.preferredWidth:Math.min(366,panel.width*.45); Layout.fillHeight:true
                clip:true; contentWidth:availableWidth
                ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
                ColumnLayout {
                    width:options.availableWidth-13; spacing:9
                    Setting {
                        label:"Position"
                        Choice {
                            implicitWidth:154
                            model:["Top","Bottom","Off"]
                            currentIndex:["top","bottom","off"].indexOf(panel.config.overlay)
                            onActivated:i=>panel.save({overlay:model[i].toLowerCase()})
                        }
                    }
                    Setting {
                        label:"Shape"
                        Choice {
                            implicitWidth:154
                            model:["Capsule","Rounded","Square"]
                            currentIndex:["capsule","rounded","square"].indexOf(panel.config.pillShape)
                            onActivated:i=>panel.save({pillShape:model[i].toLowerCase()})
                        }
                    }
                    ColorSetting { host:panel; label:"Recording color"; key:"recordingColor" }
                    ColorSetting { host:panel; label:"Loading color"; key:"loadingColor" }
                    Repeater {
                        model:["scale","visualSensitivity"]
                        delegate: Setting {
                            id: adjustment
                            required property string modelData
                            label:modelData==="scale" ? "Pill size" : "Visual sensitivity"
                            Slider {
                                id:slider
                                implicitWidth:136; from:adjustment.modelData==="scale"?75:50
                                to:adjustment.modelData==="scale"?200:250; stepSize:5
                                value:panel.config[adjustment.modelData]
                                Accessible.name:adjustment.label
                                onMoved:{
                                    if (adjustment.modelData==="visualSensitivity") panel.showRecording=true
                                    panel.save({[adjustment.modelData]:Math.round(value)})
                                }
                            }
                            Type { text:Math.round(slider.value)+"%"; Layout.preferredWidth:44 }
                        }
                    }
                    SwitchSetting { key:"meter"; label:"Audio activity" }
                    SwitchSetting { key:"timer"; label:"Recording time" }
                    SwitchSetting { key:"hoverControls"; label:"Show controls on hover" }
                    SwitchSetting { key:"statusWords"; label:"Show status words"; help:"“Transcribing…” and “Pasting…”" }
                    SwitchSetting { key:"preview"; label:"Show dictated words"; help:"Up to two lines of speech." }
                    SwitchSetting { key:"reduceMotion"; label:"Reduce motion" }
                }
            }
        }
        RowLayout {
            Info { Layout.fillWidth:true; text:"Choose one style in each column. Hover over the preview to see controls." }
            Tap { text:"Cancel"; enabled:!panel.saving; onClicked:panel.close() }
            Tap {
                text:"Apply"; kind:"primary"; enabled:!panel.saving
                onClicked:{
                    panel.saving=true
                    panel.host.call("settings.save",panel.changes,data=>{
                        panel.saving=false
                        panel.host.setSnapshot(data)
                        panel.host.profileSaved()
                        panel.close()
                    },error=>{panel.notice=error; panel.saving=false})
                }
            }
        }
    }
}
