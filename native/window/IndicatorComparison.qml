pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: panel
    required property var host
    readonly property var styles: ["studio","wave","sine","dots","level","line","ribbon","echo","fireflies","scope","prism",
        "pulse","waterfall","radial","stars","peaks","comets","fountain","ripples","braid","needle"]
    readonly property var names: ["Studio bars","Waveform","Sine wave","Pulsing dots","Level meter","Dotted line","Ribbon","Echo","Fireflies","Oscilloscope","Prism",
        "Heartbeat","Waterfall","Radial bars","Constellation","Twin peaks","Comet trails","Fountain","Ripples","Braid","Needle meter"]
    readonly property var positions: ["topLeft","top","topRight","left","right","bottomLeft","bottom","bottomRight","off"]
    readonly property var shapes: ["capsule","rounded","square","squircle","bevel","asymmetric","ticket","contour"]
    readonly property var statusIds: ["Recording","Stopping","Copying","Connecting","Uploading","Transcribing","Receiving","Cleaning","Waiting","Copy","Inserting","Cancelling"]
    readonly property var statusNames: ["Recording","Finishing audio","Preparing file","Connecting","Uploading","Transcribing","Receiving text","Cleaning up","Waiting in queue","Copying","Pasting","Cancelling"]
    property var changes: ({})
    readonly property var config: Object.assign({pillShape:"capsule",visualSensitivity:100,visualSmoothness:50,hoverControls:true,
        loadingStyle:"studio",meter:true,timer:false,style:"studio",scale:100,overlayHeight:0,overlaySpeed:100,
        overlayOpacity:100,borderOpacity:20,borderWidth:1,overlayShadow:true,statusStages:["Transcribing","Cleaning","Inserting"]},
        host.config, changes)
    readonly property bool reduced: config.followSystemMotion ? !!host.systemReducedMotion : !!config.reduceMotion
    property bool gallery:false
    property bool advanced:false
    property bool choosingStages:false
    property bool external:false
    property bool showRecording:true
    property string stage:"Recording"
    property int ms:0
    property var levels:[]
    property string notice:""
    property int request:0
    property bool saving:false
    property bool retry:false
    readonly property bool liveAdjustment: !!host.status?.recording && changes.visualSmoothness!==undefined
    readonly property bool blocked: !!host.status?.busy
    readonly property var previewInfo: visible && Theme.nativeIcons ? host.bridge.configurePreview(renderSettings(), levels,!showRecording) : ({})
    readonly property int token: previewInfo.revision || 0
    function renderSettings() {
        const subset={accentColor:config.accentColor || "#48bc78"}
        for(const key of host.profileData?.overlayKeys || []) subset[key]=config[key]
        return subset
    }
    function example(on) {
        external=on
        if (!on) {
            syncExample.stop()
            host.call("overlay.example",{open:false},null,null,true)
            return
        }
        host.call("overlay.example",{open:true,settings:renderSettings(),stage,peaks:levels},null,reason=>{
            panel.external=false
            panel.notice=reason
        },true)
    }
    function play(mode) {
        stage=mode
        showRecording=mode==="Recording" || mode==="Starting"
    }
    function toggleStatus(enabled) {
        const patch={statusWords:enabled}
        if (enabled && !config.statusStages.length)
            patch.statusStages=host.overlayInitial.statusStages
        save(patch)
        const selected=config.statusStages
        play(selected.includes("Transcribing") ? "Transcribing" : selected[0] || "Transcribing")
    }
    function editStyle(recording) {
        play(recording?"Recording":"Transcribing")
        gallery=true
        Qt.callLater(()=>stylesList.positionViewAtIndex(styles.indexOf(config[recording?"style":"loadingStyle"]),ListView.Contain))
    }
    function match(recording) {
        save(recording ? {style:config.loadingStyle,recordingLoop:!config.loadingReactive}
                       : {loadingStyle:config.style,loadingReactive:!config.recordingLoop})
        play(recording?"Recording":"Transcribing")
    }
    function flush() {
        recordingColor.flush()
        loadingColor.flush()
        backgroundColor.flush()
        borderColor.flush()
        foregroundColor.flush()
        commit()
    }
    function commit() {
        autosave.stop()
        if (!Object.keys(changes).length) return
        const patch=changes
        saving=true
        host.save(patch,()=>{
            panel.saving=false
            if (panel.changes===patch) panel.changes={}
            panel.retry=false
        },error=>{
            panel.saving=false
            panel.retry=true
            panel.notice=error
        })
    }
    function save(patch) {
        changes=Object.assign({},changes,patch)
        if (!liveAdjustment || !autosave.running) autosave.restart()
        if (patch.timer!==undefined || patch.meter!==undefined || patch.recordingColor!==undefined ||
            patch.recordingDot!==undefined || patch.visualSmoothness!==undefined || patch.visualSensitivity!==undefined) play("Recording")
        if (patch.loadingColor!==undefined) play("Transcribing")
    }
    function useRecording() {
        const id=++request
        if (levels.length) { levels=[]; notice=""; return }
        play("Recording")
        notice="Reading local levels…"
        host.call("overlay.levels",{},data=>{
            if (id!==request) return
            levels=data
            notice=data.length ? "Last dictation · local levels only" : "No saved audio. Using simulation."
        },()=>{if (id===request) notice="Audio unavailable. Using simulation."},true)
    }
    function source(style,recording) {
        if (!token) return ""
        return "image://indicator/"+style+"/"+(recording?"record":"load")+"/"+ms+"/"+token
    }
    parent:Overlay.overlay
    anchors.centerIn:parent
    width: Math.min(936,parent.width-24)
    implicitHeight:660
    height:Math.min(implicitHeight,parent.height-24)
    readonly property bool compactView:height<620
    padding:compactView?14:20; modal:true; focus:true
    closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside
    SettingHighlight { id:marker; viewport:options.contentItem as Flickable }
    function reveal(result) {
        open()
        if (result.expand==="overlayAdvanced") advanced=true
        if (result.anchor) { settled.anchorName=result.anchor; settled.restart() }
        else profileMarker.restart()
    }
    Timer {
        id:settled; interval:55; property string anchorName
        onTriggered:if (panel.visible) marker.jump(controls,anchorName)
    }
    SettingHighlight { id:presetGlow; parent:panel.contentItem }
    Timer {
        id:profileMarker; interval:55
        onTriggered:if (panel.visible) presetGlow.jump(panel.contentItem,"overlayPreset")
    }
    onAboutToShow: {
        if (!retry) { changes={}; notice="" }
        play("Recording")
        ms=0; gallery=false; advanced=false; choosingStages=false
        options.contentItem.contentY=0
    }
    onAboutToHide: { flush(); if(external) example(false) }
    onClosed:{
        request++
        levels=[]
        if (Theme.nativeIcons) host.bridge.releasePreview()
    }
    onBlockedChanged: if (blocked && external) example(false)
    onTokenChanged: if (visible && external) syncExample.restart()
    onStageChanged: if (visible && external) syncExample.restart()
    onLevelsChanged: if (visible && external) syncExample.restart()
    Timer {
        id:revealAdvanced; interval:50
        onTriggered: if (panel.advanced) {
            options.contentItem.contentY=Math.min(more.y,Math.max(0,options.contentHeight-options.height))
        }
    }
    Timer { id:syncExample; interval:55; onTriggered:if (panel.visible && panel.external) panel.example(true) }
    Timer { id:autosave; interval:panel.liveAdjustment?80:190; onTriggered:panel.commit() }
    FrameAnimation {
        running:panel.visible && panel.host.active
        onTriggered: {
            const elapsed=Math.round(elapsedTime*1000)
            if (elapsed<panel.ms || elapsed-panel.ms>=(panel.reduced ? 75 : panel.gallery ? 32 : 16)) panel.ms=elapsed
        }
    }
    background:Rectangle { color:Theme.paper; radius:16; border.color:Theme.line }
    component SwitchSetting: Setting {
        id: setting
        required property string key
        Toggle {
            checked:!!panel.config[setting.key]
            Accessible.name:setting.label
            onClicked:panel.save({[setting.key]:checked})
        }
    }
    component Adjustment: Setting {
        id: adjustment
        required property string key
        property int low:0
        property int high:100
        property int step:5
        property string unit:"%"
        Tap {
            visible:adjustment.key==="scale"
            glyph:panel.config.overlayHeight?"unlink":"link"
            tip:panel.config.overlayHeight?"Link width and height":"Adjust width and height separately"
            kind:"active"; compact:true
            onClicked:panel.save({overlayHeight:panel.config.overlayHeight?0:panel.config.scale})
        }
        Slider {
            id:slider
            implicitWidth:122; implicitHeight:32
            horizontalPadding:1
            background:Rectangle {
                x:slider.leftPadding; y:slider.topPadding+slider.availableHeight/2-2
                width:slider.availableWidth; height:4; radius:2; color:Theme.line
                Rectangle { width:slider.visualPosition*parent.width; height:4; radius:2; color:Theme.accent }
            }
            handle:Rectangle {
                x:slider.leftPadding+slider.visualPosition*(slider.availableWidth-width)
                y:slider.topPadding+slider.availableHeight/2-height/2
                implicitWidth:17; implicitHeight:17; radius:9
                color:slider.pressed?Theme.accent:Theme.ink
                border.width:slider.visualFocus?2:1; border.color:slider.visualFocus?Theme.accent:Theme.paper
            }
            from:adjustment.low; to:adjustment.high; stepSize:adjustment.step
            snapMode:Slider.SnapAlways
            value:panel.config[adjustment.key]
            Accessible.name:adjustment.label
            Accessible.description:adjustment.help
            onMoved:panel.save({[adjustment.key]:Math.round(value)})
            onPressedChanged:if (!pressed && panel.liveAdjustment && autosave.running) panel.commit()
        }
        Type { text:Math.round(slider.value)+adjustment.unit; Layout.preferredWidth:46 }
    }
    component StyleCard: Button {
        id: card
        required property bool recording
        readonly property string style:panel.config[recording?"style":"loadingStyle"]
        readonly property string name:panel.names[panel.styles.indexOf(style)] || style
        implicitWidth:136; implicitHeight:104
        Layout.fillWidth:true; padding:10; hoverEnabled:true
        Accessible.name:(recording?"Recording":"Loading")+" · "+name
        background:Rectangle {
            radius:12; color:card.hovered?Theme.hover:Theme.canvas
            border.color:card.visualFocus || panel.showRecording===card.recording ? Theme.accent:Theme.line
        }
        contentItem:ColumnLayout {
            spacing:3
            RowLayout {
                Type { text:card.recording?"Recording":"Loading"; size:13; strong:true; Layout.fillWidth:true }
                Glyph { name:"edit"; implicitWidth:14 }
            }
            Image {
                Layout.fillWidth:true; Layout.preferredHeight:36; Layout.preferredWidth:105
                fillMode:Image.PreserveAspectFit; cache:false
                sourceSize:Qt.size(164,36)
                source:panel.gallery?"":panel.source(card.style,card.recording)
            }
            Type { text:card.name; size:13; color:Theme.muted; Layout.fillWidth:true }
        }
        onClicked:panel.editStyle(recording)
    }

    contentItem:ColumnLayout {
        spacing:panel.compactView?10:14
        RowLayout {
            Type { text:"Recording overlay"; size:20; strong:true; Layout.fillWidth:true }
            ProfilePicker { host:panel.host; group:"overlayPresets" }
            Tap { glyph:"close"; tip:"Close overlay settings"; kind:"quiet"; onClicked:panel.close() }
        }
        RowLayout {
            spacing:20; Layout.fillWidth:true; Layout.fillHeight:true; Layout.minimumHeight:0
            ColumnLayout {
                Layout.fillHeight:true
                Layout.fillWidth:true
                Layout.preferredWidth:378; Layout.minimumWidth:292
                spacing:panel.compactView?8:12
                RowLayout {
                    Type { Layout.fillWidth:true; text:"Preview"; strong:true }
                    Choice {
                        implicitHeight:32; implicitWidth:154
                        model:["Starting mic"].concat(panel.statusNames)
                        currentIndex:panel.statusIds.indexOf(panel.stage)+1
                        onActivated:i=>panel.play(i?panel.statusIds[i-1]:"Starting")
                    }
                    Tap {
                        visible:panel.gallery; glyph:panel.external?"shrink":"external-link"; compact:true
                        kind:panel.external?"active":"normal"
                        enabled:!panel.blocked && panel.config.overlay!=="off"
                        tip:panel.blocked ? "Wait until recording finishes" : panel.external?"Close desktop preview":"Preview on desktop"
                        onClicked:panel.example(!panel.external)
                    }
                }
                Rectangle {
                    Layout.fillWidth:true; radius:12; color:Theme.canvas; border.color:Theme.line
                    Layout.preferredHeight:Math.max(panel.compactView ? 84 : 104, preview.height+22)
                    Layout.minimumHeight:Layout.preferredHeight
                    Type { anchors.centerIn:parent; visible:panel.config.overlay==="off"; text:"Overlay off"; color:Theme.muted }
                    Image {
                        id:preview; objectName:"overlayFrame"
                        anchors.centerIn:parent; cache:false; visible:panel.config.overlay!=="off"
                        readonly property bool hasWords: !!panel.config.preview && panel.stage!=="Starting"
                        readonly property var natural: hasWords ? panel.previewInfo.words : panel.previewInfo.normal
                        // Never shrink the meter just because its height or the caption changed.
                        readonly property real fit:Math.min(1,Math.max(1,parent.width-14)/(natural?.width || 242))
                        readonly property real factor:fit*(panel.previewInfo.scale || 1)
                        readonly property var body:panel.previewInfo.body || Qt.rect(6,5,230,50)
                        readonly property var caption:panel.previewInfo.caption || Qt.rect(0,0,0,0)
                        readonly property real overflow:panel.previewInfo.overflow || 0
                        property real scrollBack:0
                        onHasWordsChanged:scrollBack=0
                        onOverflowChanged:scrollBack=Math.min(scrollBack,overflow)
                        width:(natural?.width || 242)*fit
                        height:(natural?.height || 62)*fit
                        sourceSize:Qt.size(Math.ceil(width),Math.ceil(height))
                        property bool controls:false
                        property real fade:1
                        readonly property bool overBody:hover.hovered && panel.config.hoverControls
                        onOverBodyChanged:{
                            if (overBody===controls) hoverDelay.stop()
                            else hoverDelay.restart()
                        }
                        Item {
                            x:preview.body.x*preview.factor
                            y:preview.body.y*preview.factor+preview.height-(panel.previewInfo.normal?.height || 62)*preview.fit
                            width:preview.body.width*preview.factor
                            height:preview.body.height*preview.factor
                            HoverHandler { id:hover }
                        }
                        Item {
                            visible:preview.hasWords && preview.overflow>0
                            x:preview.caption.x*preview.factor
                            y:preview.caption.y*preview.factor
                            width:preview.caption.width*preview.factor
                            height:preview.caption.height*preview.factor
                            WheelHandler {
                                target:null
                                onWheel:event=>{
                                    const pixels=event.pixelDelta
                                    const physical=pixels.x || pixels.y
                                    const delta=physical ? pixels : event.angleDelta
                                    const amount=Math.abs(delta.x)>Math.abs(delta.y) ? delta.x : delta.y
                                    const distance=physical ? amount/preview.factor : amount*.5
                                    preview.scrollBack=Math.max(0,Math.min(preview.overflow,preview.scrollBack+distance))
                                    event.accepted=true
                                }
                            }
                        }
                        Timer {
                            id:hoverDelay
                            interval:preview.overBody ? (panel.previewInfo.controlDwell || 170) : (panel.previewInfo.controlLeave || 100)
                            onTriggered:{
                                preview.controls=preview.overBody
                                if (preview.controls && !panel.reduced) fadeIn.restart()
                            }
                        }
                        NumberAnimation {
                            id:fadeIn; target:preview; property:"fade"; from:0; to:1
                            duration:panel.previewInfo.controlFade || 110
                        }
                        source:panel.token && visible ? "image://indicator/frame/"+panel.stage+"/"+panel.ms+"/"+panel.token+"/"
                            +(preview.controls?"controls/"+preview.fade:"normal/1")+"/"+preview.scrollBack : ""
                    }
                }
                RowLayout {
                    visible:!panel.gallery
                    Tap { glyph:"wave"; kind:"quiet"; compact:true; text:panel.levels.length?"Simulate audio":"Use last recording"; onClicked:panel.useRecording() }
                    Item { Layout.fillWidth:true }
                    Tap { glyph:"external-link"; kind:panel.external?"active":"quiet"; compact:true
                        enabled:!panel.blocked && panel.config.overlay!=="off"
                        text:panel.external?"Close preview":"Pop out"; onClicked:panel.example(!panel.external) }
                }
                RowLayout {
                    visible:!panel.gallery
                    StyleCard { recording:true }
                    StyleCard { recording:false }
                }
                RowLayout {
                    visible:!panel.gallery
                    Tap { compact:true; kind:"quiet"; glyph:"copy"; text:"Match loading"; Layout.fillWidth:true; onClicked:panel.match(true) }
                    Tap { compact:true; kind:"quiet"; glyph:"copy"; text:"Match recording"; Layout.fillWidth:true; onClicked:panel.match(false) }
                }
                Info {
                    visible:!panel.gallery; Layout.fillWidth:true
                    text:"Select a style to browse all "+panel.styles.length+"."+(panel.compactView?"":" Matching also copies the movement pattern.")
                }
                Item { visible:!panel.gallery; Layout.fillHeight:true }
                RowLayout {
                    visible:panel.gallery
                    Tap { glyph:"back"; text:"Back"; compact:true; kind:"quiet"; onClicked:panel.gallery=false }
                    Item { Layout.fillWidth:true }
                    Repeater {
                        model:["Recording","Loading"]
                        delegate:Tap {
                            required property int index
                            required property string modelData
                            text:modelData; compact:true
                            kind:panel.showRecording===(index===0)?"active":"quiet"
                            onClicked:panel.editStyle(index===0)
                        }
                    }
                }
                ListView {
                    id:stylesList
                    visible:panel.gallery
                    Layout.fillWidth:true; Layout.fillHeight:true; clip:true; spacing:6
                    ScrollBar.vertical:ScrollBar {}
                    cacheBuffer:0
                    model:panel.gallery ? panel.styles : []
                    delegate:Button {
                        id:row
                        required property string modelData
                        required property int index
                        width:stylesList.width-12; height:48; padding:9; hoverEnabled:true
                        readonly property string key:panel.showRecording?"style":"loadingStyle"
                        highlighted:panel.config[key]===modelData
                        Accessible.name:panel.names[index]+(panel.showRecording?" for recording":" for loading")
                        Accessible.checked:highlighted
                        contentItem:RowLayout {
                            Type { Layout.fillWidth:true; text:panel.names[row.index]; size:13 }
                            Image {
                                Layout.preferredWidth:132; Layout.preferredHeight:32
                                fillMode:Image.PreserveAspectFit; cache:false
                                sourceSize:Qt.size(146,32)
                                source:panel.source(row.modelData,panel.showRecording)
                            }
                        }
                        background:Rectangle {radius:10; border.color:row.highlighted || row.visualFocus?Theme.accent:Theme.line
                            color:row.highlighted?Theme.shade:row.hovered?Theme.hover:Theme.canvas}
                        onVisualFocusChanged:if(visualFocus) stylesList.positionViewAtIndex(index,ListView.Contain)
                        onClicked:panel.save({[key]:modelData})
                    }
                }
            }
            Rectangle { Layout.fillHeight:true; implicitWidth:1; color:Theme.line }
            FocusScroll {
                id:options
                visible:!panel.choosingStages
                Layout.fillHeight:true; Layout.fillWidth:true; Layout.preferredWidth:436; Layout.minimumWidth:310
                clip:true; contentWidth:availableWidth; contentHeight:controls.implicitHeight+8
                ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
                ColumnLayout {
                    id:controls; spacing:12; x:5; width:options.availableWidth-18
                    Setting {
                        label:"Position"
                        Choice {
                            implicitWidth:162
                            model:["Top left","Top center","Top right","Middle left","Middle right","Bottom left","Bottom center","Bottom right","Off"]
                            currentIndex:panel.positions.indexOf(panel.config.overlay)
                            onActivated:i=>{panel.save({overlay:panel.positions[i]}); if(panel.external && panel.positions[i]==="off") panel.example(false)}
                        }
                    }
                    Setting {
                        label:"Shape"
                        Choice {
                            implicitWidth:162
                            model:["Capsule","Rounded","Square","Squircle","Beveled","Asymmetric","Ticket","Audio contour"]
                            currentIndex:panel.shapes.indexOf(panel.config.pillShape)
                            onActivated:i=>panel.save({pillShape:panel.shapes[i]})
                        }
                    }
                    Adjustment { key:"scale"; label:panel.config.overlayHeight?"Width":"Overlay size"; low:75; high:200 }
                    Adjustment { key:"overlayHeight"; visible:!!panel.config.overlayHeight; label:"Height"; low:75; high:200 }
                    ColorSetting { id:recordingColor; host:panel; key:"recordingColor"; label:"Recording color" }
                    ColorSetting { id:loadingColor; host:panel; key:"loadingColor"; label:"Loading color" }
                    Adjustment { key:"visualSmoothness"; label:"Smoothness"; help:"50% follows syllables with a soft falloff." }
                    Adjustment { key:"overlaySpeed"; label:"Animation speed"; low:25; high:250; help:"Changes loops and moving patterns. Audio meters follow speech in real time." }
                    SwitchSetting { key:"timer"; label:"Recording time" }
                    Tap {
                        id:more; objectName:"advancedOverlay"
                        text:"Advanced"; Layout.fillWidth:true; alignLeft:true
                        kind:panel.advanced?"active":"normal"; glyph:panel.advanced?"down":"next"
                        onClicked:{
                            panel.advanced=!panel.advanced
                            if(panel.advanced) revealAdvanced.restart()
                        }
                    }
                    ColumnLayout {
                        visible:panel.advanced; spacing:12; Layout.fillWidth:true
                        SwitchSetting { key:"recordingDot"; label:"Recording dot" }
                        Setting {
                            label:"Show status words"
                            help:!panel.config.statusWords ? "Choose which stages to show." :
                                panel.config.statusStages.length===1 ? "1 stage selected" : panel.config.statusStages.length+" stages selected"
                            Tap {
                                id:chooseStages
                                glyph:"settings"; compact:true; kind:"quiet"; tip:"Choose status words"
                                onClicked:{ panel.choosingStages=true; stageBack.forceActiveFocus() }
                            }
                            Toggle { checked:!!panel.config.statusWords; onClicked:panel.toggleStatus(checked) }
                        }
                        ColorSetting { id:backgroundColor; host:panel; key:"overlayBackground"; label:"Background" }
                        Adjustment { key:"overlayOpacity"; label:"Background opacity" }
                        ColorSetting { id:foregroundColor; host:panel; key:"overlayForeground"; label:"Status text" }
                        ColorSetting { id:borderColor; host:panel; key:"overlayBorder"; label:"Border color" }
                        Adjustment { key:"borderWidth"; label:"Border width"; high:4; step:1; unit:" px" }
                        Adjustment { key:"borderOpacity"; label:"Border opacity" }
                        SwitchSetting { key:"overlayShadow"; label:"Shadow" }
                        Adjustment { key:"visualSensitivity"; label:"Visual sensitivity"; low:50; high:250 }
                        Setting {
                            label:"Recording motion"
                            Choice { implicitWidth:156; model:["Audio pattern","Loading loop"]; currentIndex:panel.config.recordingLoop?1:0
                                onActivated:i=>{panel.play("Recording");panel.save({recordingLoop:i===1})} }
                        }
                        Setting {
                            label:"Loading motion"
                            Choice { implicitWidth:156; model:["Loading loop","Audio pattern"]; currentIndex:panel.config.loadingReactive?1:0
                                onActivated:i=>{panel.play("Transcribing");panel.save({loadingReactive:i===1})} }
                        }
                        SwitchSetting { key:"meter"; label:"Audio activity" }
                        SwitchSetting { key:"hoverControls"; label:"Show controls on hover" }
                        SwitchSetting { key:"preview"; label:"Show dictated words"; help:"Scroll over the text to review live words when available." }
                        Setting {
                            label:"Motion"
                            help:"Reduced motion keeps audio levels active and stops decorative movement."
                            Choice { implicitWidth:156; model:["Always animate","Follow system","Reduced"]
                                currentIndex:panel.config.followSystemMotion?1:panel.config.reduceMotion?2:0
                                onActivated:i=>panel.save({followSystemMotion:i===1,reduceMotion:i===2}) }
                        }
                    }
                }
            }
            ColumnLayout {
                visible:panel.choosingStages
                Layout.fillHeight:true; Layout.fillWidth:true; Layout.preferredWidth:436; Layout.minimumWidth:310
                spacing:10
                Keys.onEscapePressed:stageBack.clicked()
                RowLayout {
                    Tap {
                        id:stageBack
                        glyph:"back"; compact:true; kind:"quiet"; tip:"Back to overlay settings"
                        onClicked:{ panel.choosingStages=false; chooseStages.forceActiveFocus() }
                    }
                    Type { text:"Status words"; size:18; strong:true; Layout.fillWidth:true }
                }
                Info { Layout.fillWidth:true; text:"A spinner appears while the microphone starts. Detailed stages replace the main status while active." }
                FocusScroll {
                    id:stageScroll
                    Layout.fillWidth:true; Layout.fillHeight:true; clip:true
                    contentWidth:availableWidth
                    ColumnLayout {
                        width:stageScroll.availableWidth-12; spacing:3
                        Repeater {
                            model:panel.statusIds
                            delegate:Setting {
                                id:stageRow
                                required property string modelData
                                required property int index
                                label:panel.statusNames[index]
                                Toggle {
                                    checked:panel.config.statusStages.includes(stageRow.modelData)
                                    onClicked:{
                                        const next=panel.config.statusStages.filter(id=>id!==stageRow.modelData)
                                        if(checked) next.push(stageRow.modelData)
                                        panel.save({statusWords:!!next.length,statusStages:next})
                                        panel.play(stageRow.modelData)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        RowLayout {
            Tap { glyph:"retry"; text:"Reset"; compact:true
                onClicked:panel.host.ask("Reset overlay","Restore the original settings for the current overlay?",()=>panel.save(panel.host.overlayInitial)) }
            Tap { visible:panel.retry; text:"Retry save"; compact:true; onClicked:panel.commit() }
            Info { Layout.fillWidth:true; text:panel.notice || (panel.saving ? "Saving…" : panel.external ? "Desktop preview active" : "Changes save automatically"); color:panel.retry?Theme.warn:Theme.muted }
            Tap { text:"Done"; kind:"primary"; onClicked:panel.close() }
        }
    }
}
