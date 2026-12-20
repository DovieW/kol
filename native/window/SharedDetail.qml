pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: panel
    required property var host
    required property var workspace
    property var current: null
    property var part: null
    property bool detached: false
    property int selection: 0
    property bool saving: false
    readonly property string notes: {
        const data=current?.record.notes
        if (!data) return ""
        const sections=[]
        if (typeof data.summary==="string" && data.summary) sections.push(data.summary)
        for (const key of ["decisions","actions"]) {
            if (data[key]?.length && typeof data[key] !== "string")
                sections.push((key==="decisions" ? "Decisions" : "Action items") + "\n• " + Array.from(data[key]).join("\n• "))
        }
        return sections.join("\n\n")
    }
    readonly property bool dirty: !!current && (heading.text !== current.record.title || (!!part && editor.text !== part.text))
    function request(action, args, done) {
        host.call("workbench.library", Object.assign({action},args), data => {
            if (!detached) done(data)
        }, () => { if (!detached) saving=false })
    }
    function choose(p) {
        part=p
        editor.text=p?.text || ""
    }
    function refreshRow(row) {
        if (!current || !row.revision || row.revision===current.revision || dirty || saving) return
        const token=++selection
        request("get",{id:row.id,scope:row.scope},data=>{
            // An edit may have started while the updated record was in flight.
            if (token!==panel.selection || panel.dirty || panel.saving) return
            const seq=panel.part?.seq
            const y=passages.contentY
            panel.current=data
            heading.text=data.record.title
            panel.choose(data.parts.find(p=>p.seq===seq) || null)
            passages.forceLayout()
            passages.contentY=y
            passages.returnToBounds()
        })
    }
    function load(id, scope) {
        function open(){
            const token=++panel.selection
            panel.request("get",{id,scope}, data=>{
                if (token!==panel.selection) return
                panel.workspace.selected={source:"shared",id,scope:data.scope}
                panel.current=data
                heading.text=data.record.title
                panel.choose(null)
            })
        }
        if(dirty) host.ask("Discard edits","Open another transcript without saving?",open,true)
        else open()
    }
    function save(remove) {
        const {record,revision,scope}=current
        const args={id:record.id,revision,scope,title:heading.text,confirmed:remove}
        if(part){ args.seq=part.seq; args.text=editor.text }
        selection++
        saving=true
        request(remove?"delete":"edit",args, data=>{
            panel.saving=false
            panel.current=null
            panel.choose(null)
            panel.workspace.refresh(!remove)
            if(!remove) panel.load(record.id,scope)
        })
    }
    Component.onCompleted: load(workspace.selected.id,workspace.selected.scope)
    Component.onDestruction: detached=true
    Shortcut { sequences:[StandardKey.Save]; enabled:panel.dirty && !panel.saving && !!heading.text.trim(); onActivated:panel.save(false) }
    ColumnLayout {
        anchors.fill:parent
        anchors.margins:20
        visible: !!panel.current
        enabled: !panel.saving
        Field { id:heading; Layout.fillWidth:true; maximumLength:500; Accessible.name:"Transcript title" }
        ListView {
            id:passages
            Layout.fillWidth:true
            Layout.fillHeight:true
            clip:true
            model:panel.current?.parts || []
            header: Column {
                width: ListView.view.width
                visible: panel.notes.length>0
                height: visible ? implicitHeight : 0
                spacing: 8
                Type { text:"Meeting notes"; strong:true; color:Theme.accent }
                Label { width:parent.width; text:panel.notes; textFormat:Text.PlainText; color:Theme.ink; wrapMode:Text.Wrap }
                Tap { text:"Copy notes"; compact:true; onClicked:panel.host.copy(panel.notes) }
                Item { width:1; height:5 }
            }
            delegate:ItemDelegate {
                id: passage
                required property var modelData
                width:ListView.view.width
                highlighted:panel.part?.seq===modelData.seq
                contentItem:Label {
                    text: Theme.duration(passage.modelData.at/1000)+"  "+passage.modelData.text
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                }
                enabled: !panel.dirty
                onClicked:panel.choose(modelData)
            }
        }
        ScrollView {
            Layout.fillWidth:true
            Layout.preferredHeight:120
            visible:!!panel.part
            Area { id:editor; wrapMode: TextEdit.Wrap; Accessible.name:"Edit passage" }
        }
        RowLayout {
            Tap { kind:"primary"; text:"Save";enabled:panel.dirty && !!heading.text.trim(); onClicked:panel.save(false) }
            Tap { text:"Reload";onClicked:panel.load(panel.current.record.id,panel.current.scope) }
            Item { Layout.fillWidth:true }
            Tap { kind:"delete"; text:"Delete";onClicked:panel.host.ask("Delete","Delete the transcript and its attachments?",()=>panel.save(true),true) }
        }
    }
}
