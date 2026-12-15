pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ScrollView {
    id: form
    required property var work
    readonly property var host: work.host
    property var accounts: ({})
    function refreshAccounts() {
        work.action("providers",{},data=>accounts=data.providers || {},()=>accounts={})
    }
    Component.onCompleted: if(external) refreshAccounts()
    function ids(task) {
        return Object.keys(accounts).filter(id=>accounts[id].granted && accounts[id].configured && accounts[id].models[task]?.length)
    }
    function nameFor(id) { return external ? Theme.accountName(accounts,id) || Theme.provider(id) : Theme.provider(id) }
    readonly property var providers: external ? ids("transcribe").concat(["youtube-transcript"]) : ["openai","groq","microsoft","fireworks","youtube-transcript"]
    readonly property string rewriteId: config.rewriteProvider || "openai"
    readonly property var textIds: ids("text")
    property var config: Object.assign({},work.defaults)
    property bool dirty: false
    property bool advanced: false
    property bool authOpen: false
    readonly property bool external: config.access === "mods"
    readonly property bool unsupported: subs ? !!config.cleanup && !accounts[rewriteId]?.models?.text?.includes(config.rewriteModel) : !selected
    readonly property bool subs: config.provider === "youtube-transcript"
    readonly property var choices: external && !subs ? (accounts[config.provider]?.models?.transcribe || []).map(id=>
        work.models.find(m=>m.provider===accounts[config.provider].kind && m.id===id) || {id,label:id,languageField:"language",prompt:false}) : work.models.filter(m=>m.provider === config.provider)
    readonly property var selected: choices.find(m=>m.id === config.model)
    function change(values) {
        config = Object.assign({},config,values)
        dirty = true
    }
    function submit(start) {
        function go() {
            form.work.loading = true
            form.work.action("create", {input:source.text.trim(), name:nameField.text.trim(), settings:form.config, start, confirmed:start}, result=>{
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
        host.ask("Start transcription",what + (subs && !config.cleanup ? "" : external ? " Uses Desktop Mods." : " Uses local credentials.") + (source.text.trim().match(/^https?:/i) ? " Playlist links include every available item." : ""),go)
    }
    FileDialog {
        id: select
        title: "Choose media"
        onAccepted: { source.text = form.host.bridge.path(selectedFile); form.dirty = true }
    }
    contentWidth: availableWidth
    contentHeight: body.implicitHeight + 48
    clip: true
    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
    ColumnLayout {
        id: body
        enabled: !form.work.loading
        x: (form.availableWidth - width) / 2
        y: 24; width: Math.min(660,form.availableWidth-32); spacing: 16
        Type { text: "New transcription"; size: 22; strong:true }
        Panel {
            RowLayout {
                Layout.fillWidth: true
                Field {
                    id: source
                    Layout.fillWidth: true
                    placeholderText: "File path or YouTube URL"
                    onTextEdited: form.dirty = true
                }
                Tap { glyph: "file"; text: "Browse"; onClicked: select.open() }
            }
            Field { id: nameField; Layout.fillWidth:true; placeholderText:"Name this run (optional)"; maximumLength:160; onTextEdited:form.dirty = true }
            Setting {
                label: "Provider"
                Choice {
                    model: form.providers.map(id => form.nameFor(id))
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
                visible: form.subs
                label: "Clean up captions"
                help: "Send downloaded subtitles to the selected text model."
                Toggle { checked:form.config.cleanup; onClicked: form.change({cleanup:checked}) }
            }
            Setting {
                visible:form.external && form.subs && !!form.config.cleanup
                label:"Cleanup account"
                Choice {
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
                visible: !form.subs || !!form.config.cleanup
                label: "Access"
                help: form.unsupported && form.external ? "Refresh access and select a permitted account and model." : ""
                Choice {
                    model: ["My API key","Desktop Mods"]
                    currentIndex: form.external ? 1 : 0
                    onActivated: i => {
                        if(i) {form.change({access:"mods"});form.refreshAccounts()}
                        else if(form.config.provider.startsWith("custom-"))
                            form.change({access:"local",provider:"",model:"",rewriteProvider:"openai",rewriteModel:"gpt-6-luna",effort:"auto",serviceTier:"default"})
                        else form.change({access:"local",rewriteProvider:"openai",rewriteModel:Theme.writing.some(m=>m.id===form.config.rewriteModel)?form.config.rewriteModel:"gpt-6-luna"})
                    }
                }
            }
            Tap { visible:form.external; text:"Refresh Desktop Mods accounts"; onClicked:form.refreshAccounts() }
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
                    onClicked: form.work.action("settings",{settings:form.config}, data=>{
                        form.work.defaults = data
                        form.dirty = !!source.text || !!nameField.text
                        form.host.flash("File defaults saved")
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
        RowLayout {
            Layout.fillWidth: true
            Info { Layout.fillWidth: true; text: form.work.loading ? "Preparing…" : "Drafts save your settings. Links need network access to load metadata." }
            Tap { text: "Save draft"; enabled: !!source.text.trim(); onClicked: form.submit(false) }
            Tap { text: "Start"; kind: "primary"; enabled: !!source.text.trim() && (form.subs || !!form.selected) && !(form.external && form.unsupported); onClicked: form.submit(true) }
        }
    }
}
