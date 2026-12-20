pragma ComponentBehavior: Bound
import QtQuick

Item {
    id: bench
    required property var host
    property var models: []
    property var defaults: ({})
    required property var workspace
    readonly property bool youtube: workspace.selected?.source === "youtube"
    property var jobs: []
    property var detail: ({})
    property string mode: ""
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
    function list() { workspace.refresh() }
    function init() {
        action("init", {detailOnly:true, kind:youtube ? "youtube" : "file"}, data => {
            jobs = data.jobs
            host.fileJobs = jobs
            defaults = data.settings
            models = data.models
            if (workspace.selected.id) show(workspace.selected.id)
            else mode = "new"
        })
    }
    function show(id) {
        const token = ++selection
        action("detail", {id}, data => {
            if (token !== selection) return
            if (!workspace.allowed(data.source.kind==="local" ? "file" : "youtube")) {
                workspace.refresh(false)
                return
            }
            workspace.selected={source:data.source.kind==="local"?"file":"youtube",id}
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
                if(page==="new" && bench.mode==="new") bench.mode=""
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
    Component.onCompleted: init()
    Component.onDestruction: {
        detached = true
    }
    Connections {
        target: bench.host
        function onJobUpdate(data) {
            const wasBusy = !!bench.job
            bench.jobs = data.jobs
            if (wasBusy && !bench.job && bench.mode === "detail" && !bench.dirty)
                bench.show(bench.detail.run.id)
        }
    }
    Loader {
        id: content
        anchors.fill:parent
        sourceComponent: bench.mode === "new" ? form : bench.mode === "detail" ? run : bench.mode === "compare" ? compare : null
    }
    Info { visible: !bench.mode; text:"Loading…"; anchors.centerIn:parent }
    Component { id: form; RunForm { work:bench } }
    Component { id: run; RunDetail { work:bench } }
    Component { id: compare; Compare { work:bench } }
}
