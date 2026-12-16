pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: bench
    required property var host
    property var models: []
    property var defaults: ({})
    property var runs: []
    property var jobs: []
    property var sources: []
    property var detail: ({})
    property string filter: ""
    property string mode: ""
    property int count: 0
    property int offset: 0
    property int requestId: 0
    property int selection: 0
    property bool loading: false
    property bool detached: false
    property string compareResult: ""
    property string leftId: ""
    property string rightId: ""
    readonly property var currentPage: content.item
    readonly property bool dirty: !!currentPage?.dirty
    readonly property var job: jobs.find(j => j.id === detail.run?.id)
    function action(name, args, complete=null, fail=null) {
        host.call("workbench." + name, args, data => {
            if (!detached && complete) complete(data)
        }, err => {
            if (!detached && fail) fail(err)
        })
    }
    function list(initial=false, openingId="") {
        const token = ++requestId
        action(initial ? "init" : "list", {offset,search:search.text,sourceId:filter}, data => {
            if (token !== requestId) return
            runs = data.runs
            jobs = data.jobs
            sources = data.sources
            count = data.count
            if (initial) {
                defaults = data.settings
                models = data.models
                mode = "new"
                if (openingId) show(openingId)
            } else if (!runs.length && offset) { offset = 0; list() }
        })
    }
    function show(id) {
        const token = ++selection
        action("detail", {id}, data => {
            if (token !== selection) return
            mode = ""
            detail = data
            mode = "detail"
        })
    }
    function choose(page, id="") {
        function change() {
            bench.selection++
            if (page === "detail") bench.show(id)
            else {
                if (id && page === "compare") {
                    bench.leftId = id
                    bench.rightId = ""
                    bench.compareResult = ""
                }
                bench.mode = page
            }
        }
        if (dirty) host.ask("Discard edits","Leave without saving this draft?",change,true)
        else change()
    }
    function start(id, restart) {
        host.ask(restart ? "Restart" : "Start or resume", restart ?
            "Remove this run’s transcript and checkpoints, then transcribe from scratch? Provider charges may apply." :
            "Send unfinished chunks with this run’s saved settings. Unconfirmed uploads may be billed again.", () => {
            action(restart ? "restart" : "start",{id,confirmed:true},() => { list(); show(id) })
        },restart)
    }
    Component.onCompleted: list(true,host.openingId || "")
    Component.onDestruction: {
        detached = true
        if (host) host.call("workbench.detach")
    }
    Connections {
        target: bench.host
        function onJobUpdate(data) {
            const wasBusy = !!bench.job
            bench.jobs = data.jobs
            if (wasBusy && !bench.job && bench.mode === "detail" && !bench.dirty)
                bench.show(bench.detail.run.id)
            refresh.restart()
        }
    }
    Timer { id: refresh; interval: 140; onTriggered: bench.list() }
    RowLayout {
        anchors.fill: parent; spacing: 0
        Rectangle {
            color: Theme.paper
            Layout.preferredWidth: Math.min(320, Math.max(235,bench.width * .29))
            Layout.fillHeight: true
            Rectangle { anchors.right: parent.right; height: parent.height; width: 1; color: Theme.line }
            ColumnLayout {
                anchors.fill: parent; anchors.margins: 13; spacing: 10
                RowLayout {
                    Layout.fillWidth: true
                    Tap { text: "New"; glyph: "plus"; kind: bench.mode === "new" ? "active" : "normal"; onClicked: bench.choose("new"); enabled: !!bench.models.length }
                    Tap { text: "Compare"; kind: bench.mode === "compare" ? "active" : "quiet"; onClicked: bench.choose("compare"); enabled: !!bench.models.length }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Field {
                        id: search
                        Layout.fillWidth: true; placeholderText: "Find runs"
                        maximumLength: 250
                        enabled: !!bench.models.length
                        onTextChanged: { bench.offset = 0; refresh.restart() }
                    }
                    Tap { glyph: "retry"; tip:"Reload"; onClicked: bench.list(!bench.models.length) }
                }
                Choice {
                    Layout.fillWidth: true
                    model: ["All sources"].concat(bench.sources.map(s => s.title))
                    currentIndex: 1 + bench.sources.findIndex(s => s.id === bench.filter)
                    onActivated: i => { bench.filter = i ? bench.sources[i-1].id : ""; bench.offset = 0; bench.list() }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Type { text: bench.jobs.length ? "Active · " + bench.jobs.length : "Library · " + bench.count; strong: true; Layout.fillWidth: true }
                    Tap {
                        visible: !!bench.jobs.length
                        compact: true; text: "Pause all"; kind: "quiet"
                        onClicked: bench.action("pauseAll",{})
                    }
                }
                ListView {
                    id: active
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(135,contentHeight)
                    visible: count > 0
                    model: bench.jobs
                    clip: true; spacing: 4
                    delegate: ItemDelegate {
                        id: jobItem
                        required property var modelData
                        width: active.width
                        height: 60
                        background: Rectangle { color: Theme.shade; radius: 9 }
                        contentItem: ColumnLayout {
                            Type { text: jobItem.modelData.name; strong:true; Layout.fillWidth:true; size:13; color:Theme.accent }
                            Type { text: jobItem.modelData.message; size:12; color:Theme.muted; Layout.fillWidth:true }
                        }
                        onClicked: bench.choose("detail", jobItem.modelData.id)
                    }
                }
                ListView {
                    id: library
                    Layout.fillWidth: true; Layout.fillHeight: true
                    model: bench.runs
                    clip: true; spacing: 4
                    ScrollIndicator.vertical: ScrollIndicator {}
                    delegate: ItemDelegate {
                        id: runItem
                        required property var modelData
                        readonly property bool selected: bench.mode === "detail" && bench.detail.run?.id === runItem.modelData.id
                        width: library.width; height: 66
                        hoverEnabled:true
                        background: Rectangle {
                            color: runItem.selected ? Theme.shade : runItem.hovered ? Theme.hover : "transparent"
                            radius: 10
                        }
                        contentItem: ColumnLayout {
                            Type { text: runItem.modelData.name; Layout.fillWidth:true; strong:true }
                            Type { text: runItem.modelData.status + "  ·  " + Theme.provider(runItem.modelData.provider); Layout.fillWidth:true; color: runItem.modelData.status === "failed" ? Theme.red : Theme.muted; size:13 }
                        }
                        onClicked: bench.choose("detail",runItem.modelData.id)
                    }
                    Info {
                        width: parent.width - 18; x: 10; y: 6
                        visible: !library.count && !!bench.models.length
                        text: search.text || bench.filter ? "No matching runs" : "Your saved jobs appear here."
                    }
                }
                RowLayout {
                    visible: bench.count > 50
                    Tap { tip: "Newer"; glyph: "back"; compact:true; enabled:bench.offset > 0; onClicked: { bench.offset -= 50; bench.list() } }
                    Type { Layout.fillWidth:true; horizontalAlignment:Text.AlignHCenter; text:(bench.offset+1) + "–" + (bench.offset + bench.runs.length); color:Theme.muted }
                    Tap { tip: "Older"; glyph: "next"; compact:true; enabled:bench.offset + 50 < bench.count; onClicked: { bench.offset += 50; bench.list() } }
                }
            }
        }
        Loader {
            id: content
            Layout.fillHeight: true
            Layout.fillWidth: true
            sourceComponent: bench.mode === "new" ? form : bench.mode === "detail" ? run : bench.mode === "compare" ? compare : null
        }
    }
    Component { id: form; RunForm { work:bench } }
    Component { id: run; RunDetail { work:bench } }
    Component { id: compare; Compare { work:bench } }
}
