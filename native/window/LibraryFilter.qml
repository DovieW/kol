pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "LibraryPage.mjs" as Pages

Popup {
    id: dialog
    required property var sources
    required property var profiles
    required property var saved
    property var draft: ({})
    readonly property var constraints: Pages.criteria(draft)
    readonly property var statuses: ["","completed","failed","interrupted","capturing","recording","transcribing","cleaning","draft","paused","preparing","cancelled"]
    signal apply(var data)
    parent:Overlay.overlay
    anchors.centerIn:parent
    width:Math.min(730,parent.width-32)
    height:Math.min(744,parent.height-36)
    enter: Appear {}
    padding:20; modal:true; focus:true
    onAboutToShow:{ draft=Object.assign({},saved); scroll.contentItem.contentY=0 }
    function update(name,value) { draft=Object.assign({},draft,{[name]:value}) }
    function days(count) {
        const today=new Date()
        const from=new Date(today)
        from.setDate(today.getDate()-count+1)
        draft=Object.assign({},draft,{start:Qt.formatDate(from,"yyyy-MM-dd"),end:Qt.formatDate(today,"yyyy-MM-dd"),startTime:"",endTime:""})
    }
    function commit() {
        if (!constraints.error) { apply(draft); close() }
    }
    background:Rectangle { color:Theme.paper; radius:14; border.color:Theme.line }
    component FilterField: Field {
        required property string key
        required property string title
        Accessible.name:title
        Layout.fillWidth:true
        maximumLength:128
        text:dialog.draft[key] || ""
        onTextEdited:dialog.update(key,text)
        onAccepted:dialog.commit()
    }
    contentItem: ColumnLayout {
        spacing:12
        RowLayout {
            Type { text:"Filter transcripts"; leadingIcon:"filter"; size:20; strong:true; Layout.fillWidth:true }
            Tap { glyph:"close"; tip:"Close filters"; kind:"quiet"; compact:true; onClicked:dialog.close() }
        }
        FocusScroll {
            id:scroll
            Layout.fillWidth:true; Layout.fillHeight:true
            clip:true; contentWidth:availableWidth; contentHeight:options.implicitHeight+8
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                id:options
                width:scroll.availableWidth-12; spacing:12
                Flow {
                    Layout.fillWidth:true; spacing:6
                    Repeater {
                        model:[{id:"",label:"All",icon:"library"}].concat(dialog.sources)
                        delegate:Tap {
                            required property var modelData
                            readonly property var selected:dialog.draft.sources || []
                            text:modelData.label; glyph:modelData.icon; compact:true
                            kind:(modelData.id ? selected.includes(modelData.id) : !selected.length)?"active":"normal"
                            onClicked:{
                                const id=modelData.id
                                const updated=!id?[]:selected.includes(id)?selected.filter(x=>x!==id):selected.concat([id])
                                dialog.update("sources",updated.length===dialog.sources.length?[]:updated)
                            }
                        }
                    }
                }
                Toggle {
                    text:"Show archived dictations"
                    checked:dialog.draft.showArchived===true
                    onClicked:dialog.update("showArchived",checked)
                }
                RowLayout {
                    Layout.fillWidth:true
                    Type { text:"Date and time"; leadingIcon:"calendar"; strong:true; Layout.fillWidth:true }
                    Tap { text:"Today"; kind:"quiet"; compact:true; onClicked:dialog.days(1) }
                    Tap { text:"Last 7 days"; kind:"quiet"; compact:true; onClicked:dialog.days(7) }
                    Tap { text:"Last 30 days"; kind:"quiet"; compact:true; onClicked:dialog.days(30) }
                }
                GridLayout {
                    Layout.fillWidth:true; columns:3; columnSpacing:10; rowSpacing:8
                    Type { text:"From"; Layout.preferredWidth:140 }
                    FilterField { key:"start"; title:"Start date"; placeholderText:"YYYY-MM-DD"; maximumLength:10 }
                    FilterField { key:"startTime"; title:"Start time"; placeholderText:"HH:MM"; maximumLength:5 }
                    Type { text:"Through" }
                    FilterField { key:"end"; title:"End date"; placeholderText:"YYYY-MM-DD"; maximumLength:10 }
                    FilterField { key:"endTime"; title:"End time"; placeholderText:"HH:MM"; maximumLength:5 }
                }
                Rectangle { Layout.fillWidth:true; implicitHeight:1; color:Theme.line }
                GridLayout {
                    Layout.fillWidth:true; columns:3; columnSpacing:10; rowSpacing:8
                    Type { text:"Recording"; strong:true; Layout.preferredWidth:140 }
                    Type { text:"Minimum"; color:Theme.muted; size:13 }
                    Type { text:"Maximum"; color:Theme.muted; size:13 }
                    Type { text:"Duration (sec)" }
                    FilterField { key:"secondsMin"; title:"Minimum seconds"; placeholderText:"0" }
                    FilterField { key:"secondsMax"; title:"Maximum seconds"; placeholderText:"Any" }
                    Type { text:"Media size (MB)" }
                    FilterField { key:"bytesMin"; title:"Minimum MB"; placeholderText:"0" }
                    FilterField { key:"bytesMax"; title:"Maximum MB"; placeholderText:"Any" }
                    Type { text:"Words" }
                    FilterField { key:"wordsMin"; title:"Minimum words"; placeholderText:"0" }
                    FilterField { key:"wordsMax"; title:"Maximum words"; placeholderText:"Any" }
                }
                GridLayout {
                    columns:2; Layout.fillWidth:true; rowSpacing:8; columnSpacing:10
                    Type { text:"Status"; Layout.preferredWidth:140 }
                    Choice {
                        Layout.fillWidth:true
                        Accessible.name:"Status"
                        model:dialog.statuses.map(s=>s?s.charAt(0).toUpperCase()+s.slice(1):"Any status")
                        currentIndex:dialog.statuses.indexOf(dialog.draft.status || "")
                        onActivated:i=>dialog.update("status",dialog.statuses[i])
                    }
                    Type { text:"Audio" }
                    Choice {
                        Layout.fillWidth:true; Accessible.name:"Audio"
                        model:["Any","Audio available","No audio"]
                        currentIndex:[undefined,true,false].indexOf(dialog.draft.hasAudio)
                        onActivated:i=>dialog.update("hasAudio",[undefined,true,false][i])
                    }
                    Type { text:"Origin" }
                    Choice {
                        Layout.fillWidth:true; Accessible.name:"Origin"
                        model:["Any origin","From Kolboo","Exclude Kolboo"]
                        currentIndex:[undefined,true,false].indexOf(dialog.draft.imported)
                        onActivated:i=>dialog.update("imported",[undefined,true,false][i])
                    }
                    Type { text:"Provider" }
                    FilterField { key:"provider"; title:"Provider"; placeholderText:"Name contains…" }
                    Type { text:"Model" }
                    FilterField { key:"model"; title:"Model"; placeholderText:"Name contains…" }
                    Type { text:"Settings profile" }
                    Choice {
                        Layout.fillWidth:true; Accessible.name:"Settings profile"
                        readonly property var items:[{id:"",name:"Any profile"},{id:"global",name:"Global settings"}].concat(dialog.profiles)
                        model:items.map(p=>p.name)
                        currentIndex:items.findIndex(p=>p.id===(dialog.draft.profile || ""))
                        onActivated:i=>dialog.update("profile",items[i].id)
                    }
                    Type { text:"Matched app" }
                    FilterField { key:"app"; title:"Matched app"; placeholderText:"App rule contains…" }
                }
                Info { Layout.fillWidth:true; text:"Duration and size use available media information. Profile and app filters apply to dictations saved with that information." }
            }
        }
        Info { Layout.fillWidth:true; visible:!!text; text:dialog.constraints.error || ""; color:Theme.warn }
        RowLayout {
            Tap { text:"Clear all"; glyph:"rotate-ccw"; kind:"quiet"; onClicked:dialog.draft={} }
            Item { Layout.fillWidth:true }
            Tap { text:"Cancel"; onClicked:dialog.close() }
            Tap { text:"Apply filters"; glyph:"check"; kind:"primary"; enabled:!dialog.constraints.error; onClicked:dialog.commit() }
        }
    }
}
