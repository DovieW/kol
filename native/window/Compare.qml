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
    readonly property bool saving: waiting
    Component.onCompleted: work.action("completed",{files:work.host.config.featureFiles,
        youtube:work.host.config.featureYouTube},result => choices = result)
    function selected(index) { return index === 0 ? work.leftId : work.rightId }
    function pick(index, id, path) {
        if (index === 0) work.leftId = id
        else work.rightId = id
        const next = paths.slice()
        next[index] = path
        paths = next
        work.compareResult = ""
    }
    function label(run) {
        // Keep the distinguishing ID visible even when a long title is elided.
        const fields=[run.id.slice(-8),run.sourceTitle,run.name,run.model]
        return fields.filter((value,i)=>!!value && fields.indexOf(value)===i).join("  ·  ")
    }
    function description(index) {
        const run=choices.find(r=>r.id===selected(index))
        if (!run) return paths[index]
        return label(run)+(run.locator ? "\n"+run.locator : "")
    }
    function markup(value){
        let escaped=value.replace(/&/g,"&amp;").replace(/</g,"&lt;").replace(/>/g,"&gt;")
        if(!online) escaped=escaped.replace(/\[\-([^\]]*?)\-\]/g,"<span style='color:"+Theme.red+"'>[-$1-]</span>")
                                .replace(/\{\+([^}]*?)\+\}/g,"<span style='color:"+Theme.accent+"'>{+$1+}</span>")
        return escaped ? "<pre style='white-space:pre-wrap'>"+escaped+"</pre>" : ""
    }
    property bool online:false
    function compare() {
        if (!online) {
            waiting=true
            work.action("compare",{local:true,confirmed:true,left:work.leftId,right:work.rightId,firstPath:paths[0],secondPath:paths[1]},result=>{
                root.waiting=false
                work.compareResult=result
            },()=>root.waiting=false)
            return
        }
        const destination = "OpenAI · " + writing.selected + " using " + (access === "mods" ? "Desktop Mods" : "your local key")
        const message = "Send both texts to " + destination + "? Provider charges may apply. The comparison is not added to your library." +
                        "\n\nA   "+description(0)+"\n\nB   "+description(1)
        work.host.ask("Compare transcripts",message,()=>{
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
    FocusScroll {
        anchors.fill:parent; clip:true
        contentWidth:availableWidth
        contentHeight:body.implicitHeight+40
        ColumnLayout {
        id:body
        x:20; y:20; width:parent.width-40; spacing:12
        RowLayout {
            Tap { glyph:"back"; tip:"Back to transcript"; enabled:!root.waiting; onClicked:root.work.choose("detail",root.work.detail.run.id) }
            Type { text:"Compare transcripts"; size:22; strong:true }
        }
        Panel {
            enabled: !root.waiting
            Setting {
                label:"Analyze with OpenAI"
                visible:!!root.work.host.config.featureCleanup
                help:root.online?"Both texts will be sent after confirmation.":"Local comparison · [-removed-] and {+added+}"
                Toggle { checked:root.online; onClicked:{root.online=checked;root.work.compareResult=""} }
            }
            Setting {
                visible:root.online && (Theme.modsInstalled || root.access==="mods")
                glyph:"brand-openai"
                label: "OpenAI access"
                Choice {
                    model: ["My API key",Theme.modsInstalled?"Desktop Mods":"Shared account unavailable"]
                    currentIndex: root.access === "mods" ? 1 : 0
                    onActivated: i => root.access = i ? "mods" : "local"
                }
            }
            Repeater {
                model: 2
                delegate: ColumnLayout {
                    id: pickRow
                    required property int index
                    Layout.fillWidth:true
                    readonly property var source:root.choices.find(x=>x.id===root.selected(index))
                    RowLayout {
                    Type { text:pickRow.index ? "B" : "A"; strong:true }
                    Choice {
                        Layout.fillWidth:true
                        model: root.choices.map(x=>root.label(x))
                        currentIndex: root.choices.findIndex(x=>x.id === root.selected(pickRow.index))
                        displayText: currentIndex < 0 ? (root.paths[pickRow.index] || "Choose completed run") : currentText
                        onActivated: i => root.pick(pickRow.index,root.choices[i].id,"")
                    }
                    Tap { text:"TXT file"; glyph:"file"; onClicked:{root.picking = pickRow.index;select.open()} }
                    }
                    Info {
                        Layout.fillWidth:true
                        text:pickRow.source ? pickRow.source.locator || "" : root.paths[pickRow.index] || ""
                        visible:!!text
                    }
                }
            }
            RowLayout {
                Layout.fillWidth:true
                RewriteChoices {
                    id:writing
                    visible:root.online
                    modelLabel:"Comparison model"
                    onPicked:(name,speed,level)=>{selected=name;tier=speed;effort=level}
                }
                Tap {
                    text:root.waiting ? "Comparing…" : "Compare"; kind:"primary"
                    enabled: !!(root.work.leftId || root.paths[0]) && !!(root.work.rightId || root.paths[1]) &&
                             (root.work.leftId || root.paths[0]) !== (root.work.rightId || root.paths[1])
                    onClicked:root.compare()
                }
            }
        }
        FocusScroll {
            Layout.preferredHeight:Math.max(200,root.height-396); Layout.fillWidth:true; clip:true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Area {
                readOnly:true
                textFormat:TextEdit.RichText
                text:root.markup(root.work.compareResult || "")
                placeholderText:"The comparison will appear here." }
        }
        Tap { visible:!!root.work.compareResult; text:"Copy"; glyph:"copy"; Layout.alignment:Qt.AlignRight; onClicked:root.work.host.copy(root.work.compareResult) }
        }
    }
}
