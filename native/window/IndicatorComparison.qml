pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "OverlayLinks.mjs" as Links

Popup {
    id: panel
    required property var host
    readonly property var styles: ["studio","wave","sine","dots","level","line","ribbon","echo","fireflies","scope","prism",
        "pulse","waterfall","radial","stars","peaks","comets","fountain","ripples","braid","needle",
        "warp", "circuit", "reactor", "glitch", "lattice", "silk", "lotus", "snowfall", "tide", "lanterns"]
    readonly property var names: ["Studio bars","Waveform","Sine wave","Pulsing dots","Level meter","Dotted line","Ribbon","Echo","Fireflies","Oscilloscope","Prism",
        "Heartbeat","Waterfall","Radial bars","Constellation","Twin peaks","Comet trails","Fountain","Ripples","Braid","Needle meter",
        "Warp drive", "Circuit board", "Reactor", "Pixel glitch", "Laser lattice", "Silk veil", "Lotus bloom", "Snowfall", "Moonlit tide", "Sky lanterns"]
    readonly property var positions: ["topLeft","top","topRight","left","right","bottomLeft","bottom","bottomRight","off"]
    readonly property var positionNames: ["Top left","Top center","Top right","Middle left","Middle right","Bottom left","Bottom center","Bottom right","Off"]
    readonly property var shapeNames: ["Capsule","Rounded","Square","Squircle","Beveled","Asymmetric","Ticket","Audio contour",
        "Lance", "Slant", "Pennant", "Bow tie", "Arch", "Shield", "Cloud", "Scalloped", "Folder tab", "Leaf"]
    readonly property var shapes: ["capsule","rounded","square","squircle","bevel","asymmetric","ticket","contour",
        "lance", "slant", "pennant", "bowtie", "arch", "shield", "cloud", "scallop", "tab", "leaf"]
    readonly property var statusIds: ["Recording","Stopping","Copying","Connecting","Uploading","Transcribing","Receiving","Cleaning","Waiting","Copy","Inserting","Cancelling"]
    readonly property var statusNames: ["Recording","Finishing audio","Preparing file","Connecting","Uploading","Transcribing","Receiving text","Cleaning up","Waiting in queue","Copying","Pasting","Cancelling"]
    property var changes: ({})
    readonly property var initial: Object.assign({pillShape:"capsule",visualSensitivity:100,visualSmoothness:35,hoverControls:true,
        loadingStyle:"studio",meter:true,timer:false,timerDelaySeconds:15,style:"studio",scale:100,overlayHeight:0,overlaySpeed:100,
        overlay:"bottom",overlayShadow:true,recordingLoop:false,loadingReactive:false,loadingMeter:true,
        loadingTimer:false,recordingDot:false,loadingSpinner:false,loadingOverrides:{},reduceMotion:false,
        followSystemMotion:false,preview:false,statusWords:false,overlayBackground:"",overlayBorder:"",overlayForeground:"",
        linkOverlayStyle:false,linkOverlayColor:false,linkOverlayMotion:false,linkOverlayMeter:true,
        linkOverlayTimer:true,linkOverlayIndicator:true,recordingColor:"",loadingColor:"",
        overlayOpacity:100,borderOpacity:20,borderWidth:1,statusStages:["Transcribing","Cleaning","Inserting"]},host.overlayInitial)
    readonly property var base: Object.assign({},initial,host.config,changes)
    readonly property var overrides: base.loadingOverrides
    readonly property var loading: Object.assign({},base,overrides)
    readonly property var config: showRecording ? base : loading
    readonly property bool previewRecording: stage==="Recording" || stage==="Starting"
    readonly property var previewConfig: previewRecording ? base : loading
    readonly property var links: Links.selection(base)
    readonly property int linkedCount: Links.choices.filter(f=>links[f.key]).length
    function focusLinkButton() { linkButton.forceActiveFocus() }
    function colorName(key,value) {
        if (!value) return key==="recordingColor" ? "App accent" : "Automatic"
        const palette=key==="recordingColor" ? recordingColor : backgroundColor
        return palette.solids.concat(palette.gradients).find(p=>p[1]===value)?.[0] || value.split(",").join(" · ")
    }
    // Even the narrowest settings pane fits a 244 px control group. Keep one
    // width so stacked rows never inherit a different track's layout on resize.
    readonly property int sliderWidth:126
    readonly property real rowControls:64+6+sliderWidth+48
    readonly property var enabledStages:statusIds.filter(id=>id!=="Recording" && config.statusStages.includes(id))
    readonly property bool reduced: previewConfig.followSystemMotion ? !!host.systemReducedMotion : !!previewConfig.reduceMotion
    property bool gallery:false
    property bool choosingStages:false
    property bool external:false
    property bool showRecording:true
    property string stage:"Recording"
    property int ms:0
    property var localLevels:[]
    property bool reading:false
    property int environment:1
    readonly property var levels:localLevels.length ? localLevels :
        visible && Theme.nativeIcons ? host.bridge.sampleLevels(environment) : []
    property string notice:""
    property int request:0
    property bool saving:false
    property bool retry:false
    readonly property bool liveAdjustment: !!host.status?.recording && changes.visualSmoothness!==undefined
    readonly property bool blocked: !!host.status?.busy
    readonly property var previewInfo: visible && Theme.nativeIcons ? host.bridge.configurePreview(renderSettings(), levels,!previewRecording) : ({})
    readonly property int token: previewInfo.revision || 0
    function renderSettings() {
        const subset={accentColor:base.accentColor || "#48bc78"}
        for(const key of host.profileData?.overlayKeys || []) subset[key]=base[key]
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
        const recording=mode==="Recording" || mode==="Starting"
        if (recording!==showRecording) flushColors()
        stage=mode
        showRecording=recording
        if (config.overlay==="off" && external) example(false)
    }
    function selectPhase(recording) {
        play(recording ? "Recording" : "Transcribing")
        if (!recording && config.statusWords && enabledStages.length && !enabledStages.includes(stage))
            stage=enabledStages[0]
        if (gallery) scrollToStyle()
    }
    function toggleStatus(enabled) {
        const patch={statusWords:enabled}
        if (enabled && !(showRecording ? config.statusStages : enabledStages).length)
            patch.statusStages=initial.statusStages
        save(patch)
        if (!showRecording) selectPhase(false)
        else if (enabled && !config.statusStages.includes("Recording") && !pinned("statusWords"))
            selectPhase(false)
    }
    function scrollToStyle() {
        Qt.callLater(()=>{
            if (!panel.gallery) return
            stylesList.forceLayout()
            stylesList.positionViewAtIndex(stylesList.currentIndex,ListView.Contain)
        })
    }
    function editStyle(recording) {
        gallery=true
        selectPhase(recording)
    }
    function match(recording) {
        save(recording ? {style:config.loadingStyle,recordingLoop:!config.loadingReactive}
                       : {loadingStyle:config.style,loadingReactive:!config.recordingLoop})
        selectPhase(recording)
    }
    function flushColors() {
        recordingColor.flush()
        loadingColor.flush()
        backgroundColor.flush()
        borderColor.flush()
        foregroundColor.flush()
    }
    function flush() {
        flushColors()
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
    function write(patch) {
        changes=Object.assign({},changes,patch)
        if (!liveAdjustment || !autosave.running) autosave.restart()
    }
    function save(patch) {
        Links.mirror(base,patch)
        if (showRecording) {
            write(patch)
            return
        }
        const edit={}
        for (const key of Object.keys(patch)) {
            if (pinned(key) || (key==="reduceMotion" || key==="followSystemMotion") &&
                (pinned("reduceMotion") || pinned("followSystemMotion"))) {
                if (!edit.loadingOverrides) edit.loadingOverrides=Object.assign({},overrides)
                edit.loadingOverrides[key]=patch[key]
            } else edit[key]=patch[key]
        }
        write(edit)
    }
    function pinned(key) {
        return !showRecording && overrides[key]!==undefined
    }
    function resetValue(key) {
        if (key==="overlayHeight") return 100
        return pinned(key) ? initial.loadingOverrides[key] ?? initial[key] : initial[key]
    }
    function resetKeys(keys) {
        const patch={}
        for (const key of keys) patch[key]=resetValue(key)
        save(patch)
    }
    function restore() {
        flushColors()
        write(host.overlayInitial)
        selectPhase(true)
    }
    function sample(index) {
        request++
        reading=false
        localLevels=[]
        environment=index
        notice=""
        selectPhase(true)
    }
    function useRecording() {
        const wasRecording=showRecording
        selectPhase(true)
        if (localLevels.length) {
            if (wasRecording) sample(environment)
            return
        }
        if (reading) return
        const id=++request
        reading=true
        notice="Reading local levels…"
        host.call("overlay.levels",{},data=>{
            if (id!==request) return
            reading=false
            localLevels=data
            notice=data.length ? "" : "No saved audio. Using simulation."
        },()=>{if (id===request) {reading=false;notice="Audio unavailable. Using simulation."}},true)
    }
    function source(style,recording) {
        if (!token) return ""
        return "image://indicator/"+style+"/"+(recording?"record":"load")+"/"+ms+"/"+token
    }
    parent:Overlay.overlay
    anchors.centerIn:parent
    width: Math.min(1160,parent.width-32)
    implicitHeight:820
    height:Math.min(implicitHeight,parent.height-24)
    readonly property bool compactView:height<620
    padding:compactView?14:20; modal:true; focus:true; enter:Appear {}
    closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside
    SettingHighlight { id:marker; viewport:options.contentItem as Flickable }
    function reveal(result) {
        open()
        if (result.anchor?.startsWith("Loading") || result.name?.startsWith("Loading")) selectPhase(false)
        if (result.anchor) { settled.anchorName=result.anchor; settled.restart() }
        else profileMarker.restart()
    }
    Timer {
        id:settled; interval:55; property string anchorName
        onTriggered:if (panel.visible) marker.jump(settingsColumn,anchorName)
    }
    SettingHighlight { id:presetGlow; parent:panel.contentItem }
    Timer {
        id:profileMarker; interval:55
        onTriggered:if (panel.visible) presetGlow.jump(panel.contentItem,"overlayPreset")
    }
    onAboutToShow: {
        if (!retry) { changes={}; notice="" }
        play("Recording")
        ms=0; gallery=false; choosingStages=false
        options.contentItem.contentY=0
    }
    OverlayLinks { id:linkDialog; panel:panel }
    Popup {
        id:copyDialog
        objectName:"overlayCopyDialog"
        parent:Overlay.overlay
        anchors.centerIn:parent
        modal:true; focus:true; padding:18
        width:Math.min(400,parent.width-24)
        background:Rectangle { color:Theme.paper; radius:14; border.color:Theme.line }
        contentItem:ColumnLayout {
            spacing:12
            RowLayout {
                Layout.fillWidth:true
                Type { text:"Copy style and motion once"; size:17; strong:true; Layout.fillWidth:true }
                Tap { compact:true; glyph:"close"; tip:"Cancel"; kind:"quiet"; onClicked:copyDialog.close() }
            }
            Info {
                Layout.fillWidth:true
                text:"Replace the other animation and its motion. Existing links and colors stay as they are."
            }
            Repeater {
                model:["Recording","Loading"]
                delegate:Tap {
                    required property int index
                    required property string modelData
                    objectName:"copyFrom"+modelData
                    Layout.fillWidth:true
                    text:"Copy "+modelData+" to "+(index?"Recording":"Loading")
                    onClicked:{ panel.match(index===1); copyDialog.close() }
                }
            }
        }
    }
    Popup {
        id:timerDialog
        objectName:"timerDelayDialog"
        parent:Overlay.overlay
        anchors.centerIn:parent
        modal:true; focus:true; padding:18
        width:Math.min(330,parent.width-24)
        background:Rectangle { color:Theme.paper; radius:14; border.color:Theme.line }
        onAboutToShow:delayField.text=String(panel.base.timerDelaySeconds)
        onOpened:{ delayField.forceActiveFocus(); delayField.selectAll() }
        function applyDelay() {
            if (!delayField.acceptableInput) return
            panel.save({timerDelaySeconds:Number(delayField.text)})
            close()
        }
        contentItem:ColumnLayout {
            spacing:12
            Type { text:"Recording time"; strong:true; size:17 }
            RowLayout {
                Type { text:"Show after"; Layout.fillWidth:true }
                Field {
                    id:delayField
                    objectName:"delaySeconds"
                    Accessible.name:"Delay in seconds"
                    Layout.preferredWidth:80
                    validator:RegularExpressionValidator { regularExpression:/[0-9]{1,4}/ }
                    onAccepted:if (saveDelay.enabled) timerDialog.applyDelay()
                }
                Type { text:"seconds" }
            }
            Info { text:"Use 0 to show immediately. Maximum 3,600 seconds."; Layout.fillWidth:true }
            RowLayout {
                Layout.alignment:Qt.AlignRight
                Tap { text:"Cancel"; onClicked:timerDialog.close() }
                Tap {
                    id:saveDelay; text:"Save"; kind:"primary"
                    enabled:delayField.acceptableInput && Number(delayField.text)<=3600
                    onClicked:timerDialog.applyDelay()
                }
            }
        }
    }
    onAboutToHide: { linkDialog.close(); copyDialog.close(); timerDialog.close(); flush(); if(external) example(false) }
    onClosed:{
        request++
        localLevels=[]
        reading=false
        if (Theme.nativeIcons) host.bridge.releasePreview()
    }
    onBlockedChanged: if (blocked && external) example(false)
    onTokenChanged: if (visible && external) syncExample.restart()
    onStageChanged: {
        if (visible && external) syncExample.restart()
    }
    onLevelsChanged: if (visible && external) syncExample.restart()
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
    // Qt already scales sourceSize by the window DPR. Paint that many physical
    // pixels at an integer device origin, even when a centered card or its
    // parent column starts on a half pixel.
    component RasterPreview: Image {
        required property size logicalSize
        readonly property real ratio: panel.host.bridge?.windowScale || Screen.devicePixelRatio || 1
        readonly property point origin: {
            let left=0, top=0
            for (let node=parent; node; node=node.parent) {
                left+=node.x
                top+=node.y
            }
            return Qt.point(left,top)
        }
        sourceSize:Qt.size(Math.max(1,Math.round(logicalSize.width)),Math.max(1,Math.round(logicalSize.height)))
        width:Math.round(sourceSize.width*ratio)/ratio
        height:Math.round(sourceSize.height*ratio)/ratio
        x:Math.round((origin.x+(parent.width-width)/2)*ratio)/ratio-origin.x
        y:Math.round((origin.y+(parent.height-height)/2)*ratio)/ratio-origin.y
        cache:false
        smooth:false
    }
    component StylePreview: RasterPreview {
        objectName:"styleImage"
        readonly property real fit:Math.min(parent.width/146,parent.height/32)
        logicalSize:Qt.size(146*fit,32*fit)
    }
    component GroupHeading: RowLayout {
        required property string title
        objectName:"group-"+title
        Layout.fillWidth:true
        Layout.topMargin:title==="Layout" ? 2 : 14
        spacing:12
        Type { text:parent.title; strong:true; size:15; color:Theme.accent }
        Rectangle { Layout.fillWidth:true; implicitHeight:1; color:Theme.line }
    }
    component OverlaySetting: Setting { Layout.minimumWidth:0; controlsWidth:panel.rowControls }
    component OverlayColor: ColorSetting { Layout.minimumWidth:0; controlsWidth:panel.rowControls }
    component Actions: Item {
        id:actions
        required property var fields
        required property string title
        property Item fallbackFocus:panel.contentItem
        implicitWidth:64; implicitHeight:30
        Tap {
            objectName:"resize-"+actions.fields[0]
            visible:actions.fields[0]==="scale"
            glyph:panel.config.overlayHeight?"maximize-2":"expand"
            tip:panel.config.overlayHeight?"Link width and height":"Adjust width and height separately"
            kind:"active"; compact:true
            onClicked:panel.save({overlayHeight:panel.config.overlayHeight?0:panel.config.scale})
        }
        Tap {
            x:34
            objectName:"reset-"+actions.fields[0]
            compact:true; glyph:"rotate-ccw"; kind:"quiet"
            visible:actions.fields.some(key=>JSON.stringify(panel.config[key])!==JSON.stringify(panel.resetValue(key)))
            tip:"Reset "+actions.title.toLowerCase()
            onClicked:{
                actions.fallbackFocus.forceActiveFocus()
                panel.resetKeys(actions.fields)
            }
        }
    }
    component SwitchSetting: OverlaySetting {
        id: setting
        required property string key
        Toggle {
            checked:!!panel.config[setting.key]
            Accessible.name:setting.label
            onClicked:panel.save({[setting.key]:checked})
        }
        leadingActions:Actions { fields:[setting.key]; title:setting.label }
    }
    component Adjustment: OverlaySetting {
        id: adjustment
        rightAlignControls:true
        required property string key
        property int low:0
        property int high:100
        property int step:5
        property string unit:"%"
        leadingActions:Actions { fields:[adjustment.key]; title:adjustment.label; fallbackFocus:slider }
        Slider {
            id:slider
            objectName:"slider-"+adjustment.key
            implicitWidth:panel.sliderWidth; implicitHeight:32
            Layout.minimumWidth:panel.sliderWidth; Layout.maximumWidth:panel.sliderWidth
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
        Type {
            objectName:"value-"+adjustment.key
            text:Math.round(slider.value)+adjustment.unit
            Layout.minimumWidth:42; Layout.preferredWidth:42; Layout.maximumWidth:42
            horizontalAlignment:Text.AlignRight
        }
    }
    component StyleCard: Button {
        id: card
        required property bool recording
        objectName:recording ? "recordingStyle" : "loadingStyle"
        readonly property string style:panel.config[recording?"style":"loadingStyle"]
        readonly property string name:panel.names[panel.styles.indexOf(style)] || style
        implicitWidth:136; implicitHeight:panel.compactView?78:104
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
            Item {
                Layout.fillWidth:true; Layout.preferredHeight:panel.compactView?22:36; Layout.preferredWidth:105
                StylePreview { source:panel.gallery?"":panel.source(card.style,card.recording) }
            }
            Type { text:card.name; size:13; color:Theme.muted; Layout.fillWidth:true }
        }
        onClicked:panel.editStyle(recording)
    }

    contentItem:ColumnLayout {
        spacing:panel.compactView?10:14
        RowLayout {
            spacing:10
            Type { text:"Recording overlay"; size:20; strong:true; Layout.fillWidth:true }
            Tap {
                id:linkButton; objectName:"linkSettings"
                glyph:"link"; text:panel.width<800 ? "Link…" : "Link settings…"
                tip:panel.linkedCount+" of "+Links.choices.length+" settings linked"
                onClicked:linkDialog.open()
            }
            ProfilePicker { host:panel.host; group:"overlayPresets" }
            Rectangle { implicitWidth:1; implicitHeight:22; color:Theme.line }
            Tap { glyph:"close"; tip:"Close overlay settings"; kind:"quiet"; onClicked:panel.close() }
        }
        RowLayout {
            spacing:panel.compactView?12:20; Layout.fillWidth:true; Layout.fillHeight:true; Layout.minimumHeight:0
            ColumnLayout {
                Layout.fillHeight:true
                Layout.fillWidth:true
                Layout.preferredWidth:378; Layout.minimumWidth:292
                spacing:panel.compactView?6:12
                RowLayout {
                    Type { text:panel.previewRecording?"Recording preview":"Loading preview"; strong:true }
                    Info {
                        Layout.fillWidth:true; horizontalAlignment:Text.AlignHCenter
                        text:preview.fit<.99 ? Math.round(preview.fit*100)+"% view" : ""
                    }
                    Tap {
                        glyph:panel.external?"shrink":"external-link"; compact:true
                        text:panel.external?"Close preview":"Pop out"
                        kind:panel.external?"active":"normal"
                        enabled:!panel.blocked && panel.previewConfig.overlay!=="off"
                        tip:panel.blocked ? "Wait until recording finishes" : panel.external?"Close desktop preview":"Preview on desktop"
                        onClicked:panel.example(!panel.external)
                    }
                }
                Rectangle {
                    Layout.fillWidth:true; radius:12; color:Theme.canvas; border.color:Theme.line
                    Layout.preferredHeight:Math.max(panel.compactView ? 84 : 104, preview.height+22)
                    Layout.minimumHeight:Layout.preferredHeight
                    Type { anchors.centerIn:parent; visible:panel.previewConfig.overlay==="off"; text:"Overlay off"; color:Theme.muted }
                    RasterPreview {
                        id:preview; objectName:"overlayFrame"
                        visible:panel.previewConfig.overlay!=="off"
                        readonly property bool hasWords: !!panel.previewConfig.preview && panel.stage!=="Starting"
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
                        logicalSize:Qt.size((natural?.width || 242)*fit,(natural?.height || 62)*fit)
                        readonly property bool controls:overBody
                        readonly property real fade:controls ? 1 : 0
                        readonly property bool canHover:visible && panel.opened && panel.host.active &&
                            panel.previewConfig.hoverControls && !timerDialog.visible && !linkDialog.visible && !copyDialog.visible
                        readonly property bool overBody:preview.canHover && hover.hovered
                        Item {
                            x:preview.body.x*preview.factor
                            y:preview.body.y*preview.factor+preview.height-(panel.previewInfo.normal?.height || 62)*preview.fit
                            width:preview.body.width*preview.factor
                            height:preview.body.height*preview.factor
                            HoverHandler { id:hover; enabled:preview.canHover }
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
                        readonly property string framePath:"image://indicator/frame/"+panel.stage+"/"+panel.ms+"/"+panel.token+"/"
                            +(preview.fade>0?"controls/"+preview.fade:"normal/1")+"/"+preview.scrollBack+"/"+preview.ratio+"/"+preview.fit
                        source:panel.token && visible ? preview.framePath : ""
                    }
                }
                RowLayout {
                    Layout.fillWidth:true
                    visible:!panel.choosingStages
                    Choice {
                        objectName:"sampleEnvironment"
                        visible:panel.showRecording
                        model:["Quiet speech","Normal speech","Office","Bus or plane"]
                        displayText:panel.localLevels.length?"Last recording":currentText
                        Layout.fillWidth:true; Layout.minimumWidth:108; implicitHeight:34
                        currentIndex:panel.environment
                        Accessible.name:"Simulated audio environment"
                        onActivated:i=>panel.sample(i)
                    }
                    Type {
                        visible:!panel.showRecording; Layout.fillWidth:true; color:Theme.muted
                        text:panel.config.loadingReactive?"Simulated levels":"Loading loop"
                    }
                    Tap {
                        objectName:"lastRecording"; enabled:!panel.reading
                        glyph:"wave"; kind:panel.localLevels.length && panel.showRecording?"active":"quiet"; compact:true
                        text:panel.localLevels.length && panel.showRecording?"Use simulation":"Use last recording"
                        tip:"Use up to 12 seconds of local audio levels without playing or sending audio"
                        onClicked:panel.useRecording()
                    }
                }
                RowLayout {
                    Layout.fillWidth:true
                    visible:!panel.choosingStages && (panel.showRecording ? !panel.compactView : panel.config.statusWords && !!panel.enabledStages.length)
                    Type {
                        Layout.fillWidth:true; color:Theme.muted; size:13
                        text:panel.showRecording ? (panel.localLevels.length ? "Local levels only" : "Simulated audio") : "Preview status"
                    }
                    Tap {
                        visible:panel.showRecording
                        compact:true; kind:panel.stage==="Starting"?"active":"quiet"; glyph:"mic"
                        text:panel.stage==="Starting"?"Preview recording":"Preview mic startup"
                        onClicked:panel.play(panel.stage==="Starting"?"Recording":"Starting")
                    }
                    Choice {
                        visible:!panel.showRecording
                        implicitHeight:32; implicitWidth:178
                        Accessible.name:"Preview status text during loading"
                        model:panel.enabledStages.map(id=>panel.statusNames[panel.statusIds.indexOf(id)])
                        currentIndex:panel.enabledStages.indexOf(panel.stage)
                        onActivated:i=>panel.play(panel.enabledStages[i])
                    }
                }
                Info {
                    visible:panel.choosingStages
                    Layout.fillWidth:true
                    text:"Previewing "+(panel.statusNames[panel.statusIds.indexOf(panel.stage)] || "microphone startup")+"."
                }
                RowLayout {
                    visible:!panel.gallery && !panel.choosingStages
                    StyleCard { recording:true }
                    StyleCard { recording:false }
                }
                RowLayout {
                    visible:!panel.gallery && !panel.choosingStages
                    Info {
                        Layout.fillWidth:true
                        text:panel.base.linkOverlayStyle ? "Styles are linked." : "Select a card to browse styles."
                    }
                    Tap {
                        objectName:"copyStyles"; compact:true; kind:"quiet"; glyph:"copy"
                        text:"Copy once…"
                        tip:"Copy style and motion once"
                        onClicked:{ panel.flushColors(); copyDialog.open() }
                    }
                }
                Item { visible:!panel.gallery || panel.choosingStages; Layout.fillHeight:true }
                RowLayout {
                    visible:panel.gallery && !panel.choosingStages
                    Tap { glyph:"back"; text:"Back"; compact:true; kind:"quiet"; onClicked:panel.gallery=false }
                    Type { Layout.fillWidth:true; horizontalAlignment:Text.AlignRight; strong:true; text:panel.showRecording?"Recording styles":"Loading styles" }
                }
                ListView {
                    id:stylesList
                    onHeightChanged:if (panel.gallery && height>0) panel.scrollToStyle()
                    visible:panel.gallery && !panel.choosingStages
                    Layout.fillWidth:true; Layout.fillHeight:true; clip:true; spacing:6
                    ScrollBar.vertical:ScrollBar {}
                    cacheBuffer:0
                    model:panel.gallery ? panel.styles : []
                    currentIndex:panel.gallery ? panel.styles.indexOf(panel.config[panel.showRecording?"style":"loadingStyle"]) : -1
                    delegate:Button {
                        id:row
                        required property string modelData
                        required property int index
                        objectName:"style-"+modelData
                        width:stylesList.width-12; height:48; padding:9; hoverEnabled:true
                        readonly property string key:panel.showRecording?"style":"loadingStyle"
                        highlighted:panel.config[key]===modelData
                        Accessible.name:panel.names[index]+(panel.showRecording?" for recording":" for loading")
                        Accessible.checked:highlighted
                        contentItem:RowLayout {
                            Type { Layout.fillWidth:true; text:panel.names[row.index]; size:13 }
                            Item {
                                Layout.preferredWidth:132; Layout.preferredHeight:32
                                StylePreview { source:panel.source(row.modelData,panel.showRecording) }
                            }
                        }
                        background:Rectangle {radius:10; border.color:row.highlighted || row.visualFocus?Theme.accent:Theme.line
                            color:row.highlighted?Theme.shade:row.hovered?Theme.hover:Theme.canvas}
                        onVisualFocusChanged:if(visualFocus) stylesList.positionViewAtIndex(index,ListView.Contain)
                        onClicked:{
                            if(panel.showRecording) panel.stage="Recording"
                            panel.save({[key]:modelData})
                        }
                    }
                }
            }
            Rectangle { Layout.fillHeight:true; implicitWidth:1; color:Theme.line }
            ColumnLayout {
                visible:!panel.choosingStages
                Layout.fillHeight:true; Layout.fillWidth:true; Layout.preferredWidth:450; Layout.minimumWidth:310
                spacing:12
                Rectangle {
                    Layout.fillWidth:true; implicitHeight:42
                    radius:11; color:Theme.canvas; border.color:Theme.line
                    RowLayout {
                        anchors.fill:parent; anchors.margins:4; spacing:4
                        Repeater {
                            model:["Recording","Loading"]
                            delegate:Tap {
                                required property int index
                                required property string modelData
                                objectName:"tab-"+modelData
                                text:modelData; glyph:index===0?"mic":"refresh-cw"
                                Layout.fillWidth:true; Layout.fillHeight:true; compact:true
                                kind:panel.showRecording===(index===0)?"active":"quiet"
                                Accessible.checked:panel.showRecording===(index===0)
                                onClicked:panel.selectPhase(index===0)
                            }
                        }
                    }
                }
                FocusScroll {
                    id:options
                    Layout.fillHeight:true; Layout.fillWidth:true; Layout.minimumHeight:0
                    clip:true; contentWidth:availableWidth; contentHeight:settingsColumn.implicitHeight+8
                    ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
                    ColumnLayout {
                        id:settingsColumn; spacing:panel.height<750?9:12; x:5; width:options.width-18
                        GroupHeading { id:layoutGroup; title:"Layout" }
                        OverlaySetting {
                            label:"Position"
                            Choice {
                                implicitWidth:162
                                model:panel.positionNames
                                currentIndex:panel.positions.indexOf(panel.config.overlay)
                                onActivated:i=>{
                                    panel.save({overlay:panel.positions[i]})
                                    if(panel.external && panel.positions[i]==="off") panel.example(false)
                                }
                            }
                            leadingActions:Actions { fields:["overlay"]; title:"Position" }
                        }
                        OverlaySetting {
                            label:"Shape"
                            Choice {
                                implicitWidth:162
                                model:panel.shapeNames
                                currentIndex:panel.shapes.indexOf(panel.config.pillShape)
                                onActivated:i=>panel.save({pillShape:panel.shapes[i]})
                            }
                            leadingActions:Actions { fields:["pillShape"]; title:"Shape" }
                        }
                        Adjustment {
                            key:"scale"; label:panel.config.overlayHeight?"Width":"Overlay size"; low:75; high:200
                            help:Math.round(242*panel.config.scale/100)+" × "+Math.round(62*(panel.config.overlayHeight || panel.config.scale)/100)+" px"
                                +(panel.config.overlayHeight?"":" · proportional")
                        }
                        Adjustment { key:"overlayHeight"; visible:!!panel.config.overlayHeight; label:"Height"; low:75; high:200 }
                        GroupHeading { id:animationGroup; title:"Animation" }
                        SwitchSetting {
                            key:panel.showRecording?"meter":"loadingMeter"; label:panel.showRecording?"Audio activity":"Loading animation"
                        }
                        OverlayColor { id:recordingColor; visible:panel.showRecording; host:panel; key:"recordingColor"; label:"Recording color"
                            leadingActions:Actions { fields:["recordingColor"]; title:"Recording color" }
                        }
                        OverlayColor { id:loadingColor; visible:!panel.showRecording; host:panel; key:"loadingColor"; label:"Loading color"
                            leadingActions:Actions { fields:["loadingColor"]; title:"Loading color" }
                        }
                        OverlaySetting {
                            label:panel.showRecording?"Recording motion":"Loading motion"
                            help:panel.showRecording ? (panel.config.recordingLoop?"A continuous loop ignores the microphone.":"Responds to your voice.") :
                                 (panel.config.loadingReactive?"A simulated wave drives the meter.":"Repeats while Kol processes audio.")
                            Choice {
                                implicitWidth:162
                                model:panel.showRecording ? ["Microphone","Loading loop"] : ["Loading loop","Audio pattern"]
                                currentIndex:(panel.showRecording?panel.config.recordingLoop:panel.config.loadingReactive)?1:0
                                onActivated:i=>panel.save({[panel.showRecording?"recordingLoop":"loadingReactive"]:i===1})
                            }
                        }
                        Adjustment {
                            key:"overlaySpeed"; label:"Animation speed"; low:25; high:500
                            help:panel.showRecording && !panel.config.recordingLoop ? "Levels stay live." : ""
                        }
                        Adjustment {
                            key:"visualSmoothness"; label:"Smoothness"
                            active:panel.showRecording ? !panel.config.recordingLoop && !!panel.config.meter :
                                !!panel.config.loadingReactive && !!panel.config.loadingMeter
                            visible:active
                        }
                        Adjustment { key:"visualSensitivity"; label:"Visual sensitivity"; low:50; high:250 }
                        OverlaySetting {
                            label:"Motion preference"
                            help:"Reduced motion keeps audio levels visible."
                            Choice { implicitWidth:156; model:["Always animate","Follow system","Reduced"]
                                currentIndex:panel.config.followSystemMotion?1:panel.config.reduceMotion?2:0
                                onActivated:i=>panel.save({followSystemMotion:i===1,reduceMotion:i===2}) }
                            leadingActions:Actions { fields:["followSystemMotion","reduceMotion"]; title:"Motion preference" }
                        }
                        GroupHeading { id:frameGroup; title:"Background & border" }
                        OverlayColor {
                            id:backgroundColor; host:panel; key:"overlayBackground"; label:"Background"
                            leadingActions:Actions { fields:["overlayBackground"]; title:"Background" }
                        }
                        Adjustment { key:"overlayOpacity"; label:"Background opacity" }
                        SwitchSetting { key:"overlayShadow"; label:"Shadow" }
                        OverlayColor {
                            id:borderColor; host:panel; key:"overlayBorder"; label:"Border color"
                            leadingActions:Actions { fields:["overlayBorder"]; title:"Border color" }
                        }
                        Adjustment { key:"borderWidth"; label:"Border width"; high:4; step:1; unit:" px" }
                        Adjustment { key:"borderOpacity"; label:"Border opacity" }
                        GroupHeading { id:detailsGroup; title:"Indicators & controls" }
                        OverlaySetting {
                            label:panel.showRecording?"Recording time":"Show recorded length"
                            Tap {
                                visible:panel.showRecording
                                objectName:"timerDelayButton"
                                glyph:"settings"; compact:true; kind:"quiet"
                                tip:panel.base.timerDelaySeconds ? "Show after "+panel.base.timerDelaySeconds+" seconds" : "Show immediately"
                                onClicked:timerDialog.open()
                            }
                            Toggle {
                                checked:panel.showRecording ? !!panel.config.timer : !!panel.config.loadingTimer
                                onClicked:panel.save(panel.showRecording ? {timer:checked} : {loadingTimer:checked})
                            }
                        }
                        SwitchSetting { key:panel.showRecording?"recordingDot":"loadingSpinner"; label:panel.showRecording?"Recording dot":"Loading spinner" }
                        OverlaySetting {
                            label:"Show status words"
                            help:!panel.config.statusWords ? "Choose which stages to show." :
                                panel.config.statusStages.length===1 ? "1 stage selected" : panel.config.statusStages.length+" stages selected"
                            Tap {
                                id:chooseStages
                                glyph:"settings"; compact:true; kind:"quiet"; tip:"Choose status words"
                                onClicked:{ panel.choosingStages=true; stageBack.forceActiveFocus() }
                            }
                            Toggle { checked:!!panel.config.statusWords; onClicked:panel.toggleStatus(checked) }
                            leadingActions:Actions { fields:["statusWords","statusStages"]; title:"Status words" }
                        }
                        OverlayColor {
                            id:foregroundColor; host:panel; key:"overlayForeground"; label:"Status text"
                            leadingActions:Actions { fields:["overlayForeground"]; title:"Status text" }
                        }
                        SwitchSetting {
                            key:"preview"; label:"Show dictated words"
                            help:"Scroll over the text to review live words when available."
                        }
                        SwitchSetting { key:"hoverControls"; label:"Show controls on hover" }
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
                        onClicked:{
                            panel.choosingStages=false
                            panel.play(panel.showRecording?"Recording":panel.enabledStages[0] || "Transcribing")
                            chooseStages.forceActiveFocus()
                        }
                    }
                    Type { text:"Status words"; size:18; strong:true; Layout.fillWidth:true }
                }
                Info {
                    Layout.fillWidth:true
                    text:panel.showRecording ? "These stages apply to both phases unless you customize loading. The microphone always starts with a spinner." :
                        "Choose the labels that appear after recording stops. Detailed stages replace Transcribing while active."
                }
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
                                visible:panel.showRecording || modelData!=="Recording"
                                Toggle {
                                    checked:panel.config.statusStages.includes(stageRow.modelData)
                                    onClicked:{
                                        const next=panel.config.statusStages.filter(id=>id!==stageRow.modelData)
                                        if(checked) next.push(stageRow.modelData)
                                        panel.save({statusWords:next.some(id=>panel.showRecording || id!=="Recording"),statusStages:next})
                                        panel.stage=stageRow.modelData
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
                onClicked:panel.host.ask("Reset overlay","Restore recording and loading settings for the current preset?",()=>panel.restore()) }
            Tap { visible:panel.retry; text:"Retry save"; compact:true; onClicked:panel.commit() }
            Info { Layout.fillWidth:true; text:panel.notice || (panel.saving ? "Saving…" : panel.external ? "Desktop preview active" : "Changes save automatically"); color:panel.retry?Theme.warn:Theme.muted }
            Tap { text:"Done"; kind:"primary"; onClicked:panel.close() }
        }
    }
}
