import QtQuick
import QtQuick.Controls
import QtTest
import "../window"

Item {
    id: fixture
    width: 1060
    height: 720
    property int visibility: Window.Windowed
    property var config: ({
        provider:"openai",model:"test",cleanupProvider:"openai",cleanupModel:"rewrite",
        keepText:true,featureCleanup:true,featureFiles:true,featureShared:true,featureYouTube:false
    })
    property var models: [{provider:"openai",id:"test"}]
    property var keys: ({})
    property var status: ({})
    property var checkedKeys: ({})
    property var input: ({})
    property var selectedMic: null
    property var blocked: null
    property var opening: null
    property var libraryState: ({})
    property var rows: []
    property var pending: null
    property var confirm: null
    property string question: ""
    property var doc: null
    property string content:"initial file"
    property string runName:"First"
    property bool optionalGet:false
    property string savedCopy:""
    property var bridge: QtObject {
        signal libraryChanged(bool filesChanged)
        signal waveformReady(string url, var data)
        property var watching: []
        function waveformFor(url) {}
        function watchLibrary(files,shared) { watching=[files,shared] }
        function fitsEdit(text) { return text.length < 300 }
        function pretty(value) { return JSON.stringify(value) }
    }
    signal refreshHistory()
    signal jobUpdate(var data)
    property bool active:true
    property int pageRequests:0
    signal profileSaved()
    function ask(label,message,action,destructive=false) { question=message; confirm=action }
    function flash(message) {}
    function copy(text) { savedCopy=text }
    function exportAs(name,text) { savedCopy=text }
    function call(action,params,done,failed,quiet) {
        if (action==="workbench.detach") return
        if (action==="history.page") {
            pageRequests++
            done(rows.filter(r=>(!r.archived || params.filters.showArchived) && (!params.before || r.created<params.before.started)).slice(0,50))
        }
        else if (action==="history.get") {
            optionalGet=params.optional
            done(rows.find(r=>r.id===params.id) || {})
        }
        else if (action==="workbench.libraryFiles") done([])
        else if (action==="workbench.init") done({jobs:[],models:[],settings:{}})
        else if (action==="workbench.detail") done({run:{id:params.id,status:"completed",name:runName,model:"test",provider:"openai",settings:{}},
            source:{kind:"local",title:"Review"},content,revision:1,progress:{fraction:1},locked:false})
        else if (action==="workbench.completed") done(["team","archive"].map((folder,i)=>({
            id:i===0?"run":"other",sourceTitle:"Review.wav",name:"Review",model:"test",locator:"/"+folder+"/Review.wav"
        })))
        else if (action==="workbench.library" && params.action==="list") done([])
        else if (action==="workbench.library" && params.action==="get") done(doc)
        else pending={action,params,done,failed}
    }
    property var fileJobs:[]
    Loader {
        id:view
        active:false
        anchors.fill:parent
        sourceComponent:SpeechLibrary { host:fixture }
    }
    TestCase {
        name:"TranscriptEditors"
        when:windowShown
        function find(item,match) {
            if (match(item)) return item
            for (const child of item.children) {
                const result=find(child,match)
                if (result) return result
            }
            return null
        }
        function control(label) {
            const c=find(view,item=>item instanceof Tap && item.visible && (item.text===label || item.tip===label))
            verify(c!==null,"Missing "+label)
            return c
        }
        function init() {
            fixture.pending=null
            fixture.confirm=null
            fixture.blocked=null
            fixture.savedCopy=""
            fixture.content="initial file"
            fixture.runName="First"
            fixture.optionalGet=false
            fixture.libraryState={}
            fixture.rows=Array.from({length:45},(_,i)=>({
                id:"entry-"+i,created:50000-i,status:"completed",keepAudio:0,keepText:1,
                raw:"raw "+i,text:"text "+i,preview:"text "+i,model:"test",provider:"openai"
            }))
            view.active=true
            tryVerify(()=>view.item?.selected?.id==="entry-0")
        }
        function cleanup() { view.active=false }
        function test_copyBesideEdit() {
            const edit=control("Edit"), copy=control("Copy")
            tryVerify(()=>copy.x>edit.x+edit.width && copy.y===edit.y)
            compare(copy.parent,edit.parent)
            copy.clicked()
            compare(fixture.savedCopy,"text 0")
        }
        function test_archiveAndRestore() {
            const panel=view.item
            control("Archive dictation").clicked()
            compare(fixture.pending.action,"history.archive")
            verify(fixture.pending.params.archived)
            fixture.rows[0].archived=true
            fixture.pending.done()
            tryVerify(()=>panel.selected?.id==="entry-1")
            panel.criteria={showArchived:true}
            panel.reset()
            tryVerify(()=>panel.selected?.id==="entry-0")
            control("Restore dictation").clicked()
            verify(!fixture.pending.params.archived)
            fixture.rows[0].archived=false
            fixture.pending.done()
            panel.criteria={}
            panel.reset()
            compare(panel.rowAt(0).id,"entry-0")
            verify(control("Archive dictation").enabled)
        }
        function test_minimizedLibrary() {
            compare(fixture.bridge.watching,[true,true])
            fixture.visibility=Window.Minimized
            compare(fixture.bridge.watching,[false,false])
            const requests=fixture.pageRequests
            fixture.refreshHistory()
            wait(260)
            compare(fixture.pageRequests,requests)
            fixture.visibility=Window.Windowed
            compare(fixture.bridge.watching,[true,true])
            tryVerify(()=>fixture.pageRequests > requests)
        }
        function test_cleanupCannotBeLost() {
            const panel=view.item
            const history=find(panel,item=>item instanceof History)
            history.clean()
            fixture.confirm()
            compare(fixture.pending.action,"history.cleanup")
            verify(panel.locked)
            panel.activate(panel.rowAt(1))
            compare(panel.selected.id,"entry-0")
            fixture.pending.done("delayed reply")
            verify(!panel.locked && panel.dirty)
            compare(find(history,item=>item instanceof Area).text,"delayed reply")
            panel.activate(panel.rowAt(1))
            compare(panel.selected.id,"entry-0")
            fixture.confirm()
            compare(panel.selected.id,"entry-1")
        }
        function test_appendKeepsEditUntilSwitch() {
            const panel=view.item
            control("Edit").clicked()
            find(panel,item=>item instanceof Area).text="unsaved"
            verify(panel.dirty)
            panel.refresh(true,false,true)
            tryVerify(()=>panel.rowCount===45)
            verify(panel.dirty)
            compare(panel.selected.id,"entry-0")
            panel.activate(panel.rowAt(40))
            fixture.confirm()
            tryCompare(panel.selected,"id","entry-40")
            verify(!panel.dirty)
            compare(find(panel,item=>item instanceof Area).text,"text 40")
        }
        function test_sourceChangesReplaceOptionalRoles() {
            const panel=view.item
            panel.replaceRows([{id:"a",source:"shared",scope:"first",title:"Shared",words:41}])
            panel.replaceRows([{id:"b",source:"history",title:"Different",status:"capturing"}])
            const row=panel.rowAt(0)
            compare(row.source,"history")
            verify(!row.scope)
            verify(!row.words)
            verify(panel.same(row,{id:"b",source:"history"}))
        }
        function test_prefetchBeforeEnd() {
            const panel=view.item
            const list=find(panel,item=>item instanceof ListView && item.count===40)
            verify(list!==null)
            list.forceLayout()
            const y=list.originY+list.contentHeight-list.height-360
            verify(y>0)
            list.contentY=y
            // Leave room for the user to keep scrolling while older rows arrive.
            tryCompare(panel,"rowCount",45,1000)
            compare(list.contentY,y)
            compare(panel.selected.id,"entry-0")
            compare(panel.rowAt(44).id,"entry-44")
        }
        function test_deepScrollKeepsRowsOnWatcherChange() {
            const panel=view.item
            fixture.rows=Array.from({length:10000},(_,i)=>({
                id:"entry-"+i,created:50000-i,status:"completed",keepAudio:0,keepText:1,
                raw:"word",text:"text "+i,preview:"text "+i,model:"test",provider:"openai"
            }))
            panel.reset()
            for (let page=1; page<20; ++page) panel.refresh(true,false,true)
            compare(panel.rowCount,800)
            compare(panel.rowAt(798).title,"text 798")
            const list=find(panel,item=>item instanceof ListView && item.count===800)
            verify(list!==null)
            list.positionViewAtIndex(605,ListView.Beginning)
            const y=list.contentY
            const before=fixture.pageRequests
            fixture.bridge.libraryChanged(true)
            tryVerify(()=>panel.updatesAvailable)
            compare(fixture.pageRequests,before)
            compare(list.contentY,y)
            fixture.rows[0].preview="revised"
            control("Refresh from top").clicked()
            tryCompare(panel,"rowCount",40)
            compare(panel.rowAt(0).title,"revised")
            verify(!panel.updatesAvailable)
        }
        function test_delayedHistoryEdit() {
            control("Edit").clicked()
            const editor=find(view,item=>item instanceof Area)
            editor.text="revised"
            control("Save").clicked()
            verify(view.item.locked && editor.readOnly)
            fixture.pending.failed()
            verify(!view.item.locked && !editor.readOnly)
            compare(editor.text,"revised")
            control("Save").clicked()
            fixture.rows[0].text=fixture.pending.params.text
            fixture.rows[0].preview=fixture.pending.params.text
            fixture.pending.done()
            verify(!view.item.dirty && editor.readOnly)
            compare(editor.text,"revised")
        }
        function test_canceledRecording() {
            fixture.rows=[{id:"entry-0",created:50000,status:"completed",keepText:0,keepAudio:1,
                           audio:"file:///sample.wav",bytes:32000,model:"",provider:"",text:""}]
            fixture.refreshHistory()
            const history=find(view,item=>item instanceof History)
            tryVerify(()=>history.audioOnly)
            compare(history.shown,"")
            verify(!find(view,item=>item instanceof Tap && item.visible && item.text==="Copy"))
            control("Transcribe").click()
            compare(fixture.pending.action,"history.retranscribe")
            compare(fixture.pending.params.id,"entry-0")
        }
        function test_retentionAndPausedOriginal() {
            const history=find(view,item=>item instanceof History)
            fixture.blocked={issue:"Cleanup",id:"entry-0"}
            fixture.rows=[Object.assign({},fixture.rows[0],{status:"cleaning",text:"original",raw:"original"})]
            fixture.refreshHistory()
            compare(history.shown,"original")
            verify(history.paused)
            fixture.blocked=null
            fixture.rows=[Object.assign({},fixture.rows[0],{status:"completed",keepText:0,keepAudio:1,text:"",raw:null,preview:null})]
            fixture.refreshHistory()
            compare(history.shown,"")
            verify(!find(view,item=>item instanceof Tap && item.visible && item.text==="Copy"))
            fixture.rows=[]
            fixture.refreshHistory()
            tryVerify(()=>!view.item.selected)
        }
        function openRun() {
            view.item.open({source:"file",id:"run"})
            const run=find(view,item=>item instanceof RunDetail)
            verify(run)
            return run
        }
        function test_expiredSelectionOnRestore() {
            view.active=false
            fixture.libraryState={selected:{source:"history",id:"expired"}}
            view.active=true
            tryVerify(()=>view.item?.selected?.id==="entry-0")
            verify(fixture.optionalGet)
        }
        function test_longGeneratedName() {
            fixture.runName="02 - "+"lengthy title ".repeat(14)
            const run=openRun()
            verify(!run.dirty)
            control("Options").clicked()
            verify(find(run,item=>item instanceof Field && item.text===fixture.runName)!==null)
        }
        function test_runNameDiscard() {
            const run=openRun()
            control("Options").clicked()
            const name=find(run,item=>item instanceof Field && item.text==="First")
            name.text="replacement"
            verify(view.item.dirty)
            view.item.activate(view.item.rowAt(1))
            compare(view.item.selected.id,"run")
            fixture.confirm()
            compare(view.item.selected.id,"entry-1")
        }
        function test_compareIdentifiesBothCopies() {
            openRun()
            control("Compare").clicked()
            const page=find(view,item=>item instanceof Compare)
            verify(page)
            compare(page.choices.length,2)
            verify(page.label(page.choices[0])!==page.label(page.choices[1]))
            verify(!page.label({name:"Old run",model:"test",id:"a"}).includes("undefined"))
            page.pick(1,"other","")
            page.online=true
            page.compare()
            verify(fixture.question.includes("/team/Review.wav"))
            verify(fixture.question.includes("/archive/Review.wav"))
            verify(fixture.question.includes("OpenAI") && fixture.question.includes("gpt-6-luna"))
            verify(fixture.pending===null)
            fixture.confirm()
            compare(fixture.pending.action,"workbench.compare")
            compare(fixture.pending.params.left,"run")
            compare(fixture.pending.params.right,"other")
            verify(view.item.locked)
            fixture.pending.failed()
            verify(!view.item.locked)
        }
        function test_delayedFileEdit() {
            const run=openRun()
            control("Edit TXT").clicked()
            const editor=find(run,item=>item instanceof Area)
            editor.text="file revision"
            control("Save").clicked()
            verify(view.item.locked && editor.readOnly)
            fixture.pending.failed()
            verify(!view.item.locked && !editor.readOnly)
            editor.text="x".repeat(350)
            verify(!control("Save").enabled)
            control("Save text as…").clicked()
            compare(fixture.savedCopy,editor.text)
            editor.text="save again"
            control("Save").clicked()
            fixture.content=fixture.pending.params.content
            fixture.pending.done()
            tryVerify(()=>!view.item.locked)
            compare(find(view,item=>item instanceof Area).text,"save again")
        }
        function test_titleOnlySaveWithLargePassage() {
            const part={kind:"speech",seq:1,text:"x".repeat(350)}
            fixture.doc={scope:"second",revision:1,record:{id:"shared",title:"Meeting"},parts:[part]}
            view.item.open({source:"shared",id:"shared",scope:"second"})
            const shared=find(view,item=>item instanceof SharedDetail)
            shared.choose(part)
            verify(shared.oversized)
            find(shared,item=>item instanceof Field && item.text==="Meeting").text="New title"
            verify(shared.canSave)
            control("Save").clicked()
            compare(fixture.pending.params.title,"New title")
            verify(fixture.pending.params.text===undefined)
            verify(fixture.pending.params.seq===undefined)
            fixture.pending.failed()
            verify(!shared.saving && shared.dirty)
        }
        function test_largeReadOnlyAndMedia() {
            fixture.content="x".repeat(350)
            const run=openRun()
            verify(run.oversized)
            verify(!find(run,item=>item instanceof Tap && item.visible && item.tip==="Edit TXT"))
            verify(control("Copy transcript").enabled)
            const part={kind:"audio",file:"file",suffix:"wav",seq:1,text:"Recording"}
            fixture.doc={scope:"second",revision:1,preview:true,total:1,record:{id:"shared",title:"Meeting"},parts:[part]}
            view.item.open({source:"shared",id:"shared",scope:"second"})
            const shared=find(view,item=>item instanceof SharedDetail)
            verify(shared.preview)
            shared.choose(part)
            verify(control("Save recording").enabled)
            verify(control("Export JSON").enabled)
        }
    }
}
