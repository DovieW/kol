import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 960
    height: 700
    property bool active: false
    property var status: ({})
    property var overlayInitial: ({statusStages:["Transcribing","Inserting"],loadingOverrides:{},
        overlaySpeed:100,scale:100,overlayHeight:0,loadingSpinner:false,loadingTimer:false})
    property var profileData: ({loadingKeys:["overlayBackground","overlayBorder","overlaySpeed","scale","overlayHeight","overlay","preview",
        "statusWords","statusStages","borderWidth","borderOpacity","visualSensitivity","hoverControls"]})
    property var config: ({})
    property var examples: []
    function save(patch, done) {
        config=Object.assign({},config,patch)
        done()
    }
    function call(command, args, done) {
        if (command==="overlay.example") examples.push(args.open)
        if (command==="overlay.levels") done([0,10,86,0])
    }
    IndicatorComparison { id: panel; host: fixture }
    TestCase {
        name: "OverlaySettings"
        when: windowShown
        function init() {
            fixture.status={}
            fixture.examples=[]
            fixture.config={statusWords:true,statusStages:["Recording"],style:"studio",loadingStyle:"fireflies"}
            panel.open()
            tryCompare(panel,"opened",true)
        }
        function cleanup() {
            fixture.active=false
            panel.close()
            tryCompare(panel,"visible",false)
        }
        function test_previewHover_data() {
            return [{tag:"animated",reduced:false},{tag:"reduced motion",reduced:true}]
        }
        function test_previewHover(data) {
            fixture.config=Object.assign({},fixture.config,{style:"peaks",reduceMotion:data.reduced})
            const frame=findChild(panel,"overlayFrame")
            mouseMove(fixture,4,4)
            fixture.active=true
            verify(frame.visible && !frame.overBody && !frame.controls)
            compare(frame.fade,0)
            verify(frame.framePath.includes("/normal/1/"))
            mouseMove(frame,frame.width/2,frame.height/2)
            tryCompare(frame,"overBody",true)
            mouseMove(fixture,4,4)
            wait(240)
            compare(frame.fade,0)
            mouseMove(frame,frame.width/2,frame.height/2)
            tryCompare(frame,"fade",1)
            verify(frame.controls)
            verify(frame.framePath.includes("/controls/1/"))
            mouseMove(fixture,4,4)
            tryCompare(frame,"fade",0)
            verify(!frame.controls)
            verify(frame.framePath.includes("/normal/1/"))
            mouseMove(frame,frame.width/2,frame.height/2)
            tryCompare(frame,"fade",1)
            fixture.active=false
            tryCompare(frame,"fade",0)
            mouseMove(fixture,4,4)
            fixture.active=true
            panel.selectPhase(false)
            wait(240)
            compare(frame.fade,0)
            mouseMove(frame,frame.width/2,frame.height/2)
            tryCompare(frame,"fade",1)
            panel.close()
            tryCompare(panel,"visible",false)
            mouseMove(fixture,4,4)
            panel.open()
            tryCompare(panel,"opened",true)
            compare(frame.fade,0)
            verify(!frame.controls)
            verify(frame.framePath.includes("/normal/1/"))
        }
        function find(item,match) {
            if(match(item)) return item
            for (const child of item.children) {
                const result=find(child,match)
                if(result) return result
            }
            return null
        }
        function test_chooseAndRestoreStatuses() {
            verify(!panel.advanced && !panel.choosingStages)
            panel.advanced=true
            const row=find(panel.contentItem,o=>o.objectName==="Show status words")
            const master=find(row,o=>o instanceof Toggle)
            const gear=find(row,o=>o instanceof Tap && o.glyph==="settings")
            gear.clicked()
            verify(panel.choosingStages)
            const recording=find(panel.contentItem,o=>o instanceof Setting && o.label==="Recording")
            const toggle=find(recording,o=>o instanceof Toggle)
            verify(toggle.checked)
            toggle.toggle()
            toggle.clicked()
            compare(panel.config.statusStages.length,0)
            verify(!panel.config.statusWords)
            keyClick(Qt.Key_Escape)
            tryCompare(panel,"choosingStages",false)
            verify(panel.opened)
            master.toggle()
            master.clicked()
            verify(panel.config.statusWords)
            compare(panel.config.statusStages,fixture.overlayInitial.statusStages)
            compare(panel.stage,"Transcribing")
            panel.close()
            compare(fixture.config.statusStages,fixture.overlayInitial.statusStages)
            panel.open()
            verify(!panel.advanced && !panel.choosingStages)
        }
        function test_preserveCustomLabels() {
            panel.toggleStatus(false)
            panel.toggleStatus(true)
            compare(panel.stage,"Recording")
            compare(panel.config.statusStages,["Recording"])
        }
        function test_timerDelay() {
            const gear=find(panel.contentItem,o=>o.objectName==="timerDelayButton")
            gear.clicked()
            const dialog=findChild(panel,"timerDelayDialog")
            tryCompare(dialog,"opened",true)
            const field=find(dialog.contentItem,o=>o.objectName==="delaySeconds")
            compare(field.text,"15")
            const save=find(dialog.contentItem,o=>o instanceof Tap && o.text==="Save")
            field.text="3601"
            verify(!save.enabled)
            field.text="0"
            save.clicked()
            compare(panel.config.timerDelaySeconds,0)
            panel.selectPhase(false)
            verify(!gear.visible)
        }
        function test_compactFooter() {
            fixture.config=Object.assign({},fixture.config,{preview:true})
            const done=find(panel.contentItem,o=>o instanceof Tap && o.text==="Done")
            function fits() {
                // An offscreen window may not schedule a frame after a resize.
                panel.contentItem.ensurePolished()
                done.parent.ensurePolished()
                const corner=done.mapToItem(panel.contentItem,done.width,done.height)
                return corner.x<=panel.availableWidth+1 && corner.y<=panel.availableHeight+1
            }
            const oldSize=[panel.width,panel.height]
            panel.width=736
            panel.height=516
            try {
                tryVerify(fits,500)
                panel.choosingStages=true
                tryVerify(fits,500)
                panel.editStyle(true)
                tryVerify(fits,500)
            } finally {
                panel.width=oldSize[0]
                panel.height=oldSize[1]
            }
        }
        function test_matchCopiesMotion() {
            panel.match(true)
            compare(panel.config.style,"fireflies")
            verify(panel.config.recordingLoop)
            panel.save({style:"scope",recordingLoop:false})
            panel.match(false)
            compare(panel.config.loadingStyle,"scope")
            verify(panel.config.loadingReactive)
        }
        function test_sampleInGallery() {
            panel.editStyle(false)
            const button=find(panel.contentItem,o=>o.objectName==="lastRecording")
            verify(button.visible)
            button.clicked()
            compare(panel.localLevels,[0,10,86,0])
            verify(panel.gallery && panel.showRecording)
            panel.sample(3)
            compare(panel.localLevels,[])
            compare(panel.environment,3)
        }
        function test_defaultSmoothness() {
            compare(panel.initial.visualSmoothness,35)
            panel.save({visualSmoothness:50})
            const reset=find(panel.contentItem,o=>o.objectName==="reset-visualSmoothness")
            tryCompare(reset,"visible",true)
            reset.clicked()
            tryVerify(()=>panel.config.visualSmoothness===35)
        }
        function test_sliderAlignment() {
            const item=name=>find(panel.contentItem,o=>o.objectName===name)
            const x=o=>o.mapToItem(panel.contentItem,0,0).x
            const speed=item("slider-overlaySpeed")
            const reset=item("reset-overlaySpeed")
            const scale=item("slider-scale")
            waitForPolish(panel.contentItem)
            const start=x(speed)
            verify(start>0)
            compare(x(scale),start)
            panel.save({overlaySpeed:150,scale:135,overlayHeight:115})
            panel.advanced=true
            tryVerify(()=>reset.visible && x(reset)+reset.width<=x(speed))
            for (const key of ["scale","overlayHeight","visualSmoothness","overlaySpeed",
                               "overlayOpacity","borderWidth","borderOpacity","visualSensitivity"]) {
                const slider=item("slider-"+key)
                tryCompare(slider,"visible",true)
                tryVerify(()=>Math.abs(x(slider)-start)<1,1000,key)
            }
            reset.clicked()
            tryCompare(reset,"visible",false)
            compare(x(speed),start)
        }
        function test_linkFromLoading() {
            const item=name=>find(panel.contentItem,o=>o.objectName===name)
            const x=o=>o.mapToItem(panel.contentItem,0,0).x
            panel.save({style:"peaks",loadingStyle:"comets"})
            panel.selectPhase(false)
            panel.advanced=true
            for (const key of ["overlayBackground","overlayBorder","borderWidth"]) panel.toggleLink([key])
            const field=item("color-overlayBorder")
            waitForPolish(panel.contentItem)
            const left=x(field), w=field.width
            panel.save({overlayBackground:"#123456",overlayBorder:"#abcdef",borderWidth:3})
            const reset=item("reset-overlayBorder")
            tryVerify(()=>reset.visible && x(reset)+reset.width<=left)
            compare(x(field),left)
            compare(field.width,w)
            panel.toggleLink(["overlayBackground"])
            panel.toggleLink(["overlayBorder"])
            panel.selectPhase(true)
            compare(panel.config.overlayBackground,"#123456")
            compare(panel.config.overlayBorder,"#abcdef")
            panel.save({overlayBorder:"#333333"})
            compare(panel.loading.overlayBorder,"#333333")
            compare(panel.loading.borderWidth,3)
            compare(panel.base.borderWidth,1)
            panel.flush()
            compare(fixture.config.loadingOverrides,{borderWidth:3})
            panel.close()
            tryCompare(panel,"visible",false)
            panel.open()
            tryCompare(panel,"opened",true)
            panel.advanced=true
            compare(panel.loading.overlayBorder,"#333333")
            compare(panel.loading.borderWidth,3)
            panel.selectPhase(false)
            panel.save({overlayBackground:"#000000"})
            compare(panel.base.overlayBackground,"#000000")
            panel.toggleLink(["overlayBorder"])
            reset.clicked()
            compare(panel.base.overlayBorder,"#333333")
            compare(panel.loading.overlayBorder,"")
            compare(panel.base.style,"peaks")
            compare(panel.loading.loadingStyle,"comets")
            compare(x(field),left)
        }
        function test_phaseOverridesAndSliderReset() {
            const reset=find(panel.contentItem,o=>o.objectName==="reset-overlaySpeed")
            verify(!reset.visible)
            panel.save({overlaySpeed:125,scale:140})
            panel.selectPhase(false)
            compare(panel.config.overlaySpeed,125)
            verify(reset.visible)
            panel.toggleLink(["overlaySpeed"])
            panel.toggleLink(["overlayHeight"])
            panel.save({overlaySpeed:170,overlayHeight:90,loadingSpinner:true})
            verify(reset.visible)
            compare(panel.config.scale,140)
            panel.selectPhase(true)
            compare(panel.config.overlayHeight,0)
            compare(panel.config.overlaySpeed,125)
            panel.save({overlaySpeed:80})
            panel.selectPhase(false)
            compare(panel.config.overlaySpeed,170)
            reset.clicked()
            compare(panel.config.overlaySpeed,100)
            panel.toggleLink(["overlaySpeed"])
            compare(panel.base.overlaySpeed,100)
            panel.flush()
            compare(fixture.config.loadingOverrides,{overlayHeight:90})
            verify(fixture.config.loadingSpinner)
            panel.restore()
            panel.flush()
            compare(fixture.config.loadingOverrides,{})
            compare(fixture.config.overlaySpeed,100)
            verify(!fixture.config.loadingSpinner)
        }
        function test_customizedRowsOutsideAdvanced() {
            fixture.config=Object.assign({},fixture.overlayInitial)
            const row=find(panel.contentItem,o=>o.objectName==="Border width")
            const heading=find(panel.contentItem,o=>o.objectName==="customizedOverlay")
            verify(!row.visible)
            verify(!heading.visible)
            panel.advanced=true
            verify(row.visible)
            verify(!heading.visible)
            panel.save({borderWidth:3})
            panel.advanced=false
            verify(row.visible)
            verify(heading.visible)
            find(row,o=>o.objectName==="reset-borderWidth").clicked()
            verify(row.visible)
            verify(heading.visible)
            panel.close()
            panel.open()
            tryCompare(panel,"opened",true)
            verify(!row.visible)
            verify(!heading.visible)
        }
        function test_realRecordingClosesDesktopPreview() {
            panel.example(true)
            fixture.status={busy:true,recording:true}
            compare(fixture.examples,[true,false])
            verify(!panel.external)
        }
    }
}
