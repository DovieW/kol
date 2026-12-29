import QtQuick
import QtTest
import "../window"

Item {
    id:fixture
    width:760; height:540
    property var bridge: fixture
    property var status: ({})
    property bool inMeeting:false
    property var config:({microphones:[{id:"old",name:"Office",enabled:true},{id:"hidden",name:"",enabled:false},{id:"a",name:"Desk",enabled:true}]})
    property var enabledMics:[{id:"a",name:"USB"},{id:"b",name:"Laptop"}]
    property var patch:null
    property string playingMic:""
    property var ids:[]
    function micName(d) { return d.name }
    function endMicSetup() { playingMic=""; ids=[] }
    function listenMic(id) { playingMic=playingMic===id ? "" : id }
    function compareMics(keys) { ids=keys; return "" }
    function micProgress() { return {elapsed:100,durationMs:3750,done:false,rows:[]} }
    function save(changes,done) { patch=changes; done() }
    function flash(msg) {}
    MicFinder { id:finder; host:fixture }
    TestCase {
        name:"MicFinder"
        when:windowShown
        function init() {
            fixture.patch=null
            finder.openForTest()
            tryCompare(finder,"opened",true)
            finder.update({done:false,elapsed:1875,durationMs:3750,rows:[{id:"a",level:.5},{id:"b",level:.1}]})
            compare(finder.progress,0.5)
            compare(fixture.ids,["a","b"])
        }
        function cleanup() {
            finder.close()
            tryCompare(finder,"visible",false)
        }
        function test_closeDuringTest() {
            const closeButton=findChild(finder.contentItem,"closeFinder")
            compare(closeButton.glyph,"close")
            compare(closeButton.text,"")
            mouseClick(closeButton)
            tryCompare(finder,"visible",false)
            compare(fixture.ids,[])
            compare(finder.results,[])
        }
        function test_firstLaunchWaitsForClick() {
            finder.close()
            tryCompare(finder,"visible",false)
            fixture.ids=[]
            finder.open()
            tryCompare(finder,"opened",true)
            compare(fixture.ids,[])
            finder.start()
            compare(fixture.ids,["a","b"])
        }
        function test_rank() {
            finder.update({done:true,elapsed:3750,rows:[
                {id:"a",playable:true,clear:true,score:10,detail:"Noise"},
                {id:"b",playable:true,clear:true,score:33,detail:"Clear"}]})
            compare(finder.recommended,"b")
            compare(finder.selected,"b")
            verify(!fixture.patch)
            finder.apply()
            compare(fixture.patch.device,"b")
            compare(fixture.patch.microphones.map(m=>m.id),["b","old","hidden","a"])
            verify(!fixture.patch.microphones[2].enabled)
            compare(fixture.patch.microphones[3].name,"Desk")
        }
        function test_controls() {
            finder.update({done:true,elapsed:3750,rows:[
                {id:"a",playable:true,clear:true,score:10,detail:"Clear"},
                {id:"b",playable:true,clear:true,score:33,detail:"Clear"}]})
            waitForPolish(finder.contentItem)
            const a=findChild(finder.contentItem,"listen-a")
            const b=findChild(finder.contentItem,"listen-b")
            const pick=findChild(finder.contentItem,"pick-a")
            verify(a && b && pick)
            mouseClick(a)
            compare(a.text,"Pause")
            compare(a.glyph,"pause")
            mouseClick(b)
            compare(a.text,"Listen")
            compare(b.text,"Pause")
            mouseClick(b)
            compare(b.text,"Listen")
            mouseClick(a)
            fixture.playingMic=""
            compare(a.text,"Listen")
            compare(finder.selected,"b")
            tryVerify(()=>pick.visible && pick.enabled && pick.width>=18 && pick.height>0)
            waitForRendering(pick)
            mouseClick(pick,9,pick.height/2)
            tryCompare(finder,"selected","a")
            verify(pick.checked)
            verify(!findChild(finder.contentItem,"pick-b").checked)
            finder.apply()
            compare(fixture.patch.device,"a")
            compare(fixture.patch.microphones.map(m=>m.id),["a","old","hidden"])
            compare(fixture.patch.microphones[0].name,"Desk")
        }
        function test_unclear() {
            finder.update({done:true,elapsed:3750,rows:[{id:"a",clear:false,score:4,playable:true,detail:"Noise"}]})
            compare(finder.selected,"")
            compare(finder.results[1].detail,"Unavailable")
            finder.apply()
            verify(!fixture.patch)
        }
        function test_disconnect() {
            const before=fixture.enabledMics
            fixture.enabledMics=before.slice(1)
            verify(finder.warning.length>0)
            verify(!finder.review)
            fixture.enabledMics=before
        }
    }
}
