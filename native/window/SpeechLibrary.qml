pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "LibraryPage.mjs" as Pages

Item {
    id: panel
    required property var host
    property bool partial: false
    property var rows: []
    property var selected: null
    property var pages: [Pages.offsets()]
    property var nextPage: null
    property bool loading: false
    property bool detached: false
    property int version: 0
    property int fileRevision: 0
    property bool deferred: false
    property string filter: ""
    property var present: ({})
    readonly property var sources: Pages.sources(host.config)
    readonly property var filters: sources.filter(s => present[s.id] || s.id === filter)
    readonly property string query: search.text.trim()
    readonly property bool dirty: !!detail.item?.dirty
    readonly property bool locked: !!detail.item?.saving || !!detail.item?.loading
    onDirtyChanged: resumeRefresh()
    onLockedChanged: resumeRefresh()
    function resumeRefresh() {
        if (!locked && deferred && !dirty && !detached) {
            deferred=false
            updateList.restart()
        }
    }

    function same(a,b) {
        return !!a && !!b && a.source===b.source && a.id===b.id && a.scope===b.scope
    }
    function allowed(source) {
        return sources.some(s=>s.id===source)
    }
    function remember() {
        host.libraryState = {query:search.text, filter, pages, pos:resultList.contentY, selected,
                             present, sources:sources.map(s=>s.id).join(":")}
    }
    function open(item) {
        if (selected && selected.source!=="history" && (!item || item.source==="history"))
            host.call("workbench.detach")
        detail.active=false
        selected=item
        detail.active=true
        resultList.currentIndex=rows.findIndex(row=>same(row,item))
    }
    function navigate(action) {
        if (locked) return
        if (dirty) host.ask("Discard edits","Leave without saving your changes?",action,true)
        else action()
    }
    function activate(item) {
        if (item && !same(item,selected)) navigate(()=>open(item))
    }
    function create(source) {
        if (allowed(source)) navigate(()=>open({source,id:""}))
    }
    function dismissForm() { navigate(()=>panel.open(panel.rows[0] || null)) }
    function refresh(keep=true, restore=false) {
        const start=pages[pages.length-1]
        const token=++version
        const keys=sources.filter(s=>!filter || s.id===filter)
        const results={}
        const found=Object.assign({},present)
        let incomplete=false
        loading=true
        function receive(source,items) {
            if (panel.detached || token!==panel.version) return
            results[source]=items
            if (!query && !start[source] && !incomplete) found[source]=items.length>0
            if (Object.keys(results).length!==keys.length) return
            const result=Pages.mergePage(start,results)
            if (!incomplete) panel.present=found
            if (!incomplete && !result.rows.length && panel.pages.length>1) {
                panel.pages=panel.pages.slice(0,-1)
                panel.refresh(keep)
                return
            }
            if (!incomplete && !query && filter && !found[filter]) {
                panel.filter=""
                panel.pages=[Pages.offsets()]
                panel.refresh(keep)
                return
            }
            const oldPos=restore ? panel.host.libraryState.pos || 0 : keep ? resultList.contentY : 0
            panel.partial=incomplete
            if (JSON.stringify(panel.rows)!==JSON.stringify(result.rows)) panel.rows=result.rows
            panel.nextPage=result.next
            panel.loading=false
            const index=result.rows.findIndex(r=>panel.same(r,panel.selected))
            const retain=keep && panel.selected && (!panel.selected.id || index>=0 ||
                         restore || incomplete || panel.pages.length>1)
            panel.deferred=panel.dirty || panel.locked
            if (!panel.dirty && !panel.locked && !retain) {
                const first=result.rows[0] || null
                if (!panel.same(first,panel.selected) || !detail.active) panel.open(first)
            } else if (retain && index>=0 && !panel.dirty && !panel.locked &&
                       detail.item) {
                detail.item.refreshRow(result.rows[index])
            }
            resultList.currentIndex=panel.rows.findIndex(row=>panel.same(row,panel.selected))
            resultList.forceLayout()
            resultList.contentY=keep ? oldPos : resultList.originY
            resultList.returnToBounds()
        }
        for (const {id} of keys) {
            const args={offset:start[id],search:query}
            const action=id==="shared" ? "workbench.library" : id==="history" ? "history.page" : "workbench.libraryFiles"
            if (id==="shared") args.action="list"
            else if (id==="history") args.limit=50
            else args.kind=id
            host.call(action,args,items=>receive(id,items),()=>{incomplete=true;receive(id,[])},true)
        }
    }
    function reset() {
        delay.stop()
        pages=[Pages.offsets()]
        refresh(false)
    }
    function page(back) {
        if (loading || locked) return
        navigate(()=>{
            // An accepted discard must unload the editor before refresh checks dirty.
            if (panel.dirty) panel.open(null)
            panel.pages=back ? panel.pages.slice(0,-1) : panel.pages.concat([panel.nextPage])
            panel.refresh(false)
        })
    }
    Component.onCompleted: {
        host.bridge.watchLibrary(!!host.config.featureFiles || !!host.config.featureYouTube, !!host.config.featureShared)
        const saved=host.libraryState
        const match=saved.sources===sources.map(s=>s.id).join(":")
        if (match) {
            pages=saved.pages
            filter=saved.filter
            present=saved.present
        }
        search.text=saved.query || ""
        const initial=host.opening || saved.selected
        if (initial && allowed(initial.source)) open(initial)
        refresh(true,!!initial)
    }
    Component.onDestruction: {
        detached=true
        if (host) {
            if (host.bridge) host.bridge.watchLibrary(false,false)
            host.call("workbench.detach")
        }
    }
    Connections {
        target:panel.host.bridge
        function onLibraryChanged(filesChanged) {
            if (filesChanged) panel.fileRevision++
            if (!updateList.running) updateList.start()
        }
    }
    Connections {
        target:panel.host
        function onRefreshHistory() { updateList.restart() }
        function onJobUpdate(data) { if (!updateList.running) updateList.start() }
        function onActiveChanged() { if (panel.host.active) updateList.restart() }
    }
    Timer { id: delay; interval: 155; onTriggered: panel.reset() }
    Timer { id: updateList; interval: 180; onTriggered: if (!delay.running) panel.refresh() }
    Shortcut { sequences:[StandardKey.Find]; onActivated:{search.forceActiveFocus();search.selectAll()} }
    RowLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            color: Theme.paper
            Layout.preferredWidth: Math.min(336,Math.max(255,panel.width*.31))
            Layout.fillHeight: true
            Rectangle { anchors.right: parent.right; height: parent.height; width: 1; color: Theme.line }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 13
                spacing: 8
                RowLayout {
                    spacing: 2
                    Layout.fillWidth:true
                    Field {
                        id: search
                        Layout.fillWidth:true
                        Layout.minimumWidth:100
                        leftPadding:32; rightPadding:28
                        placeholderText: "Search"
                        Accessible.name: "Search transcripts"
                        maximumLength: 256
                        enabled: !panel.locked && !panel.dirty
                        onTextEdited: { panel.version++; panel.loading=true; delay.restart() }
                        Keys.onReturnPressed: if (!panel.loading && panel.rows.length) panel.activate(panel.rows[Math.max(0,resultList.currentIndex)])
                        Keys.onDownPressed:resultList.forceActiveFocus()
                        Glyph { name:"search"; width:16; x:9; anchors.verticalCenter:parent.verticalCenter }
                        Tap {
                            visible: !!search.text; compact:true; tip:"Clear search"; glyph:"close"
                            anchors.right:parent.right; anchors.verticalCenter:parent.verticalCenter
                            kind:"quiet"; onClicked:{search.clear();panel.reset()}
                        }
                    }
                    Tap { compact:true; kind:"quiet"; glyph:"back"; tip:"Previous page"; enabled:!panel.loading && !panel.locked && panel.pages.length>1; onClicked:panel.page(true) }
                    Tap { compact:true; kind:"quiet"; glyph:"next"; tip:"Next page"; enabled:!panel.loading && !panel.locked && !!panel.nextPage; onClicked:panel.page(false) }
                }
                Choice {
                    Layout.fillWidth:true
                    visible:panel.filters.length>1 || !!panel.filter
                    model:["All transcripts"].concat(panel.filters.map(s=>s.label))
                    currentIndex:panel.filters.findIndex(s=>s.id===panel.filter)+1
                    enabled:!panel.dirty && !panel.locked
                    onActivated:i=>{ panel.filter=i?panel.filters[i-1].id:""; panel.reset() }
                }
                Info { visible:panel.partial; Layout.fillWidth:true; color:Theme.warn; text:"Some sources are unavailable." }
                ListView {
                    id:resultList
                    Component.onCompleted: {
                        if ("acceptedButtons" in resultList) resultList["acceptedButtons"]=Qt.NoButton
                    }
                    Layout.fillHeight:true
                    Layout.fillWidth:true
                    clip:true
                    model:panel.rows
                    spacing:3
                    Keys.onReturnPressed:if (currentItem && !panel.loading) panel.activate(panel.rows[currentIndex])
                    ScrollBar.vertical: ScrollBar {}
                    delegate:ItemDelegate {
                        id:cell
                        required property var modelData
                        width:resultList.width
                        height:69
                        padding:10
                        hoverEnabled:true
                        highlighted:panel.same(panel.selected,modelData)
                        readonly property string category: ({meeting:"Meeting",voice:"Voice message",file:"File",dictation:"Dictation"})[modelData.workflow] || modelData.workflow || "Shared"
                        readonly property string title:(modelData.title || "Untitled").replace(/\s+/g," ")
                        readonly property string stateText: modelData.status && modelData.status!=="completed" ? modelData.status : ""
                        Accessible.name:title + ", " + category
                        background:Rectangle {
                            radius:9
                            color:cell.highlighted ? Theme.shade : cell.hovered ? Theme.hover : "transparent"
                            border.width:cell.visualFocus || (resultList.activeFocus && cell.ListView.isCurrentItem) ? 2 : 0
                            border.color:Theme.accent
                        }
                        contentItem:ColumnLayout {
                            spacing:4
                            Type { Layout.fillWidth:true; text:cell.title; strong:true; color:cell.highlighted ? Theme.accent : Theme.ink }
                            RowLayout {
                                Type { Layout.fillWidth:true; size:12; color:Theme.muted
                                    text:(panel.filters.length>1 ? cell.category+" · " : "") + Theme.date(cell.modelData.started) }
                                Type { text:cell.stateText; color:cell.stateText==="failed" ? Theme.red : Theme.warn; size:12 }
                            }
                        }
                        enabled:!panel.locked && !panel.loading
                        onClicked:panel.activate(modelData)
                    }
                    Info {
                        anchors.centerIn:parent; visible:!resultList.count
                        text:panel.loading ? "Loading…" : panel.query ? "No matches" : "No transcripts yet"
                    }
                }
            }
        }
        Loader {
            id:detail
            Layout.fillWidth:true
            Layout.fillHeight:true
            active:false
            sourceComponent:panel.selected?.source==="shared" ? shared : !panel.selected || panel.selected.source==="history" ? dictation : job
        }
    }
    Component { id:dictation; History { host:panel.host; workspace:panel } }
    Component { id:job; Transcribe { host:panel.host; workspace:panel } }
    Component { id:shared; SharedDetail { host:panel.host; workspace:panel } }
}
