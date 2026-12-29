pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "LibraryPage.mjs" as Pages

Item {
    id: panel
    objectName: "speechLibrary"
    required property var host
    property bool partial: false
    ListModel { id: entries }
    readonly property int rowCount: entries.count
    property bool updatesAvailable: false
    function rowAt(index) { return index>=0 && index<entries.count ? entries.get(index).record : null }
    function indexOf(item) {
        if (item) for (let i=0; i<entries.count; ++i)
            if (same(rowAt(i),item)) return i
        return -1
    }
    function replaceRows(fresh) {
        // Only replace changed rows. Keep the same delegates, keyboard focus
        // and scroll momentum when a job or watcher sends another update.
        for (let i=0; i<fresh.length; ++i) {
            const record=fresh[i]
            if (i>=entries.count) entries.append({record})
            else {
                const old=rowAt(i)
                if (Object.keys(old).length!==Object.keys(record).length ||
                    Object.keys(record).some(k=>record[k]!==old[k])) entries.set(i,{record})
            }
        }
        if (entries.count>fresh.length) entries.remove(fresh.length,entries.count-fresh.length)
    }
    property var selected: null
    property bool appending: false
    property bool reloadPending: false
    property var nextPage: null
    property bool loading: false
    property bool detached: false
    property int version: 0
    property int fileRevision: 0
    property bool deferred: false
    property var criteria: ({})
    readonly property var sources: Pages.sources(host.config)
    readonly property string sourceKeys: sources.map(s=>s.id).join(":")
    property bool initialized: false
    onSourceKeysChanged: {
        if (!initialized || detached) return
        // Ignore replies for sources that have just been removed from policy.
        ++version
        nextPage=null
        loading=appending=reloadPending=false
        watchSources()
        if (selected && !allowed(selected.source) && !dirty && !locked) open(null)
        for (let i=entries.count-1; i>=0; --i)
            if (!allowed(rowAt(i).source)) entries.remove(i)
        if (filters.sources?.some(id=>!allowed(id)))
            criteria=Object.assign({},criteria,{sources:filters.sources.filter(id=>allowed(id))})
        if (!minimized) reset()
    }
    readonly property var filters: Pages.criteria(criteria).values || {}
    readonly property int filterCount: Object.keys(filters).length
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
        host.libraryState = {query:search.text, criteria, count:rowCount, pos:resultList.contentY-resultList.originY, selected,
                             sources:sourceKeys}
    }
    function open(item) {
        if (selected && selected.source!=="history" && (!item || item.source==="history"))
            host.call("workbench.detach")
        const reuse=detail.active && (!selected || selected.source==="history") && (!item || item.source==="history")
        if (!reuse) detail.active=false
        selected=item ? {id:item.id,source:item.source,scope:item.scope} : null
        if (reuse) detail.item.selectEntry(item?.id || "")
        else detail.active=true
        resultList.currentIndex=indexOf(item)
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
    function dismissForm() { navigate(()=>panel.open(panel.rowAt(0))) }
    function refresh(keep=true, restore=false, more=false) {
        // Finish an in-flight fetch before reloading on a file watcher or job event.
        if (keep && (loading || appending)) { if (!more) reloadPending=true; return }
        if (more && !nextPage) return
        const token=++version
        const keys=sources.filter(s=>!filters.sources?.length || filters.sources.includes(s.id))
        const fresh=[]
        const need=more ? Pages.batch :
            restore ? host.libraryState.count || 0 : keep ? Math.min(rowCount,3*Pages.batch) : 0
        let incomplete=false
        loading=!more
        appending=more
        function finish(next) {
            const pos=restore ? panel.host.libraryState.pos || 0 : keep ? resultList.contentY-resultList.originY : 0
            const oldIndex=Math.max(0,Math.floor(pos/72))
            panel.partial=incomplete
            panel.nextPage=incomplete ? null : next
            if (more) {
                for (const record of fresh) entries.append({record})
            } else {
                panel.updatesAvailable=false
                const anchor=panel.rowAt(oldIndex)
                const moved=keep && !restore && pos>0 && anchor ? fresh.findIndex(r=>panel.same(r,anchor)) : -1
                const index=fresh.findIndex(r=>panel.same(r,panel.selected))
                const retain=keep && panel.selected && (!panel.selected.id || index>=0 || restore || incomplete ||
                    (next && panel.indexOf(panel.selected)>=fresh.length))
                panel.replaceRows(fresh)
                panel.deferred=panel.dirty || panel.locked
                if (!panel.dirty && !panel.locked && !retain) {
                    const first=fresh[0] || null
                    if (!panel.same(first,panel.selected) || !detail.active) panel.open(first)
                } else if (retain && index>=0 && !panel.dirty && !panel.locked && detail.item) {
                    detail.item.refreshRow(fresh[index])
                }
                resultList.currentIndex=panel.indexOf(panel.selected)
                resultList.forceLayout()
                resultList.contentY=resultList.originY+pos+(moved>=0?(moved-oldIndex)*72:0)
                resultList.returnToBounds()
            }
            panel.loading=panel.appending=false
            if (panel.reloadPending) { panel.reloadPending=false; updateList.restart() }
        }
        function load(state) {
            if (!panel || panel.detached || token!==panel.version) return
            const results={}
            const needed=Pages.requests(keys,state)
            function merge() {
                const result=Pages.mergePage(state,results)
                fresh.push(...result.rows)
                if (!incomplete && result.next && fresh.length<need) {
                    Qt.callLater(()=>load(result.next))
                    return
                }
                finish(result.next)
            }
            if (!needed.length) { merge(); return }
            function receive(id,items) {
                if (!panel || panel.detached || token!==panel.version) return
                // Native replies are QVariantLists, which are array-like in Qt.
                if (typeof items?.length!=="number") { incomplete=true; items=[] }
                results[id]=Array.from(items)
                if (Object.keys(results).length===needed.length) merge()
            }
            for (const {id} of needed) {
                const args={feed:true,before:state[id]?.before,search:panel.query,filters:panel.filters}
                if (id!=="history" && panel.filters.showArchived) {
                    args.filters=Object.assign({},panel.filters)
                    delete args.filters.showArchived
                }
                const action=id==="shared" ? "workbench.library" : id==="history" ? "history.page" :
                             id==="meeting" ? "meeting.list" : "workbench.libraryFiles"
                if (id==="shared") args.action="list"
                else if (id!=="history") args.kind=id
                panel.host.call(action,args,items=>receive(id,items),()=>receive(id,null),true)
            }
        }
        load(more ? nextPage : {})
    }
    function reset() {
        delay.stop()
        nextPage=null
        reloadPending=false
        refresh(false)
    }
    readonly property bool minimized: !visible || host?.visibility === Window.Minimized
    onVisibleChanged: {
        if (!visible && selected?.source==="history") detail.item?.leave()
        if (visible && selected && !allowed(selected.source)) open(null)
    }
    function watchSources() {
        host.bridge.watchLibrary(!minimized && (!!host.config.featureFiles || !!host.config.featureYouTube),
                                 !minimized && !!host.config.featureShared)
    }
    Component.onCompleted: {
        watchSources()
        const saved=host.libraryState
        const match=saved.sources===sourceKeys
        if (match) criteria=saved.criteria || {}
        search.text=saved.query || ""
        const initial=host.opening || saved.selected
        if (initial && allowed(initial.source)) open(initial)
        initialized=true
        refresh(true,match && !host.opening && !!initial)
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
        function onActiveChanged() { if (panel.host.active && !panel.minimized) updateList.restart() }
    }
    onMinimizedChanged: {
        if (detached || !host?.bridge) return
        watchSources()
        if (minimized) updateList.stop()
        else updateList.restart()
    }
    LibraryFilter {
        id:filterDialog; sources:panel.sources; profiles:panel.host.config.profiles || []
        saved:panel.criteria
        onApply:data=>{ panel.criteria=data; panel.reset() }
    }
    Timer {
        id:prefetch
        interval:32
        // Arm once on entering the last screenful. Restarting on every
        // frame would delay fetching until the gesture comes to a stop.
        readonly property bool ready: !!panel.nextPage && !panel.loading && !panel.appending &&
            !panel.minimized && !panel.detached && !delay.running && resultList.nearEnd
        onReadyChanged: if (ready) start(); else stop()
        onTriggered: if (ready) panel.refresh(true,false,true)
    }
    Timer { id: delay; interval: 155; onTriggered: panel.reset() }
    Timer {
        id: updateList; interval: 180
        onTriggered: {
            if (delay.running || panel.minimized) return
            if (panel.rowCount>3*Pages.batch && resultList.contentY-resultList.originY>72*Pages.batch) {
                // The cursor still points to the right older page. Avoid
                // fetching all earlier pages again behind an active reader.
                panel.updatesAvailable=true
                if (panel.selected?.id && !panel.dirty && !panel.locked)
                    detail.item?.refreshRow({id:panel.selected.id,scope:panel.selected.scope,revision:"refresh"})
            } else panel.refresh()
        }
    }
    Shortcut { enabled:panel.visible; sequences:[StandardKey.Find]; onActivated:{search.forceActiveFocus();search.selectAll()} }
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
                        objectName: "librarySearch"
                        Layout.fillWidth:true
                        Layout.minimumWidth:100
                        leftPadding:32; rightPadding:28
                        placeholderText: "Search"
                        Accessible.name: "Search transcripts"
                        maximumLength: 256
                        enabled: !panel.locked && !panel.dirty
                        onTextEdited: { panel.version++; panel.appending=false; panel.loading=true; delay.restart() }
                        Keys.onReturnPressed: if (!delay.running && panel.rowCount) panel.activate(panel.rowAt(Math.max(0,resultList.currentIndex)))
                        Keys.onDownPressed:resultList.forceActiveFocus()
                        Glyph { name:"search"; width:16; x:9; anchors.verticalCenter:parent.verticalCenter }
                        Tap {
                            visible: !!search.text; compact:true; tip:"Clear search"; glyph:"close"
                            anchors.right:parent.right; anchors.verticalCenter:parent.verticalCenter
                            kind:"quiet"; onClicked:{search.clear();panel.reset()}
                        }
                    }
                    Tap {
                        kind:panel.filterCount?"active":"quiet"; glyph:"filter"; tip:"Filter transcripts"
                        enabled:!panel.dirty && !panel.locked
                        onClicked:filterDialog.open()
                    }
                }
                RowLayout {
                    visible:!!panel.filterCount
                    Layout.fillWidth:true
                    Type {
                        text:panel.filterCount===1 ? "1 filter active" : panel.filterCount+" filters active"
                        color:Theme.accent; size:13; strong:true; Layout.fillWidth:true
                    }
                    Tap { glyph:"close"; compact:true; kind:"quiet"; tip:"Clear filters"; enabled:!panel.dirty && !panel.locked
                        onClicked:{ panel.criteria={}; panel.reset() } }
                }
                Info { visible:panel.partial; Layout.fillWidth:true; color:Theme.warn; text:"Some sources are unavailable." }
                Tap {
                    visible:panel.updatesAvailable; Layout.fillWidth:true; compact:true
                    kind:"active"; glyph:"refresh-cw"; text:"Refresh from top"
                    enabled:!panel.dirty && !panel.locked
                    onClicked:panel.reset()
                }
                ListView {
                    id:resultList
                    objectName:"libraryRows"
                    Component.onCompleted: {
                        if ("acceptedButtons" in resultList) resultList["acceptedButtons"]=Qt.NoButton
                    }
                    Layout.fillHeight:true
                    Layout.fillWidth:true
                    clip:true
                    model:entries
                    reuseItems:true
                    readonly property bool nearEnd: contentY+height+Math.max(432,height)>=originY+contentHeight
                    onAtYBeginningChanged: if (panel.updatesAvailable && atYBeginning) updateList.restart()
                    footer: Item {
                        width:resultList.width; height:panel.appending?34:0
                        Info { anchors.centerIn:parent; visible:panel.appending; text:"Loading more…" }
                    }
                    spacing:3
                    Keys.onReturnPressed:if (currentItem && !delay.running) panel.activate(panel.rowAt(currentIndex))
                    ScrollBar.vertical: ScrollBar {}
                    delegate:ItemDelegate {
                        id:cell
                        required property var record
                        width:resultList.width
                        height:69
                        padding:10
                        hoverEnabled:true
                        highlighted:panel.same(panel.selected,record)
                        readonly property string category: record.importedMode==="meeting" ? "Meeting" : ({meeting:"Meeting",voice:"Voice message",file:"File",dictation:"Dictation"})[record.workflow] || record.workflow || "Shared"
                        readonly property bool paused: record.source==="history" && panel.host.blocked?.id===record.id
                        readonly property string title:record.source==="history" && record.title===record.status && !record.preview ?
                            "Dictation" : (record.title || "Untitled").replace(/\s+/g," ")
                        readonly property string stateText: paused ? "Paused" : record.status && record.status!=="completed" ? record.status : ""
                        readonly property string stats: {
                            const bits=[]
                            if (record.seconds>0) bits.push(Theme.duration(record.seconds))
                            if (record.words>0) bits.push(record.words+" "+(record.words===1?"word":"words"))
                            bits.push(Theme.date(record.started))
                            return bits.join(" · ")
                        }
                        readonly property string badge:record.archived?"archive":record.importedMode==="meeting"?"meeting":panel.sources.find(s=>s.id===record.source)?.icon || "shared"
                        Accessible.name:(record.archived?"Archived, ":"") + title + ", " + category + ", " + stats + " " + stateText
                        background:Rectangle {
                            radius:9
                            color:cell.highlighted ? Theme.shade : cell.hovered ? Theme.hover : "transparent"
                            border.width:cell.visualFocus || (resultList.activeFocus && cell.ListView.isCurrentItem) ? 2 : 0
                            border.color:Theme.accent
                        }
                        contentItem:ColumnLayout {
                            spacing:4
                            RowLayout {
                                spacing:6
                                Glyph { name:cell.badge; implicitWidth:16; color:cell.highlighted ? Theme.accent : Theme.muted }
                                Type { Layout.fillWidth:true; text:cell.title; strong:true; color:cell.highlighted ? Theme.accent : Theme.ink }
                                Type { text:cell.stateText; visible:!!text; color:cell.stateText==="failed" ? Theme.red : Theme.warn; size:12 }
                            }
                            Type { Layout.fillWidth:true; size:12; color:Theme.muted; text:cell.stats }
                        }
                        enabled:!panel.locked && !delay.running
                        onClicked:panel.activate(record)
                    }
                    Info {
                        anchors.centerIn:parent; visible:!resultList.count
                        text:panel.loading ? "Loading…" : panel.query || panel.filterCount ? "No matches" : "No transcripts yet"
                    }
                }
            }
        }
        Loader {
            id:detail
            Layout.fillWidth:true
            Layout.fillHeight:true
            active:false
            sourceComponent:panel.selected?.source==="meeting" ? meeting : panel.selected?.source==="shared" ? shared : !panel.selected || panel.selected.source==="history" ? dictation : job
        }
    }
    Component { id:dictation; History { host:panel.host; workspace:panel } }
    Component { id:meeting; MeetingDetail { host:panel.host; workspace:panel } }
    Component { id:job; Transcribe { host:panel.host; workspace:panel } }
    Component { id:shared; SharedDetail { host:panel.host; workspace:panel } }
}
