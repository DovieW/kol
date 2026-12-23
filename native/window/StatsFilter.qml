pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: dialog
    required property var saved
    required property var models
    signal apply(var options)
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(530,parent.width-32)
    height: Math.min(custom ? 490 : 402,parent.height-32)
    modal:true; focus:true; padding:20
    background: Rectangle { radius:16; color:Theme.paper; border.color:Theme.line }
    readonly property var ranges: [1,7,14,30,90,180,365,0,-1]
    readonly property var sources: ["All sources","Recorded in Kol","Imported from Kolboo"]
    readonly property var lengths: ["Any duration","Under 30 seconds","30 seconds to under 2 minutes","2 minutes or longer"]
    readonly property var weeks: ["All days","Weekdays","Weekends"]
    function load(o) {
        range.currentIndex=ranges.indexOf(o.days)
        start.text=o.from || ""
        end.text=o.to || ""
        source.currentIndex=o.source || 0
        lengthChoice.currentIndex=o.length || 0
        week.currentIndex=o.week || 0
        speechChoice.currentIndex=Math.max(0,speechChoice.model.indexOf(o.model))
    }
    onAboutToShow: load(saved)
    function valid(s) {
        const d=new Date(s+"T12:00:00")
        return !isNaN(d.getTime()) && Qt.formatDate(d,"yyyy-MM-dd")===s
    }
    readonly property bool custom:range.currentIndex===ranges.length-1
    readonly property bool invalid: custom && (!valid(start.text) || !valid(end.text) || start.text>end.text || end.text>Qt.formatDate(new Date(),"yyyy-MM-dd"))
    ColumnLayout {
        anchors.fill:parent; spacing:12
        RowLayout {
            Type { text:"Filter stats"; strong:true; size:19; Layout.fillWidth:true }
            Tap { glyph:"close"; tip:"Close"; kind:"quiet"; compact:true; onClicked:dialog.close() }
        }
        FocusScroll {
            Layout.fillWidth:true; Layout.fillHeight:true; clip:true
            contentWidth:availableWidth
            GridLayout {
                width:parent.width-12; columns:2; columnSpacing:16; rowSpacing:12
                Type { text:"Period" }
                Choice { id:range; Accessible.name:"Period"; Layout.fillWidth:true
                    model:["Today","Last 7 days","Last 14 days","Last 30 days","Last 90 days","Last 180 days","Last 365 days","All time","Custom dates"] }
                Type { visible:dialog.custom; text:"From / to" }
                RowLayout {
                    visible:dialog.custom; Layout.fillWidth:true
                    Field { id:start; Layout.fillWidth:true; Layout.preferredWidth:1; placeholderText:"YYYY-MM-DD"; Accessible.name:"Start date" }
                    Field { id:end; Layout.fillWidth:true; Layout.preferredWidth:1; placeholderText:"YYYY-MM-DD"; Accessible.name:"End date" }
                }
                Type { text:"Speech model" }
                Choice { id:speechChoice; Layout.fillWidth:true; Accessible.name:"Speech model"; model:["All models"].concat(dialog.models,dialog.saved.model && !dialog.models.includes(dialog.saved.model) ? [dialog.saved.model] : []) }
                Type { text:"Source" }
                Choice { id:source; Layout.fillWidth:true; Accessible.name:"Source"; model:dialog.sources }
                Type { text:"Length" }
                Choice { id:lengthChoice; Layout.fillWidth:true; Accessible.name:"Length"; model:dialog.lengths }
                Type { text:"Days" }
                Choice { id:week; Layout.fillWidth:true; Accessible.name:"Days"; model:dialog.weeks }
                Info { Layout.columnSpan:2; Layout.fillWidth:true; visible:dialog.invalid; color:Theme.red; text:"Enter dates in YYYY-MM-DD order, ending today or earlier." }
            }
        }
        RowLayout {
            Tap { text:"Reset"; kind:"quiet"; onClicked:dialog.load({days:30}) }
            Item { Layout.fillWidth:true }
            Tap { text:"Apply filters"; kind:"primary"; enabled:!dialog.invalid
                onClicked:{
                    dialog.apply({days:dialog.ranges[range.currentIndex],from:dialog.custom?start.text:"",to:dialog.custom?end.text:"",
                                  source:source.currentIndex,length:lengthChoice.currentIndex,week:week.currentIndex,
                                  model:speechChoice.currentIndex>0?speechChoice.currentText:""})
                    dialog.close()
                }
            }
        }
    }
}
