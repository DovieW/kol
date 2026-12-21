pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ColumnLayout {
    id: form
    required property var work
    readonly property var host: work.host
    readonly property bool youtube: work.youtube
    readonly property bool validSource: !!source.text.trim() && (youtube ?
        /^https?:\/\/(?:[a-z0-9-]+\.)*(?:youtube\.com|youtu\.be|youtube-nocookie\.com)\//i.test(source.text.trim()) :
        !/^[a-z]+:\/\//i.test(source.text.trim()))
    property var accounts: ({})
    function refreshAccounts() {
        work.action("providers",{},data=>accounts=data.providers || {},()=>accounts={})
    }
    Component.onCompleted: if(external && Theme.modsInstalled) refreshAccounts()
    function ids(task) {
        return Object.keys(accounts).filter(id=>accounts[id].granted && accounts[id].configured && accounts[id].models[task]?.length)
    }
    function nameFor(id) { return external ? Theme.accountName(accounts,id) || Theme.provider(id) : Theme.provider(id) }
    readonly property var providers: (external ? ids("transcribe") :
        ["openai","groq","microsoft","fireworks"]).concat(youtube ? ["youtube-transcript"] : [])
    readonly property string rewriteId: config.rewriteProvider || "openai"
    readonly property var textIds: ids("text")
    property var config: {
        const initial=Object.assign({},work.defaults)
        if (!host.config.featureCleanup) initial.cleanup=false
        if (!youtube && initial.provider==="youtube-transcript") {
            initial.provider="openai"
            initial.model=work.models.find(m=>m.provider==="openai" && m.default)?.id || "gpt-transcribe"
            initial.cleanup=false
            initial.prompt=""
        }
        return initial
    }
    property bool dirty: false
    property bool advanced: false
    property bool authOpen: false
    readonly property bool external: config.access === "mods"
    readonly property bool unsupported: external && (subs ?
        !!config.cleanup && (!textIds.includes(rewriteId) || !accounts[rewriteId]?.models?.text?.includes(config.rewriteModel || "gpt-6-luna")) :
        !providers.includes(config.provider) || !selected)
    readonly property bool canSubmit: validSource && (subs || !!selected) && !unsupported
    readonly property bool subs: config.provider === "youtube-transcript"
    readonly property var choices: external && !subs ? (accounts[config.provider]?.models?.transcribe || []).map(id=>
        work.models.find(m=>m.provider===accounts[config.provider].kind && m.id===id) || {id,label:id,languageField:"language",prompt:false}) : work.models.filter(m=>m.provider === config.provider)
    readonly property var selected: choices.find(m=>m.id === config.model)
    function change(values) {
        if (["provider","access","rewriteProvider"].some(k => values[k] !== undefined && values[k] !== config[k]))
            values.prompt = ""
        config = Object.assign({},config,values)
        dirty = true
    }
    property var preview:null
    function submit(start) {
        if (!canSubmit) return
        const url=youtube
        if(url && !preview){
            work.loading=true
            work.action("preview",{input:source.text.trim()},data=>{
                form.work.loading=false
                form.preview=data
                first.text="1"
                last.text=String(data.count)
                if(data.count===1) form.submit(start)
                else scroller.contentItem.contentY=0
            },()=>form.work.loading=false)
            return
        }
        function go() {
            form.work.loading = true
            form.work.action("create", {kind:form.youtube?"youtube":"file", input:source.text.trim(), name:nameField.text.trim(), token:form.preview?.token || "",first:Number(first.text),last:Number(last.text), settings:form.config, start, confirmed:start}, result=>{
                form.work.loading = false
                form.work.defaults = form.config
                form.dirty = false
                form.work.list()
                if (result.length) form.work.show(result[0].id)
                if (result.length > 1) form.host.flash("Created " + result.length + " runs")
            }, () => form.work.loading = false)
        }
        if (!start) { go(); return }
        const what = subs ? (config.cleanup ? "Download captions and send them to "+nameFor(rewriteId)+" for cleanup." : "Download available captions.") :
            "Send audio to " + nameFor(config.provider) + " for transcription. Provider charges may apply."
        host.ask("Start transcription",what + (subs && !config.cleanup ? "" : external ? " Uses Desktop Mods." : " Uses local credentials.") + (preview?.count>1 ? " Items "+first.text+"–"+last.text+" of "+preview.count+"." : "") + (preview?.skipped?.length ? " Unavailable items are skipped." : ""),go)
    }
    FileDialog {
        id: select
        title: "Choose media"
        onAccepted: { source.text = form.host.bridge.path(selectedFile); form.dirty = true }
    }
    FocusScroll {
    id: scroller
    Layout.fillWidth:true; Layout.fillHeight:true
    contentWidth: availableWidth
    contentHeight: body.implicitHeight + 48
    clip: true
    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
    ColumnLayout {
        id: body
        enabled: !form.work.loading
        x: (scroller.availableWidth - width) / 2
        y: 24; width: Math.min(660,scroller.availableWidth-32); spacing: 16
        RowLayout {
            Layout.fillWidth:true
            Type { text: form.youtube ? "Transcribe YouTube" : "Transcribe a file"; size:22; strong:true; Layout.fillWidth:true }
            Tap { glyph:"close"; tip:"Close"; kind:"quiet"; onClicked:form.work.workspace.dismissForm() }
        }
        Panel {
            RowLayout {
                Layout.fillWidth: true
                Field {
                    id: source
                    onTextChanged:form.preview=null
                    Layout.fillWidth: true
                    placeholderText: form.youtube ? "Paste a YouTube video or playlist URL" : "Drop a media file or enter a path"
                    DropArea {
                        enabled: !form.youtube
                        anchors.fill:parent
                        onDropped:drop=>{
                            if(drop.urls.length!==1 || !String(drop.urls[0]).startsWith("file:")) return
                            source.text=form.host.bridge.path(drop.urls[0])
                            form.dirty=true
                            drop.acceptProposedAction()
                        }
                    }
                    onTextEdited: form.dirty = true
                }
                Tap { visible: !form.youtube; glyph: "file"; text: "Browse"; onClicked: select.open() }
            }
            Setting {
                visible:form.preview?.count>1
                label:(form.preview?.count || 0)+" items · select range"
                help:(form.preview?.title || "") + (form.preview?.skipped?.length ? "\nUnavailable positions skipped: " + form.preview.skipped.join(", ") : "")
                Field { id:first; implicitWidth:70; Accessible.name:"First item"; validator:IntValidator{bottom:1} }
                Type { text:"to" }
                Field { id:last; implicitWidth:70; Accessible.name:"Last item"; validator:IntValidator{bottom:1} }
            }
            Field { id: nameField; Layout.fillWidth:true; placeholderText:"Name this run (optional)"; maximumLength:160; onTextEdited:form.dirty = true }
            Setting {
                label: form.youtube ? "Captions or audio" : "Provider"
                Choice {
                    icons: form.providers.map(id=>Theme.providerIcon(form.accounts[id]?.kind || id))
                    model: form.providers.map(id => id==="youtube-transcript"?"Use existing captions":form.nameFor(id))
                    currentIndex: form.providers.indexOf(form.config.provider)
                    onActivated: i => {
                        const provider = form.providers[i]
                        const model = form.work.models.find(m=>m.provider===provider && m.default)
                        form.change({provider, model:form.external && provider!=="youtube-transcript" ? form.accounts[provider].models.transcribe[0] : model.id, diarize:false,cleanup:false})
                    }
                }
            }
            Setting {
                visible: !form.subs; label: "Model"
                Choice {
                    Layout.preferredWidth: 238
                    model: form.choices.map(m=>m.label)
                    currentIndex: form.choices.findIndex(m=>m.id === form.config.model)
                    onActivated: i => {
                        const pick = form.choices[i]
                        form.change({model:pick.id, diarize:false})
                    }
                }
            }
            Setting {
                visible: !form.subs && form.selected?.languageField !== "none"
                label: "Language hint"
                help: "Use auto for detection or a language code."
                Field { implicitWidth:110; text:form.config.language; maximumLength:30; onTextEdited: form.change({language:text.trim()}) }
            }
            Setting {
                visible: form.config.provider === "microsoft" && !!form.selected?.diarization
                label: "Label speakers"
                Toggle { checked:form.config.diarize; onClicked: form.change({diarize:checked}) }
            }
            Setting {
                visible: form.subs && !!form.host.config.featureCleanup
                label: "Clean up captions"
                help: "Send downloaded subtitles to the selected text model."
                Toggle { checked:form.config.cleanup; onClicked: form.change({cleanup:checked}) }
            }
            Setting {
                visible:form.external && form.subs && !!form.config.cleanup
                label:"Cleanup account"
                Choice {
                    icons:form.textIds.map(id=>Theme.providerIcon(form.accounts[id]?.kind || id))
                    model:form.textIds.map(id=>form.nameFor(id))
                    currentIndex:form.textIds.indexOf(form.rewriteId)
                    onActivated:i=>{
                        const id=form.textIds[i]
                        form.change({rewriteProvider:id,rewriteModel:form.accounts[id].models.text[0],effort:"auto",serviceTier:"default"})
                    }
                }
            }
            RewriteChoices {
                allowed:form.external ? form.accounts[form.rewriteId]?.models?.text || [] : null
                openai:!form.external || form.accounts[form.rewriteId]?.kind==="openai"
                visible:form.subs && !!form.config.cleanup
                selected:form.config.rewriteModel || "gpt-6-luna"
                tier:form.config.serviceTier || "default"
                effort:form.config.effort || "auto"
                onPicked:(name,speed,level)=>form.change({rewriteModel:name,serviceTier:speed,effort:level})
            }
            Area {
                visible: !!form.selected?.prompt || (form.subs && form.config.cleanup)
                Layout.fillWidth: true; Layout.minimumHeight: 66
                placeholderText: form.subs ? "Optional cleanup instructions" : "Optional names and spelling hints"
                text: form.config.prompt
                onTextChanged: if (activeFocus && text !== form.config.prompt) form.change({prompt:text})
            }
            Setting {
                visible: (Theme.modsInstalled || form.external) && (!form.subs || !!form.config.cleanup)
                label: "Access"
                help: form.unsupported && form.external ? "Refresh access and select a permitted account and model." : ""
                Choice {
                    model: ["My API key",Theme.modsInstalled?"Desktop Mods":"Shared account unavailable"]
                    currentIndex: form.external ? 1 : 0
                    onActivated: i => {
                        if(i) {form.change({access:"mods"});form.refreshAccounts()}
                        else if(form.config.provider.startsWith("custom-"))
                            form.change({access:"local",provider:"",model:"",rewriteProvider:"openai",rewriteModel:"gpt-6-luna",effort:"auto",serviceTier:"default"})
                        else form.change({access:"local",rewriteProvider:"openai",rewriteModel:Theme.writing.some(m=>m.id===form.config.rewriteModel)?form.config.rewriteModel:"gpt-6-luna"})
                    }
                }
            }
            Tap { visible:Theme.modsInstalled && form.external; text:"Refresh Desktop Mods accounts"; onClicked:form.refreshAccounts() }
            Flow {
                Layout.fillWidth: true; spacing: 6
                Tap {
                    text: form.authOpen ? "Hide access" : form.external ? "Check permission" : "Manage key"
                    kind: form.authOpen ? "active" : "quiet"
                    visible: !!form.config.provider && (!form.subs || !!form.config.cleanup)
                    onClicked: form.authOpen = !form.authOpen
                }
                Tap {
                    text: form.advanced ? "Hide options" : "Advanced"
                    kind: form.advanced ? "active" : "quiet"
                    visible: !form.subs
                    onClicked: form.advanced = !form.advanced
                }
                Tap {
                    text: "Save defaults"; kind: "quiet"
                    enabled:(form.subs || !!form.selected) && !form.unsupported
                    onClicked: form.work.action("settings",{kind:form.youtube?"youtube":"file",settings:form.config}, data=>{
                        form.work.defaults = data
                        form.dirty = !!source.text || !!nameField.text
                        form.host.flash(form.youtube ? "YouTube defaults saved" : "File defaults saved")
                    })
                }
            }
            KeySetup {
                host: form.host
                visible: !!form.config.provider && form.authOpen && (!form.subs || !!form.config.cleanup)
                provider: form.subs ? form.rewriteId : form.config.provider
                fileWorkbench: form.work
                task: form.subs ? "text" : "transcribe"
                canAdopt: !form.subs
                selectedModel: form.subs ? (form.config.rewriteModel || "gpt-6-luna") : form.config.model
                external: form.external
                onFileDefault: (providerId, modelId) => form.change({provider:providerId,model:modelId,diarize:false,cleanup:false})
            }
            ColumnLayout {
                visible: form.advanced && !form.subs
                Layout.fillWidth: true; spacing: 10
                Repeater {
                    model: [
                        ["chunkSeconds","Chunk duration (seconds)",10,86400],
                        ["chunkOverlapSeconds","Overlap (seconds)",0,86399],
                        ["continuityChars","Previous context (characters)",0,100000],
                        ["chunkConcurrency","Concurrent uploads",1,16],
                        ["maxUploadMb","Maximum upload (MB)",1,1024],
                        ["maxRetries","Rate-limit retries",0,50],
                        ["initialRetrySeconds","Initial delay (seconds)",1,300]
                    ]
                    delegate: Setting {
                        id: setting
                        required property var modelData
                        label: modelData[1]
                        help: modelData[0] === "chunkConcurrency" && form.config.continuityChars ? "Context requires sequential chunks." : ""
                        active: !help
                        Field {
                            implicitWidth: 110
                            text: String(form.config[setting.modelData[0]])
                            validator: IntValidator { bottom:setting.modelData[2]; top:setting.modelData[3] }
                            onTextEdited: form.change({[setting.modelData[0]]: Number(text)})
                        }
                    }
                }
                Setting {
                    label: "Keep prepared audio"
                    Toggle { checked:form.config.keepAudio; onClicked: form.change({keepAudio:checked}) }
                }
                Setting {
                    label: "Keep audio chunks"
                    Toggle { checked:form.config.keepChunks; onClicked: form.change({keepChunks:checked}) }
                }
            }
        }
    }
    }
        RowLayout {
            Layout.leftMargin:20; Layout.rightMargin:20; Layout.bottomMargin:15
            enabled:!form.work.loading
            Layout.fillWidth: true
            Info { Layout.fillWidth: true; text: form.work.loading ? "Preparing…" : form.youtube ? "Review the link before starting." : "Save a draft to finish later." }
            Tap { text: "Save draft"; enabled: form.canSubmit; onClicked: form.submit(false) }
            Tap { text: form.youtube && !form.preview ? "Review link" : "Start"; kind: "primary"; enabled: form.canSubmit; onClicked: form.submit(true) }
        }
}
