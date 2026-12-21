pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Item {
    id: panel
    required property var host
    required property var workspace
    property var current: null
    property var part: null
    property bool detached: false
    property int selection: 0
    property bool saving: false
    property bool loading: false
    readonly property bool preview: !!current?.preview
    readonly property bool oversized: !!part && !host.bridge.fitsEdit(editor.text)
    readonly property bool passageChanged: !!part && editor.text !== part.text
    readonly property bool canSave: dirty && !saving && !loading && !preview &&
                                    !(passageChanged && oversized) && !!heading.text.trim()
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
    readonly property bool dirty: !!current && !preview && (heading.text !== current.record.title || passageChanged)
    function request(action, args, done) {
        host.call("workbench.library", Object.assign({action},args), data => {
            if (!detached) done(data)
        }, () => { if (!detached) { saving=false; loading=false } })
    }
    function choose(p) {
        part=p
        editor.text=p?.text || ""
    }
    function refreshRow(row) {
        if (loading || !current || !row.revision || row.revision===current.revision || dirty || saving) return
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
    function load(id, scope, offset=0) {
        function open(){
            const token=++panel.selection
            panel.loading=true
            panel.request("get",{id,scope,offset}, data=>{
                if (token!==panel.selection) return
                panel.loading=false
                panel.workspace.selected={source:"shared",id,scope:data.scope}
                panel.current=data
                heading.text=data.record.title
                panel.choose(null)
                passages.positionViewAtBeginning()
            })
        }
        if(dirty) host.ask("Discard edits","Open another transcript without saving?",open,true)
        else open()
    }
    function save(remove) {
        const {record,revision,scope}=current
        const args={id:record.id,revision,scope,title:heading.text,confirmed:remove}
        if(passageChanged && !remove){ args.seq=part.seq; args.text=editor.text }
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
    function exportAs(attachment) {
        const {record,revision,scope}=current
        saveFile.params={id:record.id,revision,scope,confirmed:true}
        if (attachment) saveFile.params.file=part.file
        saveFile.title=attachment ? "Save attachment" : "Export saved transcript"
        saveFile.defaultSuffix=attachment ? part.suffix || "bin" : "json"
        const name=attachment ? part.kind+"-"+part.seq : "transcript"
        saveFile.nameFilters=[saveFile.defaultSuffix.toUpperCase()+" files (*."+saveFile.defaultSuffix+")"]
        saveFile.selectedFile=host.bridge.suggestedFile(name+"."+saveFile.defaultSuffix)
        saveFile.open()
    }
    FileDialog {
        id:saveFile
        property var params
        fileMode:FileDialog.SaveFile
        options:FileDialog.DontConfirmOverwrite
        onAccepted:panel.host.exportTo(selectedFile,defaultSuffix,(target,replace)=>{
            panel.saving=true
            panel.request("export",Object.assign({},params,{output:target.path,replace}),()=>{
                panel.saving=false
                panel.host.flash("Saved to "+target.path)
            })
        })
    }
    Component.onCompleted: load(workspace.selected.id,workspace.selected.scope)
    Component.onDestruction: detached=true
    Shortcut { sequences:[StandardKey.Save]; enabled:panel.canSave; onActivated:panel.save(false) }
    ColumnLayout {
        anchors.fill:parent
        anchors.margins:20
        visible: !!panel.current
        enabled: !panel.saving && !panel.loading
        Field { id:heading; readOnly:panel.preview; Layout.fillWidth:true; maximumLength:500; Accessible.name:"Transcript title" }
        Info {
            visible:panel.preview
            Layout.fillWidth:true
            text:"Large transcript preview. Export JSON to read all text and notes. Save attachments separately."
        }
        RowLayout {
            visible:panel.preview && panel.current.total>200
            Tap { text:"Previous"; enabled:panel.current?.offset>0
                onClicked:panel.load(panel.current.record.id,panel.current.scope,panel.current.offset-200) }
            Type { Layout.fillWidth:true; text:parent.visible ? (panel.current.offset+1)+"–"+
                (panel.current.offset+panel.current.parts.length)+" of "+panel.current.total : "" }
            Tap { text:"Next"; enabled:parent.visible && panel.current.offset+200<panel.current.total
                onClicked:panel.load(panel.current.record.id,panel.current.scope,panel.current.offset+200) }
        }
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
                    text: (passage.modelData.file ? passage.modelData.kind.toUpperCase()+"  ·  " :
                           passage.modelData.at!==undefined ? Theme.duration(passage.modelData.at/1000)+"  " : "") + passage.modelData.text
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
            visible:!!panel.part && !panel.part.file && !panel.preview
            Area { id:editor; readOnly:!!panel.part && !panel.host.bridge.fitsEdit(panel.part.text); wrapMode: TextEdit.Wrap; Accessible.name:"Edit passage" }
        }
        RowLayout {
            visible:!!panel.part?.file
            Info { Layout.fillWidth:true; text:panel.part?.kind==="audio"
                ? "Save the recording to play it in your audio player." : "Save a copy to view this attachment." }
            Tap { text:panel.part?.kind==="audio" ? "Save recording" : "Save attachment"; onClicked:panel.exportAs(true) }
        }
        RowLayout {
            visible:panel.oversized && !panel.preview
            Info { Layout.fillWidth:true; text:"This passage exceeds the edit limit." }
            Tap { text:"Save text as…"; onClicked:panel.host.exportAs("passage.txt",editor.text) }
        }
        RowLayout {
            Tap { kind:"primary"; text:"Save";visible:!panel.preview;enabled:panel.canSave; onClicked:panel.save(false) }
            Tap { text:"Export JSON";enabled:!panel.dirty;onClicked:panel.exportAs(false) }
            Tap { text:"Reload";onClicked:panel.load(panel.current.record.id,panel.current.scope) }
            Item { Layout.fillWidth:true }
            Tap { kind:"delete"; text:"Delete";onClicked:panel.host.ask("Delete","Delete the transcript and its attachments?",()=>panel.save(true),true) }
        }
    }
}
