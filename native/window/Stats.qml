pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScroll {
    id: page
    required property var host
    property var report: ({})
    property int span: 30
    property string metric: "words"
    property bool saving: false
    property string error: ""
    readonly property var series: (report.days || []).slice(-span)
    readonly property var totals: {
        let t = { count:0, words:0, seconds:0, active:0, peak:0, best:null, streak:0 }
        let run = 0
        for (const day of series) {
            t.words += day.words
            t.count += day.count
            t.seconds += day.seconds
            run = day.count ? run+1 : 0
            t.streak = Math.max(t.streak,run)
            if (day.count) t.active++
            if (day[metric]>t.peak) { t.peak=day[metric]; t.best=day }
        }
        return t
    }
    function number(value) { return Number(value).toLocaleString(Qt.locale(),"f",0) }
    function duration(seconds) {
        const n=Math.round(seconds)
        return n>=3600 ? Math.floor(n/3600)+"h "+Math.floor(n%3600/60)+"m" :
               n>=60 ? Math.floor(n/60)+"m "+n%60+"s" : n+"s"
    }
    function label(day) { return day ? Qt.formatDate(new Date(day.date+"T12:00:00"),"MMM d") : "" }
    function value(v) { return metric==="seconds" ? duration(v) : number(v) }
    function refresh() {
        host.call("history.stats",{},data=>{report=data;error=""},reason=>error=reason,true)
    }
    Component.onCompleted: refresh()
    Connections { target: page.host; function onRefreshHistory() { reload.restart() } }
    Timer { id: reload; interval: 450; onTriggered: page.refresh() }
    Timer { interval: 60000; repeat:true; running: page.visible
        onTriggered: if (page.series.length && page.series[page.span-1].date!==Qt.formatDate(new Date(),"yyyy-MM-dd")) page.refresh()
    }
    clip: true
    contentWidth: availableWidth
    contentHeight: layout.implicitHeight+56
    ColumnLayout {
        id: layout
        width: Math.min(1000,page.availableWidth-48)
        x: (page.availableWidth-width)/2
        y: 24
        spacing: 16
        RowLayout {
            Layout.fillWidth: true
            Type { text:"Dictation stats"; size:25; strong:true; Layout.fillWidth:true }
            Repeater {
                model: [7,30,90]
                Tap {
                    required property int modelData
                    compact:true; text:modelData+" days"
                    kind:page.span===modelData ? "active" : "quiet"
                    onClicked: page.span=modelData
                }
            }
            Tap { compact:true; glyph:"refresh-cw"; tip:"Refresh stats"; onClicked:page.refresh() }
        }
        Info { visible: !!page.error || !page.report.days; text:page.error || "Reading your history…" }
        RowLayout {
            spacing: 12
            Repeater {
                model: [{key:"words",title:"Words",icon:"file"},{key:"count",title:"Dictations",icon:"mic"},
                        {key:"seconds",title:"Speaking time",icon:"clock"}]
                AbstractButton {
                    id: card
                    required property var modelData
                    Layout.fillWidth:true; Layout.preferredWidth:1; implicitHeight:106
                    readonly property bool selected: page.metric===modelData.key
                    Accessible.name: modelData.title+" "+amount.text
                    Accessible.checked: selected
                    onClicked: page.metric=modelData.key
                    background: Rectangle {
                        color: card.selected ? Theme.shade : card.hovered ? Theme.hover : Theme.paper
                        radius:14; border.color:card.selected || card.visualFocus ? Theme.accent : Theme.line
                    }
                    contentItem: Column {
                        padding:18; spacing:7
                        Type { text:card.modelData.title; leadingIcon:card.modelData.icon; color:card.selected?Theme.accent:Theme.muted }
                        Type {
                            id:amount; size:28; strong:true; width:card.width-36
                            fontSizeMode:Text.HorizontalFit; minimumPixelSize:17
                            text:card.modelData.key==="seconds" ? page.duration(page.totals.seconds) : page.number(page.totals[card.modelData.key])
                        }
                    }
                }
            }
        }
        Panel {
            RowLayout {
                Layout.fillWidth:true
                Type { size:17; strong:true; text:page.metric==="words"?"Daily words":page.metric==="count"?"Daily dictations":"Daily speaking time" }
                Item { Layout.fillWidth:true }
                Type { color:Theme.muted; text:page.label(page.series[0])+" – "+page.label(page.series[page.span-1]); visible:!!page.series.length }
            }
            Item {
                id: plot
                Layout.fillWidth:true; implicitHeight:174
                readonly property int selected: hover.hovered ? Math.min(page.span-1,Math.max(0,Math.floor(hover.point.position.x/width*page.span))) : -1
                HoverHandler { id:hover }
                Repeater {
                    model: 3
                    Rectangle {
                        required property int index
                        width:plot.width; height:1; y:plot.height*index/2; color:Theme.line
                    }
                }
                Row {
                    anchors.fill:parent
                    Repeater {
                        model:page.series
                        Item {
                            id: bar
                            required property int index
                            required property var modelData
                            width:plot.width/page.span; height:plot.height
                            Accessible.role:Accessible.StaticText
                            Accessible.name:page.label(modelData)+" "+page.value(modelData[page.metric])
                            Rectangle {
                                anchors.bottom:parent.bottom; anchors.horizontalCenter:parent.horizontalCenter
                                width:Math.min(48,parent.width*.72)
                                height:Math.max(2,plot.height*bar.modelData[page.metric]/Math.max(1,page.totals.peak))
                                radius:Math.min(5,width/2)
                                color:bar.modelData[page.metric] ? Theme.accent : Theme.line
                                opacity:plot.selected<0 ? (bar.modelData===page.totals.best?1:.78) : plot.selected===bar.index ? 1 : .45
                                Behavior on height { enabled:Theme.animate; NumberAnimation { duration:150; easing.type:Easing.OutCubic } }
                            }
                        }
                    }
                }
                Type { anchors.centerIn:parent; visible:!page.totals.count && !!page.report.days; text:"No saved dictations in this period"; color:Theme.muted }
            }
            Item {
                Layout.fillWidth:true; implicitHeight:18
                Repeater {
                    model:page.series.length ? (page.span===7 ? 7 : 5) : 0
                    Type {
                        required property int index
                        readonly property int bucket:Math.round(index*(page.span-1)/(page.span===7?6:4))
                        x: Math.max(0, Math.min(plot.width-width, (bucket+.5)*plot.width/page.span-width/2))
                        size:12; color:Theme.muted
                        text:page.label(page.series[bucket])
                    }
                }
            }
            Type {
                Layout.fillWidth:true
                readonly property var day:plot.selected>=0 ? page.series[plot.selected] : page.totals.best
                color:Theme.accent; strong:true
                text:day ? (plot.selected<0?"Peak day    ":"")+page.label(day)+"    ·    "+page.number(day.words)+" words    ·    "+page.number(day.count)+" dictations    ·    "+page.duration(day.seconds) : "Choose a metric above to change the chart"
            }
        }
        Panel {
            RowLayout {
                Layout.fillWidth:true
                Repeater {
                    model:[["Active days",page.totals.active+" / "+page.span],["Longest streak",page.totals.streak+(page.totals.streak===1?" day":" days")],
                           ["Words per dictation",page.totals.count ? page.number(page.totals.words/page.totals.count) : "—"]]
                    Column {
                        required property var modelData
                        Layout.fillWidth:true; Layout.preferredWidth:1; spacing:5
                        Type { text:parent.modelData[0]; color:Theme.muted; size:13 }
                        Type { text:parent.modelData[1]; size:20; strong:true }
                    }
                }
            }
        }
        Info { Layout.fillWidth:true; text:"Based on completed dictations with saved text on this device, including imports. Speaking time uses available durations." }
        Panel {
            visible:!!page.report.provider
            RowLayout {
                Layout.fillWidth:true
                Type { strong:true; Layout.fillWidth:true; text:"Share work stats with "+(page.report.domain || "") }
                Toggle {
                    Accessible.name:"Share work stats"; enabled:!page.saving
                    checked:page.report.sharing===true
                    onClicked:{
                        page.saving=true
                        page.host.call("stats.sharing",{enabled:!page.report.sharing,provider:page.report.provider},
                            ()=>{page.saving=false;page.refresh()},()=>{page.saving=false;page.refresh()})
                    }
                }
            }
            Info { Layout.fillWidth:true; text:"Send word count and duration after each new work dictation with saved text. No transcript, audio or personal dictations are sent. Requires a stats-enabled organization service." }
        }
    }
}
