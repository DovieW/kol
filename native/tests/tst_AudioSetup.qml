import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 680
    height: 650
    property var config: ({onboarded:true, device:"usb", micFallback:true, microphones:[]})
    property var devices: [{id:"usb",name:"USB",default:false}, {id:"system",name:"Built-in",default:true}]
    property var offlineMics: []
    property var formatReport: ({})
    property var selectedMic: devices[0]
    property var status: ({})
    property var levels: ({})
    property string micLabel: "USB"
    property int micIndex: 0
    property var enabledMics: devices
    property var micOptions: ["Automatic"].concat(enabledMics.map(d=>d.name))
    property var micCounts: []
    property var writes: []
    property var request: ({})
    function call(action,args) { request={action,args} }
    function save(patch,done) {
        writes.push(()=>{
            config=Object.assign({},config,patch)
            if (done) done()
        })
    }
    AudioSetup { id:panel; host:fixture; width:fixture.width }
    Component {
        id:meetingForm
        MeetingSetup {
            host: QtObject {
                property var config: ({device:"usb",provider:"openai",model:"test"})
                property var devices: fixture.devices
                property var enabledMics: fixture.enabledMics
                property var micOptions: fixture.micOptions
                property var micCounts: []
                property var models: [{provider:"openai",id:"test"}]
                property var meeting: ({})
            }
            entry: ({})
            width:fixture.width
        }
    }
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
        function test_minimumDictationLength() {
            const field = findChild(panel,"minimumDictationMs")
            compare(field.text,"750")
            field.text = "5001"
            field.editingFinished()
            compare(fixture.writes.length,0)
            compare(field.text,"750")
            field.text = "0"
            field.editingFinished()
            fixture.writes.shift()()
            compare(fixture.config.minimumDictationMs,0)
            compare(field.text,"0")
        }
        function test_benchmarkAndFormatTestAreDistinct() {
            panel.reveal("startup")
            const benchmark=findChild(panel,"Microphone startup benchmark")
            const formats=findChild(panel,"Compare formats")
            verify(benchmark.visible && formats.visible)
            const start=find(benchmark,item=>item instanceof Tap && item.text==="Run benchmark")
            verify(start)
            start.clicked()
            compare(fixture.request,{action:"test.formats",args:{startup:true}})
            fixture.status={busy:true,comparing:true}
            compare(start.text,"Stop")
            verify(start.enabled && !formats.visible)
            start.clicked()
            compare(fixture.request.action,"test.end")
            fixture.status={}
            find(formats,item=>item instanceof Tap && item.text==="Compare").clicked()
            compare(fixture.request.action,"test.formats")
            compare(fixture.request.args,undefined)
            findChild(panel,"Microphone startup").checked=false
            fixture.formatReport={}
        }
        function test_startupOptions() {
            fixture.formatReport={device:"usb",startup:{micFallback:true},offRate:16000,currentRate:48000,
                direct:[900,800,700],native:[650,560,550],repeatOff:[502,510,620],repeatCurrent:[4,10,7],
                coverage:[132,140,128],reused:3}
            verify(panel.summary().includes("240 ms faster"))
            verify(panel.summary().includes("503 ms faster"))
            verify(panel.summary().includes("132 ms"))
            verify(panel.summary().includes("3/3"))
            fixture.formatReport=Object.assign({},fixture.formatReport,{startup:{micFallback:false}})
            compare(panel.summary(),"")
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
        function test_disconnectedMeetingMic() {
            const meeting=createTemporaryObject(meetingForm,fixture)
            const picker=findChild(meeting,"meetingMicrophone")
            const start=find(meeting,item=>item.text==="Start meeting")
            verify(start.enabled)
            compare(picker.currentIndex,1)
            const original=fixture.devices
            fixture.devices=original.slice(1)
            compare(picker.currentIndex,-1)
            compare(meeting.micId,"usb")
            verify(!start.enabled)
            fixture.devices=original
            compare(picker.currentIndex,1)
            verify(start.enabled)
            fixture.devices=original.slice(1)
            picker.activated(0)
            compare(meeting.micId,"")
            verify(start.enabled)
            fixture.devices=original
        }
        function test_missingInputHint() {
            const label=findChild(panel,"microphoneStatus")
            const original=fixture.devices
            fixture.devices=[]
            fixture.selectedMic=null
            verify(label.text.includes("Connect a microphone"))
            fixture.devices=original
            fixture.selectedMic=original[0]
            verify(label.text.includes("USB"))
        }
        function test_offlineAndHidden() {
            const saved=fixture.config
            fixture.config={onboarded:true,device:"",micFallback:true,microphones:[]}
            fixture.offlineMics=[{id:"desk",name:"Desk mic",uses:7}]
            const expand=findChild(panel,"Names & priority")
            expand.checked=true
            verify(find(panel,item=>item.text==="Offline · 7 uses"))
            panel.change(2,{name:"Office"})
            fixture.writes.shift()()
            panel.change(1,{enabled:false})
            fixture.writes.shift()()
            compare(panel.shown,[0,2])
            panel.move(2,-1)
            fixture.writes.shift()()
            compare(panel.mics[0].name,"Office")
            compare(panel.mics[1].enabled,false)
            const eye=findChild(panel,"showHiddenMics")
            verify(eye.visible)
            eye.click()
            compare(panel.shown,[0,1,2])
            panel.change(1,{enabled:true})
            fixture.writes.shift()()
            verify(!eye.visible)
            verify(!eye.checked)
            fixture.devices=fixture.devices.concat(fixture.offlineMics)
            compare(panel.mics.length,3)
            compare(panel.mics[0].name,"Office")
            fixture.devices=fixture.devices.slice(0,2)
            panel.forget("desk")
            fixture.writes.shift()()
            compare(fixture.request.action,"microphone.forget")
            compare(fixture.request.args.id,"desk")
            fixture.offlineMics=[]
            compare(panel.mics.length,2)
            fixture.config=saved
            expand.checked=false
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
