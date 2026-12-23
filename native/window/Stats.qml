pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScroll {
    id: page
    required property var host
    property var report: ({})
    property var filters: ({days:30})
    property string metric: "words"
    property bool saving: false
    property string error: ""
    property int generation: 0
    readonly property bool popupOpen: filterDialog.visible
    readonly property var series: report.days || []
    readonly property int span: series.length
    readonly property bool billing: metric==="cost" || metric==="tokens"
    readonly property var tabs: ["Words","Dictations","Speaking time","Models","Tokens","Cost"]
    readonly property var keys: ["words","count","seconds","models","tokens","cost"]
    readonly property var totals: {
        let t = {peak:0,best:null}
        for (const key of ["count","words","seconds","tokens","cost","calls","withTokens","withCost","input","output","withInput","withOutput"])
            t[key]=series.reduce((sum,day)=>sum+(day[key] || 0),0)
        for (const day of series)
            if (day[metric]>t.peak) { t.peak=day[metric]; t.best=day }
        return t
    }
    property bool lookupKolboo: false
    readonly property bool noUsage: billing && !!report.days && !(metric==="tokens" ? totals.withTokens : totals.withCost)
    readonly property int modelCount: new Set(modelRows.map(row=>row.model).filter(name=>name && name!=="Unknown model (Kolboo)")).size
    readonly property var modelRows: (report.models || []).slice().sort((a,b)=>billing ?
        b[metric]-a[metric] : b.count-a.count || b.calls-a.calls)
    readonly property string rangeName: filters.days===0 ? "All time" : filters.days===-1 ? filters.from+" – "+filters.to :
                                        filters.days===1 ? "Today" : filters.days+" days"
    readonly property string applied: [filters.model,filters.source ? filterDialog.sources[filters.source] : "",
                                        filters.length ? filterDialog.lengths[filters.length] : "",filters.week ? filterDialog.weeks[filters.week] : ""].filter(Boolean).join("  ·  ")
    function number(value) { return Number(value).toLocaleString(Qt.locale(),"f",0) }
    function duration(seconds) {
        const n=Math.round(seconds)
        return n>=3600 ? Math.floor(n/3600)+"h "+Math.floor(n%3600/60)+"m" :
               n>=60 ? Math.floor(n/60)+"m "+n%60+"s" : n+"s"
    }
    function label(date) {
        return date ? Qt.formatDate(new Date(date+"T12:00:00"),series[0]?.date?.slice(0,4)!==series[span-1]?.end?.slice(0,4)?"MMM d yy":"MMM d") : ""
    }
    function money(n) { return n>0 && n<.0001 ? "< $0.0001" : "$"+n.toFixed(n<1?4:2) }
    function value(row) {
        if (metric==="cost") return row.withCost ? money(row.cost) : "—"
        if (metric==="tokens") return row.withTokens ? number(row.tokens) : "—"
        return metric==="seconds" ? duration(row.seconds) : number(row[metric])
    }
    function refresh() {
        const id=++generation
        host.call("history.stats",Object.assign({},filters,{lookupKolboo}),data=>{if (generation===id) {report=data;error=""}},
                  reason=>{if (generation===id) error=reason},true)
    }
    function select(options) { filters=options; refresh() }
    Component.onCompleted: refresh()
    Connections { target: page.host; function onRefreshHistory() { reload.restart() } }
    Timer { id: reload; interval: 450; onTriggered: page.refresh() }
    Timer { interval: 60000; repeat:true; running: page.visible
        onTriggered: if (page.report.today && page.report.today!==Qt.formatDate(new Date(),"yyyy-MM-dd")) page.refresh()
    }
    component Cell: Type { Layout.preferredWidth:100; horizontalAlignment:Text.AlignRight }
    StatsFilter {
        id:filterDialog; saved:page.filters; models:page.report.choices || []
        onApply: options=>page.select(options)
    }
    clip:true
    contentWidth:availableWidth
    contentHeight:layout.implicitHeight+56
    ColumnLayout {
        id:layout
        width:Math.min(1000,page.availableWidth-48)
        x:(page.availableWidth-width)/2
        y:24; spacing:16
        RowLayout {
            Layout.fillWidth:true
            Type { text:"Dictation stats"; size:25; strong:true; Layout.fillWidth:true }
            Repeater {
                model:[7,30,90,0]
                Tap {
                    required property int modelData
                    compact:true; text:modelData ? modelData+" days" : "All time"
                    kind:page.filters.days===modelData ? "active" : "quiet"
                    onClicked: page.select(Object.assign({},page.filters,{days:modelData,from:"",to:""}))
                }
            }
            Tap { glyph:"filter"; tip:"Filter stats"; kind:page.applied || ![0,7,30,90].includes(page.filters.days)?"active":"normal"
                onClicked:filterDialog.open() }
        }
        RowLayout {
            visible:!!page.applied || ![0,7,30,90].includes(page.filters.days)
            Type { Layout.fillWidth:true; color:Theme.accent; text:[page.rangeName,page.applied].filter(Boolean).join("  ·  ") }
            Tap { text:"Clear filters"; compact:true; kind:"quiet"; onClicked:page.select({days:30}) }
        }
        TabBar {
            id:navigation; Layout.fillWidth:true; spacing:0; implicitHeight:42
            padding:0
            background:Item {
                z:2
                Rectangle {width:parent.width;height:1;anchors.bottom:parent.bottom;color:Theme.line}
                Rectangle {
                    anchors.bottom:parent.bottom; height:3; radius:1.5; color:Theme.accent
                    width:parent.width/page.tabs.length
                    x:navigation.currentIndex*width
                }
            }
            Repeater {
                model:page.tabs
                TabButton {
                    id:tab
                    required property string modelData
                    required property int index
                    text:modelData; height:42
                    onCheckedChanged: if (checked) page.metric=page.keys[index]
                    contentItem:Type { text:tab.text; strong:tab.checked; color:tab.checked?Theme.accent:Theme.muted; horizontalAlignment:Text.AlignHCenter }
                    background:Rectangle {
                        color:tab.hovered || tab.visualFocus ? Theme.hover : "transparent"
                    }
                }
            }
        }
        Info { visible:!!page.error || !page.report.days; text:page.error || "Reading your history…" }
        Panel {
            visible:page.noUsage && !page.error
            title:page.metric==="tokens" ? "No token data" : "No cost data"
            Info {
                Layout.fillWidth:true
                text:!page.totals.count ? "No saved dictations match these filters." :
                     !page.totals.calls ? "No tracked responses match these filters. Older dictations and Kolboo imports have no usage records." :
                     "The provider did not report "+page.metric+" for the selected responses."
            }
        }
        Panel {
            visible:page.metric!=="models" && !page.noUsage
            RowLayout {
                Layout.fillWidth:true
                Type { size:31; strong:true; text:page.value(page.totals) }
                Type { Layout.fillWidth:true; color:Theme.muted; text:["words","dictations","speaking time","","reported tokens","reported cost (USD)"][navigation.currentIndex] || "" }
                Type { color:Theme.muted; text:page.label(page.series[0]?.date)+" – "+page.label(page.series[page.span-1]?.end); visible:!!page.series.length }
            }
            Info { visible:page.billing; Layout.fillWidth:true
                text:(page.metric==="tokens" ? page.totals.withTokens : page.totals.withCost)+" of "+page.totals.calls+
                     " tracked model responses reported "+(page.metric==="tokens"?"tokens":"cost")+". Older entries and unreported usage are excluded." }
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
                            Accessible.name:page.label(modelData.date)+" "+page.value(modelData)
                            Rectangle {
                                anchors.bottom:parent.bottom; anchors.horizontalCenter:parent.horizontalCenter
                                width:Math.min(48,parent.width*.72)
                                height:Math.max(2,plot.height*(bar.modelData[page.metric] || 0)/(page.totals.peak || 1))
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
                    model:Math.min(page.span,page.span===7 ? 7 : 5)
                    Type {
                        required property int index
                        readonly property int bucket:Math.round(index*(page.span-1)/Math.max(1,Math.min(page.span,page.span===7?7:5)-1))
                        x: Math.max(0, Math.min(plot.width-width, (bucket+.5)*plot.width/page.span-width/2))
                        size:12; color:Theme.muted
                        text:page.label(page.series[bucket]?.date)
                    }
                }
            }
            Type {
                Layout.fillWidth:true
                readonly property var day:plot.selected>=0 ? page.series[plot.selected] : page.totals.best
                color:Theme.accent; strong:true
                text:day ? (plot.selected<0?"Peak    ":"")+page.label(day.date)+(day.date!==day.end?" – "+page.label(day.end):"")+
                      "    ·    "+page.value(day)+" "+(page.metric==="seconds" || page.metric==="cost" ? "" : page.metric) :
                      page.billing?"No reported "+page.metric+" for this period":""
            }
        }
        Panel {
            visible:page.metric==="models" || (page.billing && !page.noUsage)
            title:page.metric==="models" ? page.modelCount+" known "+(page.modelCount===1?"model":"models") : "By model"

            RowLayout {
                Layout.fillWidth:true
                visible:page.metric==="models" && (page.lookupKolboo || (page.report.choices || []).includes("Unknown model (Kolboo)"))
                Info {
                    Layout.fillWidth:true
                    text:page.lookupKolboo ? "Using available model names from local Kolboo history for this view." :
                        "Some imports lack model names. Look them up in local Kolboo history without changing saved dictations."
                }
                Tap {
                    compact:true; text:page.lookupKolboo ? "Stop lookup" : "Look up models"
                    onClicked: {
                        page.lookupKolboo=!page.lookupKolboo
                        page.select(Object.assign({},page.filters,{model:""}))
                    }
                }
            }
            RowLayout {
                Layout.fillWidth:true
                Type { Layout.fillWidth:true; color:Theme.muted; text:"Model" }
                Cell { color:Theme.muted; text:page.metric==="tokens"?"Input":page.metric==="cost"?"Responses":"Dictations" }
                Cell { color:Theme.muted; text:page.metric==="tokens"?"Output":page.metric==="cost"?"Priced":"Words" }
                Cell { color:Theme.muted; text:page.metric==="tokens"?"Tokens":page.metric==="cost"?"USD":"Time" }
            }
            Repeater {
                model:page.metric==="models" || page.billing ? page.modelRows : []
                RowLayout {
                    id:line
                    required property var modelData
                    readonly property var item:modelData
                    Layout.fillWidth:true
                    ColumnLayout {
                        Layout.fillWidth:true; Layout.preferredWidth:1; spacing:3
                        Type { Layout.fillWidth:true; strong:true; text:line.item.model || "Unknown model" }
                        Type { color:Theme.muted; size:12; text:line.item.cleanup?"Cleanup  ·  "+line.item.calls+" responses":"Speech" }
                    }
                    Cell { text:page.metric==="tokens" ? (line.item.withInput?page.number(line.item.input):"—") :
                               page.metric==="cost" ? page.number(line.item.calls) : line.item.cleanup?"—":page.number(line.item.count) }
                    Cell { text:page.metric==="tokens" ? (line.item.withOutput?page.number(line.item.output):"—") :
                               page.metric==="cost" ? page.number(line.item.withCost) : line.item.cleanup?"—":page.number(line.item.words) }
                    Cell { color:Theme.accent; strong:true; text:page.billing?page.value(line.item):line.item.cleanup || !line.item.seconds?"—":page.duration(line.item.seconds) }
                }
            }
            Info { visible:!page.modelRows.length; text:"No models match these filters." }
            Info { visible:page.billing; Layout.fillWidth:true; text:"A dash means the provider did not report this value. Totals can be partial. Check your provider for billing." }
        }
        Panel {
            visible:!page.billing && page.metric!=="models"
            RowLayout {
                Layout.fillWidth:true
                Repeater {
                    model:[["Active days",(page.report.active||0)+" / "+(page.report.span||0)],["Longest streak",(page.report.streak||0)+(page.report.streak===1?" day":" days")],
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
