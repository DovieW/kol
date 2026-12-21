import QtQuick
import QtQuick.Controls
import QtTest
import "../window"

Item {
    id: fixture
    width: 640
    height: 700
    property var config: ({provider:"openai",model:"test",vocabulary:[],keepText:true,keepAudio:true})
    property var models: [{provider:"openai",id:"test",prompt:true,label:"Test"}]
    property var status: ({})
    property var writes: []
    property var bridge: QtObject {
        signal waveformReady(string url, var data)
    }
    signal profileSaved()
    function save(patch,done,fail) { writes.push({patch,done,fail}) }
    function respond() {
        const write=writes.shift()
        config=Object.assign({},config,write.patch)
        write.done()
    }
    function call(action,params,done) { writes.push({action,params,done}) }
    function flash(message) {}
    Player { id:player; host:fixture; width:600; seconds:80; audio:"" }
    Words { id:words; host:fixture; width:600; y:80 }
    ImportPanel { id:importer; host:fixture; width:600; visible:false }
    FocusScroll {
        id:viewport
        y:520
        width:500
        height:150
        contentWidth:500
        contentHeight:630
        clip:true
        Item {
            width:500
            height:630
            Setting {
                width:490
                label:"Meetings and shared"
                help:"Show transcripts."
                Toggle { id:feature; checked:true }
            }
            Tap { id:target; y:560; text:"Exact replacements" }
        }
    }

    TestCase {
        name:"LibraryControls"
        when:windowShown
        function find(item,match) {
            if (match(item)) return item
            for (const child of item.children) {
                const result=find(child,match)
                if (result) return result
            }
            return null
        }
        function test_spellingDuringSave() {
            const field=find(words,item=>item instanceof Field && item.placeholderText==="Name or term")
            verify(field)
            field.text="Ada"
            words.add()
            field.text="Grace"
            words.add()
            fixture.respond()
            compare(field.text,"Grace")
            field.text="Mary"
            fixture.respond()
            compare(fixture.config.vocabulary.map(v=>v.word),["Ada","Grace"])
            compare(field.text,"Mary")
        }
        function test_importRespectsRetention() {
            importer.picks=Object.assign({},importer.picks,{history:true,audio:true})
            importer.run(false)
            const first=fixture.writes.shift()
            verify(first.params.options.history && first.params.options.audio)
            fixture.config=Object.assign({},fixture.config,{keepText:false,keepAudio:false})
            first.done({token:"stale"})
            compare(importer.result,null)
            importer.run(false)
            const second=fixture.writes.shift()
            verify(second.params.options.settings && !second.params.options.history && !second.params.options.audio)
            second.done({token:"current"})
            compare(importer.result.token,"current")
        }
        function test_keyboardSeek() {
            const slider=find(player,item=>item instanceof Slider)
            verify(slider)
            slider.forceActiveFocus(Qt.TabFocusReason)
            compare(slider.Accessible.name,"Recording position")
            keyClick(Qt.Key_Right)
            compare(player.seekFraction,5/80)
            keyClick(Qt.Key_End)
            compare(player.seekFraction,1)
            keyClick(Qt.Key_Left)
            compare(player.seekFraction,75/80)
            keyClick(Qt.Key_Home)
            compare(player.seekFraction,0)
        }
        function test_switchFocusAndScroll() {
            compare(feature.Accessible.name,"Meetings and shared")
            compare(feature.Accessible.description,"Show transcripts.")
            feature.forceActiveFocus(Qt.TabFocusReason)
            tryVerify(()=>feature.visualFocus)
            keyClick(Qt.Key_Space)
            verify(!feature.checked)
            keyClick(Qt.Key_Tab)
            tryVerify(()=>target.activeFocus)
            tryVerify(()=>target.mapToItem(viewport,0,target.height).y<=viewport.height)
            feature.forceActiveFocus(Qt.BacktabFocusReason)
            tryVerify(()=>feature.mapToItem(viewport,0,0).y>=0)
        }
    }
}
