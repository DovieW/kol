pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "LibraryPage.mjs" as Pages

Item {
    id: panel
    required property var host
    property var rows: []
    property var current: null
    property var part: null
    property var pages: [{shared:0, history:0, transcribe:0}]
    property var nextPage: null
    property bool loading: false
    property bool detached: false
    property int selection: 0
    property int version: 0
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
    function list(reset=false) {
        if (reset) pages=[{shared:0, history:0, transcribe:0}]
        const offsets=pages[pages.length-1]
        const token=++version
        const query=search.text.trim()
        loading=true
        nextPage=null
        const results={}
        function read(key, action, args) {
            function receive(items) {
                if (panel.detached || token!==panel.version) return
                results[key]=items
                if (Object.keys(results).length!==3) return
                const result=Pages.mergePage(offsets,results.shared,results.history,results.transcribe)
                panel.rows=result.rows
                panel.nextPage=result.next
                panel.loading=false
            }
            panel.host.call(action,Object.assign({offset:offsets[key],search:query},args),
                            receive,()=>receive([]))
        }
        read("shared","workbench.library",{action:"list"})
        read("history","history.page",{limit:50})
        read("transcribe","workbench.libraryFiles",{})
    }
    function activate(item) {
        if (item.source==="shared") load(item.id,item.scope)
        else host.switchTo(item.source,item.id)
    }
    function choose(p) {
        part=p
        editor.text=p?.text || ""
    }
    function load(id, scope) {
        function open(){
            const token=++panel.selection
            panel.request("get",{id,scope}, data=>{
                if (token!==panel.selection) return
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
            panel.list(remove)
            if(!remove) panel.load(record.id,scope)
        })
    }
    Component.onCompleted: list()
    Component.onDestruction: { detached=true; if(host)host.call("workbench.detach") }
    Timer { id: delay; interval: 200; onTriggered: panel.list(true) }
    RowLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 18
        ColumnLayout {
            Layout.preferredWidth: 275
            Layout.maximumWidth: 310
            Layout.fillHeight: true
            Field {
                id: search
                Layout.fillWidth: true
                placeholderText: "Search transcripts"
                maximumLength: 256
                onTextEdited: { panel.version++; panel.loading=true; delay.restart() }
                Keys.onReturnPressed: if(!panel.loading && !panel.saving && panel.rows.length) panel.activate(panel.rows[0])
            }
            ListView {
                Layout.fillHeight: true
                Layout.fillWidth: true
                clip: true
                model: panel.rows
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    id: result
                    highlighted: modelData.source==="shared" && panel.current?.record.id===modelData.id && panel.current?.scope===modelData.scope
                    readonly property string category: ({meeting:"Meeting",voice:"Voice message",file:"File",dictation:"Dictation"})[modelData.workflow] || modelData.workflow
                    readonly property string title: modelData.title.replace(/\s+/g," ")
                    Accessible.name: title + ", " + category
                    height: 62
                    padding: 10
                    hoverEnabled: true
                    background: Rectangle {
                        radius: 9
                        color: result.highlighted ? Theme.shade : result.hovered ? Theme.hover : "transparent"
                        border.width: result.visualFocus ? 2 : 0
                        border.color: Theme.accent
                    }
                    contentItem: ColumnLayout {
                        spacing: 4
                        Type {
                            Layout.fillWidth: true
                            text: result.title
                            strong: true
                            color: result.highlighted ? Theme.accent : Theme.ink
                        }
                        Type {
                            Layout.fillWidth: true
                            text: result.category + " · " + Qt.formatDateTime(new Date(result.modelData.started), "MMM d, yyyy  h:mm AP")
                            size: 12
                            color: Theme.muted
                        }
                    }
                    enabled: !panel.saving && !panel.loading
                    onClicked: panel.activate(modelData)
                }
            }
            RowLayout {
                enabled: !panel.loading && !panel.saving
                Tap { compact: true; Layout.fillWidth: true; text: "Previous"; enabled:panel.pages.length>1; onClicked:{panel.pages=panel.pages.slice(0,-1);panel.list()} }
                Tap { compact: true; Layout.fillWidth: true; text: "Next"; enabled:!!panel.nextPage; onClicked:{panel.pages=panel.pages.concat([panel.nextPage]);panel.list()} }
                Tap { compact: true; Layout.fillWidth: true; text: "Refresh"; onClicked: panel.list() }
            }
        }
        Label {
            visible: !panel.current
            color: Theme.muted
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: panel.loading ? "Searching…" : panel.rows.length ? "Select a saved transcript" : "No saved transcripts found"
        }
        ColumnLayout {
            Layout.fillHeight: true
            Layout.fillWidth: true
            visible: !!panel.current
            enabled: !panel.saving
            Field { id:heading; Layout.fillWidth:true; maximumLength:500; Accessible.name:"Transcript title" }
            ListView {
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
}
