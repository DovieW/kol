import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 960
    height: 700
    property bool active: false
    property var bridge: ({})
    property var status: ({})
    property var overlayInitial: ({statusStages:["Transcribing","Inserting"],loadingOverrides:{},
        overlaySpeed:100,scale:100,overlayHeight:0,loadingSpinner:false,loadingTimer:false})
    property var profileData: ({loadingKeys:["overlayBackground","overlayBorder","overlaySpeed","scale","overlayHeight","overlay","preview",
        "pillShape","overlayOpacity","overlayShadow","overlayForeground","reduceMotion","followSystemMotion",
        "statusWords","statusStages","borderWidth","borderOpacity","visualSensitivity","hoverControls","visualSmoothness"]})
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
            fixture.bridge={}
            panel.close()
            tryCompare(panel,"visible",false)
        }
        function test_liveScaleChange() {
            const frame=findChild(panel,"overlayFrame")
            for (const scale of [1.5,1.25,1.5]) {
                fixture.bridge={windowScale:scale}
                tryCompare(frame,"ratio",scale)
                verify(frame.framePath.endsWith("/"+scale+"/"+frame.fit))
                compare(Math.round(frame.width*scale),Math.round(frame.sourceSize.width*scale))
            }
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
            verify(frame.controls)
            compare(frame.fade,1)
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
            verify(!panel.choosingStages)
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
            verify(!panel.choosingStages)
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
        function openLinks() {
            const dialog=findChild(panel,"overlayLinkDialog")
            const button=find(panel.contentItem,o=>o.objectName==="linkSettings")
            verify(button.visible && button.enabled)
            mouseClick(button)
            tryCompare(dialog,"opened",true)
            tryVerify(()=>!!linkItem("link-overlay"))
            waitForPolish(dialog.contentItem)
            return dialog
        }
        function linkItem(name) {
            return find(findChild(panel,"overlayLinkDialog").contentItem,o=>o.objectName===name)
        }
        function clickLink(name) {
            const button=linkItem(name)
            verify(button && button.enabled && button.visible,name)
            button.forceActiveFocus()
            linkItem("linkList").revealFocus()
            wait(20)
            mouseClick(button)
        }
        function applyLinks() {
            clickLink("applyLinks")
            tryCompare(findChild(panel,"overlayLinkDialog"),"visible",false)
        }
        function toggleLinks(keys) {
            openLinks()
            for (const key of keys) clickLink("link-"+key)
            applyLinks()
        }
        function test_defaultLinksAndCancel() {
            const dialog=openLinks()
            compare(dialog.count,22)
            for (const key of ["recordingColor","style","recordingLoop"])
                verify(!linkItem("link-"+key).checked)
            for (const key of ["meter","timer","recordingDot","scale","overlayHeight","pillShape","overlay","visualSmoothness"])
                verify(linkItem("link-"+key).checked)
            verify(!linkItem("link-timerDelaySeconds").enabled)
            verify(!linkItem("applyLinks").enabled)
            clickLink("linkNone")
            compare(dialog.count,0)
            compare(dialog.unlinking,22)
            clickLink("group-0")
            compare(dialog.count,4)
            compare(dialog.unlinking,18)
            clickLink("linkAll")
            compare(dialog.linking,3)
            compare(dialog.unlinking,0)
            keyClick(Qt.Key_Escape)
            tryCompare(dialog,"visible",false)
            compare(panel.linkedCount,22)
            compare(panel.changes,{})
        }
        function test_layoutOnlyFromLoadingThenUnlinkShape() {
            fixture.config={overlay:"top",pillShape:"capsule",scale:95,overlayHeight:90,
                style:"wave",loadingStyle:"peaks",recordingColor:"#123456",loadingColor:"#feeffe",
                loadingOverrides:{overlay:"right",pillShape:"square",scale:165,overlayHeight:125,
                                  overlaySpeed:145,visualSensitivity:75,overlayBackground:"#332211"}}
            const dialog=openLinks()
            clickLink("keepLoading")
            clickLink("group-0")
            compare(dialog.linking,4)
            compare(panel.base.pillShape,"capsule")
            applyLinks()
            compare(panel.base.overlay,"right")
            compare(panel.base.pillShape,"square")
            compare(panel.base.scale,165)
            compare(panel.base.overlayHeight,125)
            compare(panel.base.style,"wave")
            compare(panel.base.loadingStyle,"peaks")
            compare(panel.base.recordingColor,"#123456")
            compare(panel.base.loadingColor,"#feeffe")
            const unchanged={overlaySpeed:145,visualSensitivity:75,overlayBackground:"#332211"}
            compare(panel.overrides,unchanged)
            panel.save({overlay:"bottom",pillShape:"rounded",scale:130,overlayHeight:115})
            panel.close()
            tryCompare(panel,"visible",false)
            panel.open()
            tryCompare(panel,"opened",true)
            compare(panel.loading.pillShape,"rounded")
            toggleLinks(["pillShape"])
            compare(panel.loading.pillShape,"rounded")
            panel.selectPhase(false)
            panel.save({pillShape:"ticket",scale:100,overlayHeight:110,overlay:"left"})
            compare(panel.base.pillShape,"rounded")
            compare(panel.base.scale,100)
            compare(panel.base.overlayHeight,110)
            compare(panel.base.overlay,"left")
            compare(panel.overrides,Object.assign({pillShape:"ticket"},unchanged))
        }
        function test_linkAllPairedAndAdvanced() {
            const dialog=openLinks()
            clickLink("linkNone")
            applyLinks()
            panel.selectPhase(false)
            panel.save({loadingTimer:true,loadingSpinner:true,loadingMeter:false,loadingReactive:true,
                loadingStyle:"comets",loadingColor:"#ffeedd",borderOpacity:55,visualSmoothness:15,
                hoverControls:false,followSystemMotion:true,reduceMotion:false,preview:true,
                statusStages:["Receiving"],statusWords:false})
            verify(!panel.base.timer && !panel.base.recordingDot && panel.base.meter && !panel.base.preview)
            toggleLinks(["statusStages","preview","reduceMotion","visualSmoothness"])
            compare(panel.base.statusStages,["Receiving"])
            verify(panel.base.statusWords && !panel.loading.statusWords)
            verify(panel.base.followSystemMotion && panel.base.preview)
            compare(panel.base.visualSmoothness,15)
            compare(panel.base.borderOpacity,20)
            verify(panel.base.hoverControls)
            openLinks()
            clickLink("linkAll")
            compare(dialog.count,25)
            compare(dialog.linking,21)
            applyLinks()
            compare(panel.overrides,{})
            compare(panel.base.borderOpacity,55)
            verify(!panel.base.statusWords && !panel.base.hoverControls)
            verify(panel.base.timer && panel.base.recordingDot && !panel.base.meter)
            verify(!panel.base.recordingLoop && panel.base.loadingReactive)
            compare(panel.base.style,"comets")
            compare(panel.base.recordingColor,"#ffeedd")
            panel.selectPhase(true)
            panel.save({timer:false,recordingDot:false,meter:true,recordingLoop:true})
            verify(!panel.base.loadingTimer && !panel.base.loadingSpinner && panel.base.loadingMeter)
            verify(!panel.base.loadingReactive)
            toggleLinks(["recordingDot","timer","recordingLoop"])
            panel.selectPhase(false)
            panel.save({loadingSpinner:true,loadingTimer:true,loadingReactive:true})
            verify(!panel.base.recordingDot && !panel.base.timer && panel.base.recordingLoop)
        }
        function test_linkFromLoading() {
            const item=name=>find(panel.contentItem,o=>o.objectName===name)
            const x=o=>o.mapToItem(panel.contentItem,0,0).x
            panel.save({style:"peaks",loadingStyle:"comets"})
            panel.selectPhase(false)
            toggleLinks(["overlayBackground","overlayBorder","borderWidth"])
            const field=item("color-overlayBorder")
            waitForPolish(panel.contentItem)
            const left=x(field), w=field.width
            panel.save({overlayBackground:"#123456",overlayBorder:"#abcdef",borderWidth:3})
            const reset=item("reset-overlayBorder")
            tryVerify(()=>reset.visible && x(reset)+reset.width<=left)
            compare(x(field),left)
            compare(field.width,w)
            toggleLinks(["overlayBackground","overlayBorder"])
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
            compare(panel.loading.overlayBorder,"#333333")
            compare(panel.loading.borderWidth,3)
            panel.selectPhase(false)
            panel.save({overlayBackground:"#000000"})
            compare(panel.base.overlayBackground,"#000000")
            toggleLinks(["overlayBorder"])
            reset.clicked()
            compare(panel.base.overlayBorder,"#333333")
            compare(panel.loading.overlayBorder,"")
            compare(panel.base.style,"peaks")
            compare(panel.loading.loadingStyle,"comets")
            compare(x(field),left)
        }
        function test_alignedActionColumns_data() {
            return [{tag:"wide",width:948},{tag:"compact",width:736}]
        }
        function test_alignedActionColumns(data) {
            const original=panel.width
            const item=name=>find(panel.contentItem,o=>o.objectName===name)
            const center=o=>o.mapToItem(panel.contentItem,o.width/2,0).x
            try {
                panel.width=data.width
                for (const tab of ["Recording","Loading"]) {
                    item("tab-"+tab).clicked()
                    for (const modified of [false,true]) {
                        if (modified) panel.save({overlaySpeed:170,scale:125,overlayHeight:115,pillShape:"square",
                                                  overlay:"top",borderWidth:2,overlayShadow:false})
                        // Compare the actual controls. Platform font metrics can change
                        // the pane's position, but never the spacing or the alignment.
                        const speed=item("slider-overlaySpeed")
                        const value=item("value-overlaySpeed")
                        tryCompare(speed,"width",126)
                        tryCompare(value,"width",42)
                        waitForPolish(panel.contentItem)
                        const track=center(speed)
                        const column=center(value)
                        compare(column-track,speed.width/2+6+value.width/2)
                        verify(column+value.width/2<=panel.contentItem.width)
                        const reset=center(item("reset-overlay"))
                        const resize=center(item("resize-scale"))
                        verify(resize+29<reset,[resize,reset].join(", "))
                        for (const key of ["overlay","pillShape","scale","overlaySpeed","overlayBackground",
                                           "overlayBorder","borderWidth","overlayShadow","hoverControls",
                                           tab==="Recording"?"recordingColor":"loadingColor"]) {
                            const restore=item("reset-"+key)
                            if (restore.visible) verify(Math.abs(center(restore)-reset)<=1,key+" reset")
                        }
                        verify(reset+15<track-speed.width/2)
                        const aligned=()=>{
                            for (const key of ["scale","overlayHeight","overlaySpeed","visualSmoothness",
                                               "visualSensitivity","overlayOpacity","borderWidth","borderOpacity"]) {
                                const slider=item("slider-"+key)
                                if (!slider?.visible) continue
                                tryCompare(slider,"width",126,1000,key+" width")
                                tryVerify(()=>center(slider)===track,1000,key+" track")
                                tryVerify(()=>center(item("value-"+key))===column,1000,key+" value")
                            }
                        }
                        aligned()
                        toggleLinks(["overlaySpeed"])
                        waitForPolish(panel.contentItem)
                        aligned()
                        toggleLinks(["overlaySpeed"])
                        if (modified) {
                            item("reset-overlaySpeed").clicked()
                            waitForPolish(panel.contentItem)
                            aligned()
                        }
                    }
                    panel.restore()
                }
            } finally { panel.width=original }
        }
        function test_visibleLinkChoicesPersist() {
            fixture.config={style:"peaks",loadingStyle:"comets",recordingColor:"#123456",loadingColor:"#feeffe",
                overlayBackground:"#333333",overlayBorder:"#999999",borderWidth:1,
                loadingOverrides:{overlayBackground:"#111111",overlayBorder:"#cccccc",borderWidth:3}}
            const item=name=>find(panel.contentItem,o=>o.objectName===name)
            wait(80)
            openLinks()
            clickLink("link-overlayBackground")
            clickLink("link-overlayBorder")
            clickLink("keepLoading")
            applyLinks()
            compare(panel.base.overlayBackground,"#111111")
            compare(panel.base.overlayBorder,"#cccccc")
            compare(panel.overrides,{borderWidth:3})
            compare(panel.base.style,"peaks")
            compare(panel.base.loadingStyle,"comets")
            openLinks()
            clickLink("link-style")
            clickLink("keepLoading")
            applyLinks()
            compare(panel.base.style,"comets")
            verify(panel.base.linkOverlayStyle)
            toggleLinks(["recordingColor"])
            compare(panel.base.loadingColor,"#123456")
            verify(panel.base.linkOverlayColor)
            panel.close()
            tryCompare(panel,"visible",false)
            panel.open()
            tryCompare(panel,"opened",true)
            verify(panel.base.linkOverlayStyle && panel.base.linkOverlayColor)
            for (const name of ["recordingStyle","loadingStyle"]) {
                mouseClick(item(name))
                tryCompare(panel,"gallery",true)
                const style=name==="recordingStyle"?"peaks":"stars"
                const list=find(panel.contentItem,o=>o instanceof ListView && o.visible && o.count===31)
                verify(list)
                tryVerify(()=>list.height>0 && list.contentY>0)
                tryVerify(()=>!!item("style-"+style),1000)
                mouseClick(item("style-"+style))
                tryVerify(()=>panel.base.style===style)
                compare(panel.base.loadingStyle,style)
                mouseClick(find(panel.contentItem,o=>o.text==="Back" && o.visible && o instanceof Tap))
                tryCompare(panel,"gallery",false)
            }
            toggleLinks(["style"])
            verify(!panel.base.linkOverlayStyle)
            compare(panel.base.style,"stars")
            compare(panel.base.loadingStyle,"stars")
            panel.save({loadingStyle:"wave",loadingColor:"#ff3333"})
            compare(panel.base.style,"stars")
            compare(panel.base.recordingColor,"#ff3333")
            toggleLinks(["recordingColor"])
            verify(!panel.base.linkOverlayColor)
            compare(panel.base.loadingColor,"#ff3333")
            compare(panel.overrides,{borderWidth:3})
        }
        function test_phaseOverridesAndSliderReset() {
            const reset=find(panel.contentItem,o=>o.objectName==="reset-overlaySpeed")
            verify(!reset.visible)
            panel.save({overlaySpeed:125,scale:140})
            panel.selectPhase(false)
            compare(panel.config.overlaySpeed,125)
            verify(reset.visible)
            toggleLinks(["overlaySpeed","overlayHeight"])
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
            toggleLinks(["overlaySpeed"])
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
        function test_loadingDefaults() {
            const before=fixture.overlayInitial
            try {
                fixture.overlayInitial=Object.assign({},before,{overlayBorder:"#48bc78",overlaySpeed:155,
                    loadingOverrides:{overlayBorder:"#ff785f",overlaySpeed:250}})
                panel.restore()
                panel.selectPhase(false)
                panel.save({overlayBorder:"#ffffff",overlaySpeed:500})
                panel.resetKeys(["overlayBorder","overlaySpeed"])
                compare(panel.config.overlayBorder,"#ff785f")
                compare(panel.config.overlaySpeed,250)
                compare(panel.base.overlayBorder,"#48bc78")
                compare(panel.base.overlaySpeed,155)
            } finally { fixture.overlayInitial=before }
        }
        function test_groupHeadings() {
            for (const phase of [true,false]) {
                panel.selectPhase(phase)
                waitForPolish(panel.contentItem)
                let last=-1
                for (const title of ["Layout","Animation","Background & border","Indicators & controls"]) {
                    const heading=findChild(panel,"group-"+title)
                    verify(heading.visible && heading.y>last)
                    last=heading.y
                }
                compare(findChild(panel,"slider-overlaySpeed").to,500)
            }
            const row=find(panel.contentItem,o=>o.objectName==="Border width")
            verify(row.visible)
            panel.save({borderWidth:3})
            find(row,o=>o.objectName==="reset-borderWidth").clicked()
            verify(row.visible)
        }
        function test_realRecordingClosesDesktopPreview() {
            panel.example(true)
            fixture.status={busy:true,recording:true}
            compare(fixture.examples,[true,false])
            verify(!panel.external)
        }
    }
}
