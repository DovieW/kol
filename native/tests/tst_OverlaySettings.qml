import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 960
    height: 700
    property bool active: false
    property var status: ({})
    property var overlayInitial: ({statusStages:["Transcribing","Inserting"]})
    property var config: ({})
    property var examples: []
    function save(patch, done) {
        config=Object.assign({},config,patch)
        done()
    }
    function call(command, args) {
        if (command==="overlay.example") examples.push(args.open)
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
            panel.close()
            tryCompare(panel,"visible",false)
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
        function test_realRecordingClosesDesktopPreview() {
            panel.example(true)
            fixture.status={busy:true,recording:true}
            compare(fixture.examples,[true,false])
            verify(!panel.external)
        }
    }
}
