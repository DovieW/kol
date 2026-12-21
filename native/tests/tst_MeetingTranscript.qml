import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 620
    height: 410
    property var entry: ({})
    property var meeting: ({})
    property string liveCaption: ""
    property var requests: []
    signal meetingLine(var line)
    function call(action,args,done) { requests.push({action,args,done}) }
    function row(i) { return {id:"one",part:1,position:i*320000,text:"Phrase "+i} }
    function page(start,count,total) {
        let lines=[]
        for (let i=0;i<count;++i) lines.push(row(start+i))
        return {id:"one",lines,hasEarlier:start>0,hasLater:start+count<total}
    }

    MeetingTranscript {
        id: transcript
        host: fixture
        entry: fixture.entry
        anchors.fill:parent
    }

    TestCase {
        name: "MeetingTranscript"
        when: windowShown
        property var view
        function init() {
            view=findChild(transcript,"meetingCaptions")
            verify(view)
            fixture.requests=[]
            fixture.meeting={}
            fixture.entry=fixture.page(0,80,400)
            tryCompare(transcript,"fetching",false)
            compare(view.count,80)
            verify(view.atYBeginning)
        }
        function reply(edge,cursor,data) {
            tryVerify(()=>fixture.requests.length===1)
            const request=fixture.requests.shift()
            compare(request.action,"meeting.lines")
            compare(request.args[edge],cursor*320000)
            request.done(data)
            view.forceLayout()
        }
        function test_scrollBothWays() {
            for (let start=80;start<400;start+=80) {
                view.positionViewAtEnd()
                const y=view.contentY+view.height/2
                const position=view.model.get(view.indexAt(1,y)).position
                reply("after",start-1,fixture.page(start,80,400))
                verify(view.count<=240)
                compare(view.model.get(view.indexAt(1,view.contentY+view.height/2)).position,position)
                compare(view.model.get(view.count-1).position,(start+79)*320000)
            }
            verify(!transcript.hasLater)
            verify(transcript.hasEarlier)
            for (let start=80;start>=0;start-=80) {
                view.positionViewAtIndex(3,ListView.Beginning)
                const position=view.model.get(view.indexAt(1,view.contentY+view.height/2)).position
                reply("before",start+80,fixture.page(start,80,400))
                compare(view.count,240)
                compare(view.model.get(view.indexAt(1,view.contentY+view.height/2)).position,position)
            }
            verify(!transcript.hasEarlier)
            verify(transcript.hasLater)
        }
        function test_switchWhileFetching() {
            transcript.jump(true)
            const old=fixture.requests.shift()
            compare(old.args.before,-1)
            fixture.entry={id:"two",lines:[]}
            old.done(fixture.page(320,80,400))
            tryCompare(transcript,"fetching",false)
            compare(view.count,0)
        }
        function test_liveWhileReading() {
            fixture.meeting={id:"one",recording:true}
            fixture.entry=Object.assign(fixture.page(0,80,80),{status:"recording"})
            tryCompare(transcript,"fetching",false)
            tryCompare(view,"atYEnd",true)
            view.positionViewAtBeginning()
            for (let i=80;i<400;++i) fixture.meetingLine(fixture.row(i))
            compare(view.count,240)
            verify(transcript.hasLater)
            compare(view.model.get(0).position,0)
            transcript.jump(true)
            const request=fixture.requests.shift()
            compare(request.args.before,-1)
            request.done(fixture.page(320,80,400))
            tryCompare(transcript,"fetching",false)
            tryCompare(view,"atYEnd",true)
            compare(view.model.get(view.count-1).position,399*320000)
            fixture.meetingLine(fixture.row(400))
            tryCompare(view,"atYEnd",true)
            compare(view.count,81)
        }
    }
}
