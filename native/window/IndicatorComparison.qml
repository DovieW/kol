pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: panel
    required property var host
    readonly property var styles: ["studio","wave","sine","dots","level","line","ribbon","echo","fireflies","scope","prism"]
    readonly property var names: ["Studio bars","Waveform","Sine wave","Pulsing dots","Level meter","Dotted line","Ribbon","Echo","Fireflies","Oscilloscope","Prism"]
    property var changes: ({})
    readonly property var config: Object.assign({pillShape:"capsule",visualSensitivity:100,visualSmoothness:50,hoverControls:true,
        loadingStyle:"studio",meter:true,timer:false,style:"studio",scale:100},host.config,changes)
    readonly property real rounding: config.pillShape==="square" ? .08 : config.pillShape==="rounded" ? .28 : .5
    property bool previewFailure:false
    property bool showRecording: true
    property int loadingMs: 0
    property int recordingMs: 0
    readonly property bool animate: visible && host.active && !config.reduceMotion
    property var levels: []
    property string notice: ""
    property int request: 0
    readonly property bool liveAdjustment: !!host.status?.recording && changes.visualSmoothness!==undefined
    Timer { id:autosave; interval:panel.liveAdjustment ? 80 : 190; onTriggered:panel.commit() }
    function flush() {
        recordingColor.flush()
        loadingColor.flush()
        commit()
    }
    function commit() {
        autosave.stop()
        if (!Object.keys(changes).length) return
        const patch=changes
        host.save(patch,()=>{
            if (panel.changes===patch) panel.changes={}
        })
    }
    function save(patch) {
        changes = Object.assign({}, changes, patch)
        // Let a long drag reach the live pill without writing on every mouse event.
        if (!liveAdjustment || !autosave.running) autosave.restart()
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
    // Publish time and levels together so each preview sees one sample per frame.
    readonly property var recordingFrame: {
        const ms = recordingMs
        if (!levels.length || !visible || config.reduceMotion) return {ms, peaks:"sim"}
        const pos = (ms * .084) % levels.length
        let result = ""
        for (let i=0; i<28; ++i) {
            const t = pos + i
            const left = Math.floor(t)
            const a = levels[left % levels.length]
            const b = levels[(left+1) % levels.length]
            result += Math.round(a+(b-a)*(t-left)).toString(16).padStart(2,"0")
        }
        return {ms, peaks:result}
    }
    function source(style, recording) {
        if (!visible) return ""
        const color = (recording ? config.recordingColor : config.loadingColor) || Theme.baseAccent.toString()
        const mode = !recording ? "load" : config.reduceMotion ? "still" : "record"
        const ms = recording ? (config.reduceMotion ? 0 : recordingFrame.ms) : loadingMs
        const sample = mode==="record" ? recordingFrame.peaks+"/"+config.visualSmoothness : ""
        return "image://indicator/"+style+"/"+mode+"/"+ms+"/"
            +color.replace(/#/g,"x")+"/wide/"+config.visualSensitivity+"/"+sample
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(1016,parent.width-24); height: Math.min(660,parent.height-24)
    padding: 20; modal: true; focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onAboutToShow: {
        changes = {}; notice = ""; showRecording = true; previewFailure=false
        recordingMs = 0
        options.contentItem.contentY = 0
    }
    function revealStyle() {
        const style = showRecording ? config.style : config.loadingStyle
        stylesList.positionViewAtIndex(Math.max(0, styles.indexOf(style)), ListView.Contain)
    }
    onOpened: Qt.callLater(() => {
        if (!panel.visible) return
        stylesList.forceLayout()
        stylesList.positionViewAtBeginning()
        panel.revealStyle()
    })
    onAboutToHide: flush()
    onClosed: { request++; levels = [] }
    FrameAnimation {
        running: panel.animate
        onTriggered: {
            const ms = Math.round(elapsedTime*1000)
            if (ms < panel.recordingMs || ms-panel.recordingMs >= 15) panel.recordingMs=ms
        }
    }
    Timer {
        running:panel.animate
        interval:42; repeat:true
        onTriggered:panel.loadingMs=(panel.loadingMs+interval)%12000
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
            Tap { glyph:"close"; tip:"Close overlay settings"; kind:"quiet"; onClicked:panel.close() }
        }
        RowLayout {
            Layout.fillWidth:true; Layout.fillHeight:true; spacing:16
            ColumnLayout {
                Layout.fillWidth:true; Layout.fillHeight:true; Layout.minimumWidth:330; spacing:6
                Rectangle {
                    id: stage
                    Layout.fillWidth:true; Layout.fillHeight:true
                    Layout.minimumHeight:76; Layout.preferredHeight:145; Layout.maximumHeight:165
                    radius:14; color:Theme.canvas; border.color:Theme.line
                    Type { anchors.centerIn:parent; visible:panel.previewFailure; color:Theme.red; text:"Connection lost · Audio saved" }
                    Column {
                        visible:!panel.previewFailure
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
                                    text:panel.showRecording ? "0:"+String(Math.floor(panel.recordingMs/1000)%12).padStart(2,"0") : "Transcribing…"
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
                    Layout.rightMargin:10
                    Type { Layout.preferredWidth:108; text:panel.styles.length+" styles"; color:Theme.muted; size:13 }
                    Repeater {
                        model:["Recording","Loading"]
                        delegate: Tap {
                            required property int index
                            required property string modelData
                            Layout.fillWidth:true; Layout.preferredWidth:160
                            compact:true; text:modelData
                            kind:panel.showRecording===(index===0) ? "active":"quiet"
                            onClicked:{panel.showRecording=index===0;panel.revealStyle()}
                        }
                    }
                }
                ListView {
                    id: stylesList
                    Layout.fillWidth:true; Layout.fillHeight:true
                    Layout.minimumHeight:156; Layout.preferredHeight:400
                    clip:true; spacing:5; cacheBuffer:0
                    ScrollBar.vertical: ScrollBar {
                        policy: stylesList.contentHeight > stylesList.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                    }
                    model:panel.styles
                    delegate: RowLayout {
                        id: row
                        required property string modelData
                        required property int index
                        width:stylesList.width-10; height:45; spacing:5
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
                                onVisualFocusChanged: if (visualFocus) stylesList.positionViewAtIndex(row.index, ListView.Contain)
                                background: Rectangle {
                                    radius:10; color:cell.highlighted ? Theme.shade : cell.hovered ? Theme.hover : Theme.paper
                                    border.color:cell.highlighted || cell.visualFocus ? Theme.accent : Theme.line
                                    border.width:cell.visualFocus?2:1
                                    Rectangle {
                                        anchors.centerIn:parent; width:Math.min(146,parent.width-22)
                                        height:Math.min(32,parent.height-6); radius:height*panel.rounding; color:"#161b22"
                                        Image {
                                            anchors.fill:parent; cache:false
                                            source:row && row.y+row.height>stylesList.contentY && row.y<stylesList.contentY+stylesList.height ?
                                                panel.source(row.modelData,cell.recording) : ""
                                        }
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
            FocusScroll {
                id:options
                Layout.preferredWidth:Math.min(366,panel.width*.45); Layout.fillHeight:true
                clip:true; contentWidth:availableWidth
                ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
                ScrollBar.vertical.policy:options.contentHeight>options.availableHeight ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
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
                    ColorSetting { id:recordingColor; host:panel; label:"Recording color"; key:"recordingColor" }
                    ColorSetting { id:loadingColor; host:panel; label:"Loading color"; key:"loadingColor" }
                    Repeater {
                        model:[
                            {key:"scale", label:"Pill size", min:75, max:200},
                            {key:"visualSensitivity", label:"Visual sensitivity", min:50, max:250},
                            {key:"visualSmoothness", label:"Smoothness", min:0, max:100}
                        ]
                        delegate: Setting {
                            id: adjustment
                            required property var modelData
                            label:modelData.label
                            help:modelData.key==="visualSmoothness" ? "Higher values soften sudden changes." : ""
                            Slider {
                                id:slider
                                implicitWidth:options.availableWidth < 350 ? 112 : 136
                                from:adjustment.modelData.min
                                to:adjustment.modelData.max
                                stepSize:5
                                snapMode:adjustment.modelData.key==="visualSmoothness" ? Slider.SnapAlways : Slider.NoSnap
                                value:panel.config[adjustment.modelData.key]
                                Accessible.name:adjustment.label
                                Accessible.description:adjustment.help
                                onPressedChanged: if (!pressed && panel.liveAdjustment && autosave.running) panel.commit()
                                onMoved:{
                                    const key=adjustment.modelData.key
                                    if (key!=="scale") panel.showRecording=true
                                    panel.save({[key]:Math.round(value)})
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
            Tap { text:"Reset"; onClicked:{panel.previewFailure=false;panel.save({style:"studio",loadingStyle:"studio",overlay:"bottom",scale:100,visualSensitivity:100,visualSmoothness:50,pillShape:"capsule",timer:false,meter:true,recordingColor:"#ffae52,#ee629c",loadingColor:"#77d9eb,#58a6ff,#aa9aff",hoverControls:true,preview:false,statusWords:false})} }
            Tap { text:panel.previewFailure?"Show visual":"Preview error"; onClicked:panel.previewFailure=!panel.previewFailure }
            Item { Layout.fillWidth:true }
            Info { text:"Changes save automatically" }
        }
    }
}
