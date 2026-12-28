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
    property int wpm: 50
    property bool editedSpeed: false
    readonly property bool saved: metric==="saved"
    readonly property bool reliable: metric==="reliability"
    readonly property bool latency: metric==="latency"
    readonly property var timings: report.latency || {}
    readonly property var stages: timings.rows || []
    readonly property var waitStages: ["Finish recording","Transcription","Cleanup and text processing",
                                       "Delivery queue","Insertion to dispatch","After paste"]
        .map(name=>stages.find(row=>row.label===name)).filter(Boolean)
    readonly property var waitTotal: stages.find(row=>row.label==="Stop to paste dispatch")
        || stages.find(row=>row.label==="Stop to copy") || stages.find(row=>row.label==="Stop to text ready")
    readonly property real longest: waitStages.reduce((max,row)=>Math.max(max,row.p95),1)
    property bool details: false
    function slow(row) { return row.count>=20 && row.p95>=1000 && row.p95>=2*row.p50 }
    readonly property var series: (report.days || []).map(day=>Object.assign({},day,{
        saved:day.timedCount ? day.timedWords*60/page.wpm-day.seconds : 0
    }))
    function milliseconds(ms) {
        return ms>=1000 ? (ms/1000).toFixed(2)+" s" : ms<1 ? "<1 ms" : Math.round(ms)+" ms"
    }
    readonly property int span: series.length
    readonly property bool billing: metric==="cost" || metric==="tokens"
    readonly property var tabs: ["Words","Dictations","Speaking time","Saved","Latency","Reliability","Models","Tokens","Cost"]
    readonly property var keys: ["words","count","seconds","saved","latency","reliability","models","tokens","cost"]
    readonly property var totals: {
        let t = {peak:0,low:0,best:null}
        for (const key of ["count","words","seconds","saved","timedCount","timedWords","tokens","cost","estimated","estimate","calls","withTokens","withCost","input","output","withInput","withOutput"])
            t[key]=series.reduce((sum,day)=>sum+(day[key] || 0),0)
        for (const day of series) {
            if (day[metric]>t.peak) { t.peak=day[metric]; t.best=day }
            if (day[metric]<t.low) t.low=day[metric]
        }
        return t
    }
    property bool lookupKolboo: false
    readonly property bool noUsage: billing && !!report.days && !(metric==="tokens" ? totals.withTokens : totals.withCost+totals.estimated)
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
        if (saved) return !row.timedCount ? "—" : (Math.round(row.saved)<0?"−":"")+duration(Math.abs(row.saved))
        if (metric==="cost") return row.estimated || row.withCost ? (row.estimated ? "≈ " : "")+money(row.cost) : "—"
        if (metric==="tokens") return row.withTokens ? number(row.tokens) : "—"
        return metric==="seconds" ? duration(row.seconds) : number(row[metric])
    }
    function refresh() {
        const id=++generation
        host.call("history.stats",Object.assign({},filters,{lookupKolboo}),data=>{if (generation===id) {
            if (!editedSpeed) wpm=data.wpm || 50
            report=data
            error=""
        }},
                  reason=>{if (generation===id) error=reason},true)
    }
    function select(options) { filters=options; refresh() }
    Component.onCompleted: refresh()
    Connections { target: page.host; function onRefreshHistory() { reload.restart() } }
    Timer { id: reload; interval: 450; onTriggered: page.refresh() }
    Timer { interval: 60000; repeat:true; running: page.visible
        onTriggered: if (page.report.today && page.report.today!==Qt.formatDate(new Date(),"yyyy-MM-dd")) page.refresh()
    }
    component Section: ColumnLayout {
        id: section
        property string title: ""
        objectName:title
        Layout.fillWidth:true
        Layout.topMargin:6
        spacing:14
        Type { visible:!!text; text:section.title; strong:true; size:17 }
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
            background:Item {}
            Repeater {
                model:page.tabs
                TabButton {
                    id:tab
                    required property string modelData
                    required property int index
                    text:modelData; height:navigation.availableHeight; hoverEnabled:true
                    leftInset:2; rightInset:2
                    onCheckedChanged: if (checked) page.metric=page.keys[index]
                    contentItem:Type { text:tab.text; fontSizeMode:Text.HorizontalFit; minimumPixelSize:10; strong:tab.checked; color:tab.checked?Theme.accent:Theme.muted; horizontalAlignment:Text.AlignHCenter }
                    background:Rectangle {
                        radius:9
                        color:tab.checked ? Theme.shade : tab.hovered || tab.visualFocus ? Theme.hover : "transparent"
                        Behavior on color { enabled:Theme.animate; ColorAnimation { duration:90 } }
                    }
                }
            }
        }
        Info { visible:!!page.error || !page.report.days; text:page.error || "Reading your history…" }
        Section {
            visible:page.noUsage && !page.error
            title:page.metric==="tokens" ? "No saved token counts" : "No cost data"
            Info {
                Layout.fillWidth:true
                text:!page.totals.count ? "No saved dictations match these filters." :
                     !page.totals.calls ? "No tracked responses match these filters. Older dictations and Kolboo imports have no usage records." :
                     page.metric==="tokens" ? "Kol tracked "+page.totals.calls+" responses without token counts. "+
                         (page.totals.estimated ? "GPT-Transcribe is priced by audio minute. See Cost for the estimate." :
                         "Some speech models report only audio duration.") :
                         "No prices were saved for these responses and Kol has no matching rate."
            }
            RowLayout {
                visible:page.metric==="tokens" && page.totals.seconds>0
                Layout.fillWidth:true
                Type { text:"Recorded audio with known duration"; Layout.fillWidth:true }
                Type { strong:true; text:page.duration(page.totals.seconds) }
                Tap { compact:true; visible:page.totals.estimated+page.totals.withCost>0
                    text:"View cost"; onClicked:navigation.currentIndex=page.keys.indexOf("cost") }
            }
        }
        Section {
            visible:page.saved
            RowLayout {
                Layout.fillWidth:true
                Type { text:"Typing speed"; strong:true; Layout.fillWidth:true }
                Field {
                    id:speed
                    objectName:"typingSpeed"
                    Accessible.name:"Typing speed in words per minute"
                    implicitWidth:75
                    text:String(page.wpm)
                    maximumLength:3
                    inputMethodHints:Qt.ImhDigitsOnly
                    validator:IntValidator { bottom:1; top:999 }
                    onTextEdited: {
                        if (!acceptableInput) return
                        page.editedSpeed=true
                        page.wpm=Number(text)
                        page.host.call("stats.typingSpeed",{wpm:page.wpm},()=>{},reason=>page.error=reason,true)
                    }
                    onActiveFocusChanged: if (!activeFocus) text=Qt.binding(()=>String(page.wpm))
                }
                Type { text:"WPM"; color:Theme.muted }
            }
            Info {
                Layout.fillWidth:true
                text:page.totals.timedCount ?
                    "Estimated typing time ("+page.number(page.totals.timedWords)+" words ÷ "+page.wpm+" WPM) minus "+
                    page.duration(page.totals.seconds)+" of speaking. Negative values mean typing may have been faster." :
                    "No dictations with a known duration match these filters. Record a dictation or widen the date range."
            }
            Info {
                Layout.fillWidth:true
                visible:page.totals.timedCount<page.totals.count
                text:page.totals.timedCount+" of "+page.totals.count+" included. Entries without a duration, including some imports, are excluded from both times."
            }
        }
        Section {
            id: reliability
            visible:page.reliable
            readonly property var dataSet:page.report.reliability || {}
            readonly property int count:dataSet.count || 0
            function ratio(a,b) { return b ? Math.round(100*(a || 0)/b)+"%" : "—" }
            title:count ? page.number(count)+(count===1?" dictation tracked":" dictations tracked") : "No reliability data yet"
            Info {
                Layout.fillWidth:true
                text:reliability.count ?
                    "Each dictation counts once, including retries. First try means Kol finished without a failure or manual intervention." :
                    "Record a new dictation or change your filters. Older versions, imports, microphone tests and canceled recordings have no results."
            }
            GridLayout {
                visible:reliability.count>0; Layout.fillWidth:true
                columns:page.width>=740 ? 4 : 2; columnSpacing:16; rowSpacing:16
                Repeater {
                    model:[
                        ["First try","firstTry","count"],
                        ["Eventually completed","completed","count"],
                        ["Auto retry recovered","autoRecovered","autoRetry"],
                        ["Needed help","manual","count"]
                    ]
                    ColumnLayout {
                        id:kpi
                        required property var modelData
                        Layout.fillWidth:true; Layout.preferredWidth:1
                        spacing:4
                        Type { text:kpi.modelData[0]; strong:true; Layout.fillWidth:true; wrapMode:Text.Wrap }
                        Type { size:28; color:Theme.accent; strong:true
                            text:reliability.ratio(reliability.dataSet[kpi.modelData[1]],reliability.dataSet[kpi.modelData[2]]) }
                        Info { text:reliability.dataSet[kpi.modelData[2]] ? (reliability.dataSet[kpi.modelData[1]] || 0)+" of "+reliability.dataSet[kpi.modelData[2]] : "No retries" }
                    }
                }
            }
            Type { visible:reliability.count>0; text:"First try over time"; strong:true }
            Row {
                id:trend
                visible:reliability.count>0
                Layout.fillWidth:true; Layout.preferredHeight:72
                spacing:Math.min(5,width / (Math.max(page.span,1)*3))
                Repeater {
                    model:page.reliable ? page.series : []
                    Rectangle {
                        id:column
                        required property var modelData
                        readonly property var r:modelData.reliability || {}
                        width:Math.max(1,(trend.width+trend.spacing)/Math.max(1,page.span)-trend.spacing)
                        height:trend.height; color:r.count ? Theme.red : Theme.shade
                        radius:Math.min(4,width/2); clip:true
                        readonly property string hint:page.label(modelData.date)+(modelData.date===modelData.end?"":" – "+page.label(modelData.end))+
                            (r.count ? "   "+(r.firstTry || 0)+" of "+r.count+" on first try" : "   No data")
                        Accessible.name:hint
                        Rectangle {
                            anchors.bottom:parent.bottom
                            width:parent.width; height:column.r.count ? parent.height*(column.r.firstTry || 0)/column.r.count : 0
                            color:Theme.accent; radius:column.radius
                        }
                        HoverHandler { id:inspectDay; onHoveredChanged: if (hovered) trendLabel.inspected=column.hint; else if (trendLabel.inspected===column.hint) trendLabel.inspected="" }
                    }
                }
            }
            Info { id:trendLabel; visible:reliability.count>0; property string inspected:""; Layout.fillWidth:true
                text:trendLabel.inspected || "Red shows the share that needed a retry or failed. Gray means no data." }
            GridLayout {
                Layout.fillWidth:true; columns:page.width>=740?2:1; columnSpacing:36; rowSpacing:18
                visible:reliability.count>0
                Repeater {
                    model:[
                        ["Failures by stage",[["Microphone","microphoneFailed"],["Transcription","speechFailed"],["Cleanup","cleanupFailed"],
                            ["Screenshot","screenshotFailed"],["Paste","pasteFailed"],["Blocked input","blocked"],["Copy","copyFailed"],
                            ["Enter","enterFailed"],["Interrupted","interrupted"]]],
                        ["Results and recovery",[["Transcribed","transcribed"],["Paste sent","dispatched"],["Paste verified","verified"],
                            ["Sent without confirmation","unconfirmed"],["Copied","copied"],["Saved to History only","historyOnly"],
                            ["Recovered manually","manualRecovered"],["Recovered from History","historyRecovered"]]]
                    ]
                    ColumnLayout {
                        id:detail
                        required property var modelData
                        Layout.fillWidth:true; Layout.preferredWidth:1; Layout.alignment:Qt.AlignTop; spacing:9
                        Type { text:detail.modelData[0]; strong:true; size:16 }
                        Repeater {
                            model:detail.modelData[1]
                            RowLayout {
                                id:outcomeRow
                                required property var modelData
                                Layout.fillWidth:true
                                Type { objectName:text; text:outcomeRow.modelData[0]; Layout.fillWidth:true; wrapMode:Text.Wrap }
                                Type { text:page.number(reliability.dataSet[outcomeRow.modelData[1]] || 0); strong:true }
                            }
                        }
                    }
                }
            }
            Info { Layout.fillWidth:true; visible:reliability.count>0
                text:"Failures include recovered attempts. Sending paste does not guarantee the receiving app inserted the text. Some apps cannot confirm it. Counts are kept locally even when Save text is off." }
        }
        Section {
            visible:page.latency
            title:page.timings.count ? page.timings.count+(page.timings.count===1?" timed dictation":" timed dictations") : "No timing data yet"
            Info {
                Layout.fillWidth:true
                visible:!page.timings.count
                text:"Record a dictation with Save text enabled or change your filters. Older recordings and imports have no timings."
            }
            RowLayout {
                Layout.fillWidth:true
                visible:!!page.waitTotal
                Type { size:31; strong:true; text:page.waitTotal ? page.milliseconds(page.waitTotal.p50) : "" }
                Type { Layout.fillWidth:true; color:Theme.muted
                    text:(page.waitTotal?.count>1 ? "median  ·  " : "")+(page.waitTotal?.label || "") }
                Type { visible:page.waitTotal?.count>1; strong:true; size:20
                    color:page.waitTotal && page.slow(page.waitTotal) ? Theme.red : Theme.accent
                    text:page.waitTotal ? "P95   "+page.milliseconds(page.waitTotal.p95) : "" }
            }
            RowLayout {
                Layout.fillWidth:true; visible:page.waitStages.length>0
                Type { Layout.fillWidth:true; strong:true; text:"Where the time went" }
                Cell { text:"Samples"; color:Theme.muted }
                Cell { text:page.timings.count>1?"Median":"Time"; color:Theme.muted }
                Cell { visible:page.timings.count>1; text:"P95"; color:Theme.muted }
            }
            Repeater {
                model:page.latency ? page.waitStages : []
                RowLayout {
                    id:phase
                    required property var modelData
                    readonly property color tone:page.slow(modelData) ? Theme.red : Theme.accent
                    Layout.fillWidth:true
                    Type { Layout.preferredWidth:Math.min(220,layout.width*.26); wrapMode:Text.Wrap; text:phase.modelData.label }
                    Rectangle {
                        Layout.fillWidth:true; implicitHeight:10; radius:5; color:Theme.line
                        Rectangle { height:parent.height; radius:5; color:phase.tone; opacity:.4
                            width:parent.width*phase.modelData.p95/page.longest }
                        Rectangle { height:parent.height; radius:5; color:phase.tone
                            width:parent.width*phase.modelData.p50/page.longest }
                    }
                    Cell { text:page.number(phase.modelData.count); color:Theme.muted }
                    Cell { text:page.milliseconds(phase.modelData.p50); strong:true }
                    Cell { visible:page.timings.count>1; text:page.milliseconds(phase.modelData.p95); color:phase.tone }
                }
            }
            Info {
                Layout.fillWidth:true; visible:!!page.timings.count
                text:"Dispatch is when Kol sends the input. The destination may display it later."+
                     (page.timings.count>1 ? " Solid bars show the median. Lighter bars extend to P95." : "")+
                     (page.timings.count>1 && page.timings.count<20 ? " With fewer than 20 samples, P95 is the slowest result." : "")+
                     (page.stages.some(row=>page.slow(row)) ? " Red marks P95 waits of at least one second and twice the median across 20 or more samples." : "")
            }
            RowLayout {
                Layout.fillWidth:true; visible:!!page.timings.comparison?.length
                Type { Layout.fillWidth:true; strong:true; text:"Single vs. parallel requests" }
                Cell { text:"Samples"; color:Theme.muted }
                Cell { text:"Median"; color:Theme.muted }
                Cell { text:"P95"; color:Theme.muted }
            }
            Repeater {
                model:page.latency ? page.timings.comparison || [] : []
                RowLayout {
                    id:comparison
                    required property var modelData
                    Layout.fillWidth:true
                    Type { Layout.fillWidth:true; text:comparison.modelData.label }
                    Cell { text:page.number(comparison.modelData.count); color:Theme.muted }
                    Cell { text:page.milliseconds(comparison.modelData.p50) }
                    Cell { text:page.milliseconds(comparison.modelData.p95); strong:true; color:Theme.accent }
                }
            }
            Info {
                Layout.fillWidth:true; visible:!!page.timings.comparison?.length
                text:"Compare similar recording lengths and models. Speech includes retries and excludes live audio. Both parallel requests may be billed, even when only the winner reports usage."
            }
            Tap {
                visible:!!page.timings.count; compact:true
                text:page.details ? "Hide stage details" : "Show stage details"
                onClicked:page.details=!page.details
            }
            RowLayout {
                visible:page.details && !!page.timings.count
                Layout.fillWidth:true
                Type { Layout.fillWidth:true; strong:true; text:"Stage" }
                Cell { text:"Samples"; color:Theme.muted }
                Cell { text:"P50"; color:Theme.muted }
                Cell { text:"P95"; color:Theme.muted }
            }
            Repeater {
                model:page.latency && page.details ? page.stages : []
                RowLayout {
                    id:stage
                    required property var modelData
                    Layout.fillWidth:true
                    Type { Layout.fillWidth:true; Layout.preferredWidth:1; wrapMode:Text.Wrap; text:stage.modelData.label }
                    Cell { text:page.number(stage.modelData.count); color:Theme.muted }
                    Cell { text:page.milliseconds(stage.modelData.p50) }
                    Cell { text:page.milliseconds(stage.modelData.p95); color:page.slow(stage.modelData)?Theme.red:Theme.accent; strong:true }
                }
            }
            Info {
                Layout.fillWidth:true; visible:page.details && !!page.timings.count
                text:"Detailed stages overlap. Speech and cleanup count individual requests, including retries and chunks. Automatic retries: "+(page.timings.retries || 0)+". Timings stay on this device."
            }
        }
        Section {
            visible:!page.latency && !page.reliable && (!page.saved || page.totals.timedCount>0) && page.metric!=="models" && !page.noUsage
            RowLayout {
                Layout.fillWidth:true
                Type { objectName:"metricTotal"; size:31; strong:true; text:page.value(page.totals) }
                Type { Layout.fillWidth:true; color:Theme.muted; text:["words","dictations","speaking time","estimated time saved","","","","reported tokens",page.totals.estimated?"estimated cost (USD)":"reported cost (USD)"][navigation.currentIndex] || "" }
                Type { color:Theme.muted; text:page.label(page.series[0]?.date)+" – "+page.label(page.series[page.span-1]?.end); visible:!!page.series.length }
            }
            Info { visible:page.billing; Layout.fillWidth:true
                text:page.metric==="cost" && page.totals.estimated ?
                    page.money(page.totals.estimate)+" estimated for "+page.totals.estimated+
                    " GPT-Transcribe "+(page.totals.estimated===1?"recording":"recordings")+" at $0.0045/min. "+
                    (page.totals.withCost ? page.money(page.totals.cost-page.totals.estimate)+" in reported charges. " : "")+
                    "Estimates cover one pass. Extra parallel requests and other unpriced calls are excluded." :
                    (page.metric==="tokens" ? page.totals.withTokens : page.totals.withCost)+" of "+page.totals.calls+
                     " tracked model responses reported "+(page.metric==="tokens"?"tokens":"cost")+". Only winning responses count for parallel requests. Older entries and unreported usage are excluded." }
            Item {
                id: plot
                Layout.fillWidth:true; implicitHeight:174
                readonly property real scaleFactor:height/(page.totals.peak-page.totals.low || 1)
                readonly property real zeroLine:height+page.totals.low*scaleFactor
                Rectangle { width:parent.width; height:1; y:plot.zeroLine; color:Theme.muted; visible:page.totals.low<0 }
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
                                readonly property real amount:bar.modelData[page.metric] || 0
                                anchors.horizontalCenter:parent.horizontalCenter
                                y:plot.zeroLine-(amount>=0 ? height : 0)
                                width:Math.min(48,parent.width*.72)
                                height:amount===0 ? 0 : Math.max(2,Math.abs(amount)*plot.scaleFactor)
                                radius:Math.min(5,width/2)
                                color:amount<0 ? Theme.warn : amount ? Theme.accent : Theme.line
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
                      "    ·    "+page.value(day)+" "+(page.saved || page.metric==="seconds" || page.metric==="cost" ? "" : page.metric) :
                      page.billing?"No reported "+page.metric+" for this period":""
            }
        }
        Section {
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
                Cell { color:Theme.muted; text:page.metric==="tokens"?"Output":page.metric==="cost"?"Reported":"Words" }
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
            Info { visible:page.billing; Layout.fillWidth:true; text:"A dash means no data was saved. Totals can be partial. Check your provider for billing." }
        }
        Section {
            visible:!page.billing && !page.saved && !page.latency && !page.reliable && page.metric!=="models"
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
        Info { Layout.fillWidth:true; visible:!page.latency && !page.reliable; text:"Based on completed dictations with saved text on this device, including imports. Speaking time uses available durations." }
        Section {
            visible:!!page.report.provider
            RowLayout {
                Layout.fillWidth:true
                Type { strong:true; Layout.fillWidth:true; text:"Share work stats and device health with "+(page.report.domain || "") }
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
            Info { Layout.fillWidth:true; text:"Share your work account ID if enabled, a random installation ID, version, setup health and daily work totals by model, including failures and timing. No audio, text, keys, computer name or personal dictations. Error reports have a separate switch." }
        }
    }
}
