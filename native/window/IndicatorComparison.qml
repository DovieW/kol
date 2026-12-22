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
    readonly property var initial: Object.assign({pillShape:"capsule",visualSensitivity:100,visualSmoothness:35,hoverControls:true,
        loadingStyle:"studio",meter:true,timer:false,timerDelaySeconds:15,style:"studio",scale:100,overlayHeight:0,overlaySpeed:100,
        overlay:"bottom",overlayShadow:true,recordingLoop:false,loadingReactive:false,loadingMeter:true,
        loadingTimer:false,recordingDot:false,loadingSpinner:false,loadingOverrides:{},reduceMotion:false,
        followSystemMotion:false,preview:false,statusWords:false,overlayBackground:"",overlayBorder:"",overlayForeground:"",
        linkOverlayStyle:false,linkOverlayColor:false,recordingColor:"",loadingColor:"",
        overlayOpacity:100,borderOpacity:20,borderWidth:1,statusStages:["Transcribing","Cleaning","Inserting"]},host.overlayInitial)
    readonly property var base: Object.assign({},initial,host.config,changes)
    readonly property var overrides: base.loadingOverrides
    readonly property var loading: Object.assign({},base,overrides)
    readonly property var config: showRecording ? base : loading
    readonly property bool previewRecording: stage==="Recording" || stage==="Starting"
    readonly property var previewConfig: previewRecording ? base : loading
    readonly property var sharedKeys:host.profileData?.loadingKeys || []
    readonly property var surfaceKeys:["overlayBackground","overlayBorder"]
    readonly property real sliderWidth:settingsColumn.width<424 ? 114 : 126
    readonly property real rowControls:98+6+sliderWidth+48
    readonly property var enabledStages:statusIds.filter(id=>id!=="Recording" && config.statusStages.includes(id))
    readonly property bool reduced: previewConfig.followSystemMotion ? !!host.systemReducedMotion : !!previewConfig.reduceMotion
    property bool gallery:false
    property bool advanced:false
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
        options.contentItem.contentY=0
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
    // Keep edited rows in place even when a reset removes the override.
    property var retained: ({})
    function advancedRow(key) {
        return advanced || changed(key) || !!retained[(showRecording ? "r" : "l")+key]
    }
    function retain(keys) {
        const prefix=showRecording ? "r" : "l"
        const added=keys.filter(key=>!retained[prefix+key])
        if (!added.length) return
        const next=Object.assign({},retained)
        for (const key of added) next[prefix+key]=true
        retained=next
    }
    function write(patch) {
        changes=Object.assign({},changes,patch)
        if (!liveAdjustment || !autosave.running) autosave.restart()
    }
    function save(patch) {
        if (base.linkOverlayStyle && (patch.style!==undefined || patch.loadingStyle!==undefined))
            patch.style=patch.loadingStyle=patch.style ?? patch.loadingStyle
        if (base.linkOverlayColor && (patch.recordingColor!==undefined || patch.loadingColor!==undefined))
            patch.recordingColor=patch.loadingColor=patch.recordingColor ?? patch.loadingColor
        retain(Object.keys(patch))
        if (showRecording) {
            write(patch)
            return
        }
        const edit={}
        for (const key of Object.keys(patch)) {
            const pair=key==="statusWords" || key==="statusStages" ? ["statusWords","statusStages"] :
                       key==="followSystemMotion" || key==="reduceMotion" ? ["followSystemMotion","reduceMotion"] : [key]
            if (pair.some(field=>pinned(field))) {
                if (!edit.loadingOverrides) edit.loadingOverrides=Object.assign({},overrides)
                edit.loadingOverrides[key]=patch[key]
            } else edit[key]=patch[key]
        }
        write(edit)
    }
    function pinned(key) {
        return !showRecording && overrides[key]!==undefined
    }
    function changed(key) {
        return pinned(key) || JSON.stringify(config[key])!==JSON.stringify(initial[key])
    }
    function resetKeys(keys) {
        const patch={}
        for (const key of keys) patch[key]=key==="overlayHeight" ? 100 : initial[key]
        save(patch)
    }
    function toggleLink(keys) {
        if (keys[0]==="recordingColor" || keys[0]==="loadingColor") {
            if (base.linkOverlayColor) write({linkOverlayColor:false})
            else linkDialog.choose("color")
            return
        }
        if (keys.some(key=>overrides[key]!==undefined)) {
            linkShared(keys,showRecording)
            return
        }
        flushColors()
        retain(keys)
        const next=Object.assign({},overrides)
        for (const key of keys) next[key]=base[key]
        write({loadingOverrides:next})
    }
    function linkShared(keys,keepRecording) {
        flushColors()
        retain(keys.filter(key=>overrides[key]!==undefined))
        const next=Object.assign({},overrides)
        const edit={loadingOverrides:next}
        for (const key of keys) {
            if (!keepRecording && next[key]!==undefined) edit[key]=next[key]
            delete next[key]
        }
        write(edit)
    }
    function restore() {
        flushColors()
        retain(Object.keys(initial).filter(key=>changed(key)))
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
        if (result.expand==="overlayAdvanced") advanced=true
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
        retained={}
        if (!retry) { changes={}; notice="" }
        play("Recording")
        ms=0; gallery=false; advanced=false; choosingStages=false
        options.contentItem.contentY=0
    }
    Popup {
        id:linkDialog
        objectName:"overlayLinkDialog"
        parent:Overlay.overlay
        anchors.centerIn:parent
        modal:true; focus:true; padding:18
        width:Math.min(400,parent.width-24)
        background:Rectangle { color:Theme.paper; radius:14; border.color:Theme.line }
        readonly property var scopes:["surface","style","color","shared"]
        property bool copyOnce:false
        readonly property string scope:copyOnce?"copy":scopes[groupChoice.currentIndex]
        function choose(group) {
            panel.flushColors()
            copyOnce=group==="copy"
            groupChoice.currentIndex=Math.max(0,scopes.indexOf(group))
            open()
        }
        function apply(keepRecording) {
            const chosen=panel.base
            if (scope==="copy") panel.match(!keepRecording)
            else if (scope==="style") {
                const style=keepRecording ? chosen.style : chosen.loadingStyle
                panel.write({linkOverlayStyle:true,style,loadingStyle:style})
            } else if (scope==="color") {
                const color=keepRecording ? chosen.recordingColor : chosen.loadingColor
                panel.write({linkOverlayColor:true,recordingColor:color,loadingColor:color})
            } else panel.linkShared(scope==="surface"?panel.surfaceKeys:panel.sharedKeys,keepRecording)
            close()
        }
        contentItem:ColumnLayout {
            spacing:12
            RowLayout {
                Layout.fillWidth:true
                Type { text:linkDialog.copyOnce?"Copy style and motion once":"Link Recording and Loading"; size:17; strong:true; Layout.fillWidth:true }
                Tap { compact:true; glyph:"close"; tip:"Cancel"; kind:"quiet"; onClicked:linkDialog.close() }
            }
            Choice {
                id:groupChoice
                objectName:"linkScope"; Accessible.name:"Settings to link"
                visible:!linkDialog.copyOnce
                Layout.fillWidth:true
                model:["Background and border colors","Animation style","Animation color","All shared settings"]
            }
            Info {
                Layout.fillWidth:true
                text:linkDialog.copyOnce ? "Replace the other animation and its motion. Existing links and colors stay as they are." :
                    linkDialog.scope==="style" ? "Choose one style for both. Editing either style will update both. Motion and color stay as they are." :
                    linkDialog.scope==="color" ? "Use the same animation color on both tabs. Editing either color will update both." :
                    linkDialog.scope==="surface" ? "Keep both background and border colors in sync. Width, opacity and animations stay as they are." :
                    "Link position, shape, size, speed and all shared advanced settings. Style and color links stay as they are. Each tab keeps its motion, timer and indicators."
            }
            Repeater {
                model:["Recording","Loading"]
                delegate:Tap {
                    required property int index
                    required property string modelData
                    objectName:"keep"+modelData
                    Layout.fillWidth:true
                    readonly property string styleName:panel.names[panel.styles.indexOf(index ? panel.base.loadingStyle : panel.base.style)] || ""
                    text:linkDialog.copyOnce ? "Copy "+modelData+" to "+(index?"Recording":"Loading") :
                        "Keep "+modelData+(linkDialog.scope==="style"?" · "+styleName:"")
                    onClicked:linkDialog.apply(index===0)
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
    onAboutToHide: { preview.clearHover(); linkDialog.close(); timerDialog.close(); flush(); if(external) example(false) }
    onClosed:{
        request++
        localLevels=[]
        reading=false
        if (Theme.nativeIcons) host.bridge.releasePreview()
    }
    onBlockedChanged: if (blocked && external) example(false)
    onTokenChanged: if (visible && external) syncExample.restart()
    onStageChanged: {
        preview.clearHover()
        if (visible && external) syncExample.restart()
    }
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
    component AdvancedButton: Tap {
        objectName:"advancedOverlay"
        text:"Advanced"; Layout.fillWidth:true; alignLeft:true
        kind:panel.advanced?"active":"normal"; glyph:panel.advanced?"down":"next"
        onClicked:{
            panel.advanced=!panel.advanced
            if (panel.advanced) revealAdvanced.restart()
        }
    }
    component OverlaySetting: Setting { controlsWidth:panel.rowControls }
    component OverlayColor: ColorSetting { controlsWidth:panel.rowControls }
    component Actions: Item {
        id:actions
        required property var fields
        required property string title
        property Item fallbackFocus:panel.contentItem
        implicitWidth:98; implicitHeight:30
        readonly property bool colorPair:fields[0]==="recordingColor" || fields[0]==="loadingColor"
        readonly property bool separate:colorPair ? !panel.base.linkOverlayColor :
            fields.some(key=>panel.overrides[key]!==undefined)
        Tap {
            id:linkAction
            objectName:"link-"+actions.fields[0]
            visible:actions.colorPair || panel.sharedKeys.includes(actions.fields[0])
            glyph:actions.separate?"unlink":"link"
            compact:true; kind:actions.separate?"quiet":"active"
            tip:actions.title+(actions.separate ? (actions.colorPair ? " · Link colors…" :
                " · Link both using "+(panel.showRecording?"Recording":"Loading")) :
                " · Edits affect both. Unlink to edit separately.")
            onClicked:panel.toggleLink(actions.fields)
        }
        Tap {
            x:34
            objectName:"resize-"+actions.fields[0]
            visible:actions.fields[0]==="scale"
            glyph:panel.config.overlayHeight?"maximize-2":"expand"
            tip:panel.config.overlayHeight?"Link width and height":"Adjust width and height separately"
            kind:"active"; compact:true
            onClicked:panel.save({overlayHeight:panel.config.overlayHeight?0:panel.config.scale})
        }
        Tap {
            x:68
            objectName:"reset-"+actions.fields[0]
            compact:true; glyph:"rotate-ccw"; kind:"quiet"
            visible:actions.fields.some(key=>key==="overlayHeight" ? panel.config[key]!==100 :
                JSON.stringify(panel.config[key])!==JSON.stringify(panel.initial[key]))
            tip:"Reset "+actions.title.toLowerCase()
            onClicked:{
                if (linkAction.visible)
                    linkAction.forceActiveFocus()
                else actions.fallbackFocus.forceActiveFocus()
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
        Type { text:Math.round(slider.value)+adjustment.unit; Layout.preferredWidth:42; horizontalAlignment:Text.AlignRight }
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
                        property bool controls:false
                        property real fade:preview.controls ? 1 : 0
                        readonly property bool canHover:visible && panel.opened && panel.host.active &&
                            panel.previewConfig.hoverControls && !timerDialog.visible && !linkDialog.visible
                        readonly property bool overBody:preview.canHover && hover.hovered
                        function clearHover() {
                            hoverDelay.stop()
                            preview.controls=false
                        }
                        onCanHoverChanged:if (!canHover) clearHover()
                        onOverBodyChanged:{
                            if (!preview.canHover || preview.overBody===preview.controls) hoverDelay.stop()
                            else hoverDelay.restart()
                        }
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
                        Timer {
                            id:hoverDelay
                            interval:preview.overBody ? (panel.previewInfo.controlDwell || 170) : (panel.previewInfo.controlLeave || 100)
                            onTriggered:{
                                preview.controls=preview.overBody
                            }
                        }
                        Behavior on fade {
                            enabled:preview.canHover && !panel.reduced
                            NumberAnimation { duration:panel.previewInfo.controlFade || 55 }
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
                    Tap {
                        objectName:"linkStyles"; compact:true; Layout.fillWidth:true
                        kind:panel.base.linkOverlayStyle ? "active" : "normal"
                        glyph:panel.base.linkOverlayStyle ? "unlink" : "link"
                        text:panel.base.linkOverlayStyle ? "Unlink styles" : "Link styles…"
                        onClicked:if (panel.base.linkOverlayStyle) panel.write({linkOverlayStyle:false})
                                  else linkDialog.choose("style")
                    }
                    Tap {
                        objectName:"copyStyles"; compact:true; kind:"quiet"; glyph:"copy"
                        text:"Copy once…"; Layout.fillWidth:true
                        tip:"Copy style and motion once"
                        onClicked:linkDialog.choose("copy")
                    }
                }
                Info {
                    visible:!panel.gallery && !panel.compactView && !panel.choosingStages; Layout.fillWidth:true
                    text:panel.base.linkOverlayStyle ? "Styles are linked. Select either card to change both." :
                        "Select a card to browse styles. Link styles to keep both in sync."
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
                RowLayout {
                    Layout.fillWidth:true
                    Layout.minimumHeight:32
                    Info {
                        Layout.fillWidth:true
                        text:"Linked settings affect both. Link here to keep "+(panel.showRecording?"Recording.":"Loading.")
                    }
                    Tap {
                        objectName:"linkSettings"
                        compact:true; glyph:"link"; text:"Link settings…"
                        onClicked:linkDialog.choose("surface")
                    }
                }
                FocusScroll {
                    id:options
                    Layout.fillHeight:true; Layout.fillWidth:true; Layout.minimumHeight:0
                    clip:true; contentWidth:availableWidth; contentHeight:settingsColumn.implicitHeight+8
                    ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
                    ColumnLayout {
                        id:settingsColumn; spacing:panel.height<750?9:12; x:5; width:options.availableWidth-18
                        OverlaySetting {
                            label:"Position"
                            Choice {
                                implicitWidth:162
                                model:["Top left","Top center","Top right","Middle left","Middle right","Bottom left","Bottom center","Bottom right","Off"]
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
                                model:["Capsule","Rounded","Square","Squircle","Beveled","Asymmetric","Ticket","Audio contour"]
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
                            key:"visualSmoothness"; label:"Smoothness"; visible:panel.showRecording
                            active:!panel.config.recordingLoop && !!panel.config.meter
                        }
                        Adjustment {
                            key:"overlaySpeed"; label:"Animation speed"; low:25; high:250
                            help:panel.showRecording && !panel.config.recordingLoop ? "Voice levels stay in real time." : ""
                        }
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
                        AdvancedButton { id:more; visible:panel.advanced }
                        RowLayout {
                            objectName:"customizedOverlay"
                            visible:!panel.advanced && extra.hasRows
                            Layout.fillWidth:true
                            Type { text:"Advanced"; size:12; strong:true; color:Theme.muted }
                            Rectangle { Layout.fillWidth:true; implicitHeight:1; color:Theme.line }
                        }
                        ColumnLayout {
                            id:extra; spacing:12; Layout.fillWidth:true
                            // A hidden layout can report zero height until the next
                            // polish pass. Keep child visibility independent of it.
                            readonly property bool hasRows: {
                                for (const row of children)
                                    if (row.visible) return true
                                return false
                            }
                            OverlaySetting {
                                visible:panel.advancedRow("statusWords") || panel.advancedRow("statusStages")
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
                                id:backgroundColor; host:panel; key:"overlayBackground"; label:"Background"
                                visible:panel.advancedRow(key)
                                leadingActions:Actions { fields:["overlayBackground"]; title:"Background" }
                            }
                            Adjustment { key:"overlayOpacity"; label:"Background opacity"; visible:panel.advancedRow(key) }
                            OverlayColor {
                                id:foregroundColor; host:panel; key:"overlayForeground"; label:"Status text"
                                visible:panel.advancedRow(key)
                                leadingActions:Actions { fields:["overlayForeground"]; title:"Status text" }
                            }
                            OverlayColor {
                                id:borderColor; host:panel; key:"overlayBorder"; label:"Border color"
                                visible:panel.advancedRow(key)
                                leadingActions:Actions { fields:["overlayBorder"]; title:"Border color" }
                            }
                            Adjustment { key:"borderWidth"; label:"Border width"; high:4; step:1; unit:" px"; visible:panel.advancedRow(key) }
                            Adjustment { key:"borderOpacity"; label:"Border opacity"; visible:panel.advancedRow(key) }
                            SwitchSetting { key:"overlayShadow"; label:"Shadow"; visible:panel.advancedRow(key) }
                            Adjustment { key:"visualSensitivity"; label:"Visual sensitivity"; low:50; high:250; visible:panel.advancedRow(key) }
                            SwitchSetting {
                                key:panel.showRecording?"meter":"loadingMeter"; label:panel.showRecording?"Audio activity":"Loading animation"
                                visible:panel.advancedRow(key)
                            }
                            SwitchSetting { key:"hoverControls"; label:"Show controls on hover"; visible:panel.advancedRow(key) }
                            SwitchSetting {
                                key:"preview"; label:"Show dictated words"; visible:panel.advancedRow(key)
                                help:"Scroll over the text to review live words when available."
                            }
                            OverlaySetting {
                                visible:panel.advancedRow("reduceMotion") || panel.advancedRow("followSystemMotion")
                                label:"Motion"
                                help:"Reduced motion keeps audio levels active and stops decorative movement."
                                Choice { implicitWidth:156; model:["Always animate","Follow system","Reduced"]
                                    currentIndex:panel.config.followSystemMotion?1:panel.config.reduceMotion?2:0
                                    onActivated:i=>panel.save({followSystemMotion:i===1,reduceMotion:i===2}) }
                                leadingActions:Actions { fields:["followSystemMotion","reduceMotion"]; title:"Motion" }
                            }
                        }
                        AdvancedButton { visible:!panel.advanced; text:extra.hasRows ? "Show all advanced settings" : "Advanced" }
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
