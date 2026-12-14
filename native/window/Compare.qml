pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
Item {
    id: root
    required property var work
    property string access: work.defaults.access || "local"
    property var choices: []
    property var paths: ["",""]
    property bool waiting: false
    property int picking: 0
    readonly property bool dirty: waiting
    Component.onCompleted: work.action("completed",{},result => choices = result)
    function selected(index) { return index === 0 ? work.leftId : work.rightId }
    function pick(index, id, path) {
        if (index === 0) work.leftId = id
        else work.rightId = id
        const next = paths.slice()
        next[index] = path
        paths = next
        work.compareResult = ""
    }
    function compare() {
        work.host.ask("Compare transcripts","Send both texts to OpenAI using " + (access === "mods" ? "Desktop Mods" : "your local key") + " for a comparison? Provider charges may apply. The comparison is not added to your library.",()=>{
            root.waiting = true
            work.action("compare",{access:root.access,rewriteModel:writing.selected,serviceTier:writing.tier,effort:writing.effort, confirmed:true,left:work.leftId,right:work.rightId,firstPath:paths[0],secondPath:paths[1]},result=>{
                root.waiting = false
                work.compareResult = result
            },()=>root.waiting = false)
        })
    }
    FileDialog {
        id: select
        title: "Choose a transcript"
        nameFilters:["Text files (*.txt)"]
        onAccepted:root.pick(root.picking,"",root.work.host.bridge.path(selectedFile))
    }
    ColumnLayout {
        anchors.fill:parent; anchors.margins:20; spacing:16
        Type { text:"Compare transcripts"; size:22; strong:true }
        Panel {
            enabled: !root.waiting
            Setting {
                label: "OpenAI access"
                Choice {
                    model: ["My API key","Desktop Mods"]
                    currentIndex: root.access === "mods" ? 1 : 0
                    onActivated: i => root.access = i ? "mods" : "local"
                }
            }
            Repeater {
                model: 2
                delegate: RowLayout {
                    id: pickRow
                    required property int index
                    Layout.fillWidth:true
                    Type { text:pickRow.index ? "B" : "A"; strong:true }
                    Choice {
                        Layout.fillWidth:true
                        model: root.choices.map(x=>x.name + "  ·  " + x.model)
                        currentIndex: root.choices.findIndex(x=>x.id === root.selected(pickRow.index))
                        displayText: currentIndex < 0 ? (root.paths[pickRow.index] || "Choose completed run") : currentText
                        onActivated: i => root.pick(pickRow.index,root.choices[i].id,"")
                    }
                    Tap { text:"TXT file"; glyph:"file"; onClicked:{root.picking = pickRow.index;select.open()} }
                }
            }
            RowLayout {
                Layout.fillWidth:true
                RewriteChoices { id:writing; selected:root.work.defaults.rewriteModel || "gpt-6-luna"; tier:root.work.defaults.serviceTier || "default"; effort:root.work.defaults.effort || "auto"; onPicked:(name,speed,level)=>{selected=name;tier=speed;effort=level} }
                Tap {
                    text:root.waiting ? "Comparing…" : "Compare"; kind:"primary"
                    enabled: !!(root.work.leftId || root.paths[0]) && !!(root.work.rightId || root.paths[1])
                    onClicked:root.compare()
                }
            }
        }
        ScrollView {
            Layout.fillHeight:true; Layout.fillWidth:true; clip:true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Area { readOnly:true; text:root.work.compareResult; placeholderText:"The comparison will appear here." }
        }
        Tap { visible:!!root.work.compareResult; text:"Copy"; glyph:"copy"; Layout.alignment:Qt.AlignRight; onClicked:root.work.host.copy(root.work.compareResult) }
    }
}
