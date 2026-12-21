import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 680
    height: 650
    property var config: ({onboarded:true, device:"usb", micFallback:true, microphones:[]})
    property var devices: [{id:"usb",name:"USB",default:false}, {id:"system",name:"Built-in",default:true}]
    property var formatReport: ({})
    property var selectedMic: devices[0]
    property var status: ({})
    property var levels: ({})
    property string micLabel: "USB"
    property int micIndex: 0
    property var micOptions: ["Automatic","USB","Built-in"]
    property var writes: []
    function save(patch,done) {
        writes.push(()=>{
            config=Object.assign({},config,patch)
            done()
        })
    }
    AudioSetup { id:panel; host:fixture; width:fixture.width }
    TestCase {
        name: "MicrophoneSettings"
        when: windowShown
        function find(item,match) {
            if (match(item)) return item
            for (const child of item.children) {
                const result=find(child,match)
                if (result) return result
            }
            return null
        }
        function test_comparison() {
            fixture.formatReport={device:"usb",rate:48000,direct:[680,115,130],native:[55,40,190]}
            verify(panel.summary().includes("130 ms"))
            verify(panel.summary().includes("48 kHz"))
            verify(panel.summary().includes("75 ms faster"))
            fixture.selectedMic=fixture.devices[1]
            compare(panel.summary(),"")
            fixture.selectedMic=fixture.devices[0]
            fixture.formatReport={device:"usb",message:"Comparison stopped."}
            compare(panel.summary(),"Comparison stopped.")
        }
        function test_editAndReorder() {
            const expand=find(panel,item=>item.text==="Names & priority")
            verify(expand)
            mouseClick(expand)
            const name=find(panel,item=>item.placeholderText==="USB")
            verify(name)
            // A nickname must not change Automatic away from the system default.
            compare(panel.mics[0].id,"system")
            name.forceActiveFocus()
            keyClick(Qt.Key_D)
            keyClick(Qt.Key_J)
            compare(name.text,"dj")
            // Unrelated updates don't reset an active edit.
            fixture.config=Object.assign({},fixture.config,{theme:"dark"})
            compare(name.text,"dj")
            const up=find(panel,item=>item.tip==="Move up" && item.enabled)
            verify(up)
            // Exercise platforms where clicking a button keeps the field focused.
            up.focusPolicy = Qt.NoFocus
            waitForRendering(up)
            mouseClick(up)
            compare(fixture.writes.length,2)
            compare(panel.mics[0], {name:"dj",id:"usb",enabled:true})
            fixture.writes.shift()()
            compare(panel.mics[0].id,"usb")
            fixture.writes.shift()()
            compare(fixture.config.microphones[0], {name:"dj",id:"usb",enabled:true})
            panel.change(0,{enabled:false})
            fixture.writes.shift()()
            compare(fixture.config.device,"")
            verify(!fixture.config.microphones[0].enabled)
            compare(panel.saving,null)
        }
    }
}
