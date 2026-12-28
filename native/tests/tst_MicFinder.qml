import QtQuick
import QtTest
import "../window"

Item {
    id:fixture
    width:760; height:540
    property var bridge: fixture
    property var status: ({})
    property bool inMeeting:false
    property var config:({microphones:[{id:"old",name:"Office",enabled:true},{id:"hidden",name:"",enabled:false}]})
    property var enabledMics:[{id:"a",name:"USB"},{id:"b",name:"Laptop"}]
    property var patch:null
    property string played:""
    property var ids:[]
    function micName(d) { return d.name }
    function endMicSetup() { played="" }
    function listenMic(id) { played=id }
    function compareMics(keys) { ids=keys; return "" }
    function micProgress() { return {elapsed:100,done:false,rows:[]} }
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
            finder.update({done:false,elapsed:1800,rows:[{id:"a",level:.5},{id:"b",level:.1}]})
            compare(fixture.ids,["a","b"])
        }
        function cleanup() {
            finder.close()
            tryCompare(finder,"visible",false)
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
            finder.update({done:true,elapsed:7500,rows:[
                {id:"a",playable:true,clear:true,score:10,detail:"Noise"},
                {id:"b",playable:true,clear:true,score:33,detail:"Clear"}]})
            compare(finder.recommended,"b")
            compare(finder.selected,"b")
            verify(!fixture.patch)
            finder.edits={a:{name:"Desk",enabled:false}}
            finder.apply()
            compare(fixture.patch.device,"b")
            compare(fixture.patch.microphones.map(m=>m.id),["b","a","old","hidden"])
            verify(!fixture.patch.microphones[1].enabled)
            verify(!fixture.patch.microphones[3].enabled)
        }
        function test_unclear() {
            finder.update({done:true,elapsed:7500,rows:[{id:"a",clear:false,score:4,playable:true,detail:"Noise"}]})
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
