pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: panel
    required property var host
    property var rows: []
    property var current: null
    property var part: null
    property int offset: 0
    property int version: 0
    property bool saving: false
    readonly property bool dirty: !!current && (heading.text !== current.record.title || (!!part && editor.text !== part.text))
    function request(action, args, done) {
        host.call("workbench.library", Object.assign({action},args), done, () => saving=false)
    }
    function list() {
        const token=++version
        request("list",{search:search.text, offset}, items => { if(token===version)rows=items })
    }
    function choose(p) {
        part=p
        editor.text=p?.text || ""
    }
    function load(id, scope) {
        function open(){
            panel.request("get",{id,scope}, data=>{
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
        saving=true
        request(remove?"delete":"edit",args, data=>{
            panel.saving=false
            panel.current=null
            panel.choose(null)
            panel.list()
            if(!remove) panel.load(record.id,scope)
        })
    }
    Component.onCompleted: list()
    Component.onDestruction: if(host)host.call("workbench.detach")
    Timer { id: delay; interval: 200; onTriggered: panel.list() }
    RowLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 18
        ColumnLayout {
            Layout.preferredWidth: 275
            Layout.maximumWidth: 310
            Layout.fillHeight: true
            TextField {
                id: search
                Layout.fillWidth: true
                placeholderText: "Search transcripts"
                onTextEdited: { panel.offset=0;delay.restart() }
            }
            ListView {
                Layout.fillHeight: true
                Layout.fillWidth: true
                clip: true
                model: panel.rows
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    highlighted: panel.current?.record.id === modelData.id
                    text: modelData.title + "\n" + modelData.workflow + " · " + new Date(modelData.started).toLocaleDateString()
                    enabled: !panel.saving
                    onClicked: panel.load(modelData.id,modelData.scope)
                }
            }
            RowLayout {
                Button { text: "Previous"; enabled:panel.offset>0; onClicked:{panel.offset-=50;panel.list()} }
                Button { text: "Next"; enabled:panel.rows.length===50; onClicked:{panel.offset+=50;panel.list()} }
                Button { text: "Refresh"; onClicked: panel.list() }
            }
        }
        Label {
            visible: !panel.current
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: "Select a saved transcript"
        }
        ColumnLayout {
            Layout.fillHeight: true
            Layout.fillWidth: true
            visible: !!panel.current
            enabled: !panel.saving
            TextField { id:heading; Layout.fillWidth:true; Accessible.name:"Transcript title" }
            ListView {
                Layout.fillWidth:true
                Layout.fillHeight:true
                clip:true
                model:panel.current?.parts || []
                delegate:ItemDelegate {
                    id: passage
                    required property var modelData
                    width:ListView.view.width
                    highlighted:panel.part?.seq===modelData.seq
                    contentItem:Label {
                        text: Math.floor(passage.modelData.at/60000)+":"+String(Math.floor(passage.modelData.at/1000)%60).padStart(2,"0")+"  "+passage.modelData.text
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
                TextArea { id:editor; wrapMode: TextEdit.Wrap; Accessible.name:"Edit passage" }
            }
            RowLayout {
                Button { text:"Save";enabled:panel.dirty && !!heading.text.trim(); onClicked:panel.save(false) }
                Button { text:"Reload";onClicked:panel.load(panel.current.record.id,panel.current.scope) }
                Button { text:"Delete";onClicked:panel.host.ask("Delete","Delete the transcript and its attachments?",()=>panel.save(true),true) }
            }
        }
    }
}
