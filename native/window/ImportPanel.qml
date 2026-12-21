pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Dialogs
import "ShortcutGuide.mjs" as Guide
import QtQuick.Layouts

Panel {
    id: panel
    required property var host
    property bool expanded: false
    property bool checking: false
    property bool working: false
    readonly property bool stopping: !!progress.stopping
    property int revision: 0
    property var discovery: ({})
    property var result: null
    property string error: ""
    signal showResult(Item target)
    Timer { id:reveal; interval:65; onTriggered:if(panel.visible) panel.showResult(panel.error?failure:summaryBox) }
    onResultChanged: if(result) reveal.restart()
    onErrorChanged: if(error) reveal.restart()
    property var picks: ({settings:true, shortcuts:true, words:true, history:false, audio:false})
    property var providers: ({})
    property var moved: ({})
    property bool showProviders: false
    readonly property var progress: host.importProgress || ({})
    readonly property bool busy: working || !!host.status.importing || !!progress.operation
    readonly property bool found: !!discovery.settings || !!discovery.history
    readonly property bool hasResults: !!result?.token && (!!result.entries || !!result.words ||
        !!result.addedProviders || !!result.updatedProviders || !!Object.keys(result.changes || {}).length ||
        !!result.providers?.some(row=>row.key!=="keep"))
    readonly property var options: Object.assign({folder: folder.text.trim()}, picks, {
        history: !!picks.history && !!host.config.keepText,
        audio: !!picks.audio && !!host.config.keepAudio,
        transfer: transfer.currentIndex===0 ? "move" : "copy",
        mode: ["all","dictation","meeting"][mode.currentIndex],
        providers: providers
    })
    readonly property var labels: ({provider:"Dictation provider",model:"Dictation model",language:"Language",theme:"Theme",
        cleanupProvider:"Cleanup provider",cleanupModel:"Cleanup model",serviceTier:"Service tier",effort:"Reasoning",
        start:"Start",stop:"Stop",quick:"Quick transcribe",send:"Stop and send",open:"Open Kol",hold:"Hold to record",
        cancel:"Cancel",pasteLast:"Paste last"})
    readonly property var keyLabels: ({missing:"Import if missing",replace:"Replace saved key",new:"Enter a new key",keep:"Keep current key"})
    onOptionsChanged: if (!working) { result=null; error="" }
    onExpandedChanged: if (expanded && !busy) inspect()
    onBusyChanged: if (!busy && expanded && !checking && !result && !error)
        Qt.callLater(function() { if (panel && panel.expanded && !panel.busy && !panel.result && !panel.error) panel.inspect() })
    Connections {
        target: panel.host
        function onProfileSaved() { panel.result = null }
    }
    Timer { id: lookup; interval:300; onTriggered:panel.inspect() }
    function inspect() {
        const current=++revision, owner=panel
        checking=true
        error=""
        result=null
        host.call("import.inspect",{folder:folder.text.trim()},info=>{
            if(!owner || current!==owner.revision) return
            owner.checking=false
            owner.discovery=info
            owner.moved=info.moved || {}
            const cfg=!!info.settings, history=!!info.history
            owner.picks={settings:cfg,shortcuts:cfg,words:cfg,history:history,audio:history}
            const selected={}
            for(const row of info.providers || []) {
                if (row.issue || row.managed) continue
                if (!info.local && row.exists && row.base && !row.update) continue
                selected[row.legacy]={id:row.id,key:info.local?"missing":"keep"}
            }
            owner.providers=selected
            owner.showProviders=(info.providers || []).some(row=>!!row.issue || !!row.base)
        },message=>{
            if(!owner || current!==owner.revision) return
            owner.checking=false
            owner.error=message
        },true)
    }
    function pickProvider(row,action) {
        const next=Object.assign({},providers)
        if (!action) delete next[row.legacy]
        else next[row.legacy]={id:row.id,key:action}
        providers=next
    }
    function name(row) { return row.name || Theme.provider(row.id) }
    function display(key,value) {
        if (key==="provider" || key==="cleanupProvider")
            return discovery.providers?.find(row=>row.id===value)?.name || Theme.provider(value)
        return value
    }
    function run(apply) {
        const args={options:options}
        if (apply) {
            args.token=result.token
            args.confirmKeys=result.providers?.some(row=>["missing","replace"].includes(row.key)) || false
        }
        request(apply?"import.apply":"import.preview",args)
    }
    function request(action,args) {
        const owner=panel, app=host
        working=true
        error=""
        host.call(action,args,value=>{
            if (action!=="import.preview") app.flash(value.cancelled?"Import stopped":action==="import.restore"?"Return finished":"Import finished")
            if (!owner) return
            owner.working=false
            if (action!=="import.preview" || args.options===owner.options) owner.result=value
            if (action!=="import.preview") {
                app.call("import.inspect",{folder:folder.text.trim()},info=>{
                    if(owner) owner.moved=info.moved || {}
                },null,true)
            }
        },message=>{
            if (!owner || !owner.visible) app.notice=message
            if (!owner) return
            owner.working=false
            owner.error=message
            owner.result=null
        },true)
    }
    function confirm() {
        const moving=result.move && result.originals
        const message=[moving ? "Move "+result.originals+" original recording files out of Kolboo? Both apps keep their transcripts. You can return these recordings from Data & privacy while Kol still has them." :
            "Import the selected items into Kol? Your source files will stay in place."]
        if(moving) message.push("Deleting or expiring a moved recording in Kol also removes its original. Close Kolboo before continuing.")
        if(result.providers?.length) {
            const keys=result.providers.filter(row=>row.key==="missing" || row.key==="replace")
            if(keys.length) message.push("Copy the following keys from this computer’s Kolboo wallet to Kol’s system wallet?\n"+
                keys.map(row=>name(row)+(row.base?" · "+row.base:"")+" · "+keyLabels[row.key]).join("\n"))
        }
        if(result.audioFiles && host.config.audioDays)
            message.push("Your audio retention limit is "+host.config.audioDays+" days.")
        host.ask(moving?"Move and import":"Import",message.join("\n\n"),()=>run(true),!!moving)
    }
    function description() {
        if(!result) return ""
        if(result.restored!==undefined)
            return result.restored+" recordings returned. Transcripts stay in both apps."+
                (result.blocked?"\n"+result.blocked+" could not be returned. Check the original folder and any files with the same name.":"")
        const lines=[], changes=result.changes || {}
        if(result.cancelled) return (result.entries||0)+" entries saved. Preview again to continue."
        if(result.applied || options.history || options.audio) {
            if(result.entries || options.history || options.audio)
                lines.push(result.entries+" history entries"+(result.backfills?" · "+result.backfills+" updates":"")+
                    (result.edits?" · "+result.edits+" corrections":""))
            if(result.audioFiles) {
                lines.push((result.move?(result.applied?"Moved ":"Move "):(result.applied?"Copied ":"Copy "))+
                    result.originals+" recordings · "+(result.audioBytes/1048576).toFixed(1)+" MiB")
                if(result.converted) lines.push(result.converted+" converted for playback · source rates "+result.rates.map(rate=>rate/1000+" kHz").join(", "))
            }
            if(result.identified) lines.push(result.identified+" matched to earlier Kolboo imports. Previous copies stay in place.")
            if(result.duplicates) lines.push(result.duplicates+" already present or repeated")
            if(result.missingAudio) lines.push(result.missingAudio+" missing recording files. Kolboo may have cleared older audio. Available text can still be imported.")
            if(result.unsupportedAudio) lines.push(result.unsupportedAudio+" damaged or unsupported audio files")
            if(result.expired) lines.push(result.expired+" outside your retention period")
            if(result.skipped) lines.push(result.skipped+" empty or unfinished entries skipped")
        }
        if(result.words) lines.push(result.words+" new spelling hints")
        if(result.addedProviders) lines.push(result.addedProviders+" new providers")
        if(result.updatedProviders) lines.push(result.updatedProviders+" providers with new models")
        for(const key in changes) {
            if(key==="shortcutBindings") {
                for(const action in changes[key]) {
                    const values=changes[key][action]
                    if(values.length) lines.push(labels[action]+" · "+values.map(c=>Guide.keyLabel(c,host.bridge)).join(", "))
                }
            } else if (labels[key] && (!changes.shortcutBindings || !["send","open","hold","pasteLast"].includes(key)))
                lines.push(labels[key]+" · "+display(key,changes[key]))
        }
        for(const reason of result.reasons || []) lines.push(reason)
        if(result.keys) {
            const copied=result.keys.filter(row=>row.status==="copied")
            const kept=result.keys.filter(row=>row.status==="kept")
            const missing=result.keys.filter(row=>row.status==="missing")
            const failed=result.keys.filter(row=>row.status==="unavailable")
            if(copied.length) lines.push(copied.length+" keys saved in the system wallet")
            if(kept.length) lines.push(kept.length+" existing keys kept")
            const names=list=>list.map(row=>name(result.providers.find(p=>p.id===row.id))).join(", ")
            if(missing.length) lines.push("No Kolboo key found for "+names(missing)+".")
            if(failed.length) lines.push("Unlock the wallet or enter new keys for "+names(failed)+".")
        }
        return lines.join("\n") || (hasResults?"Your provider selections are ready.":"No changes to import.")
    }
    Setting {
        label:"Import from Kolboo"
        glyph:"folder-sync"
        help:panel.expanded?"Review changes before applying them. You can run this again at any time.":"Bring over history, providers, API keys and preferences."
        Tap {
            glyph:panel.expanded?"down":"next"; text:panel.expanded?"Hide":"Choose items"; kind:"quiet"
            onClicked:panel.expanded=!panel.expanded
        }
    }
    ColumnLayout {
        visible:panel.expanded
        Layout.fillWidth:true
        spacing:14
        RowLayout {
            Layout.fillWidth:true
            enabled:!panel.busy
            Field {
                id:folder
                Layout.fillWidth:true
                placeholderText:"Default Kolboo data folder"
                onTextChanged: {
                    ++panel.revision
                    panel.checking=true
                    lookup.restart()
                }
            }
            Tap { text:"Browse"; glyph:"folder-open"; onClicked:directory.open() }
            Tap { tip:"Check folder again"; glyph:"refresh-cw"; onClicked:panel.inspect() }
        }
        FolderDialog {
            id:directory
            title:"Choose Kolboo’s data folder"
            onAccepted:folder.text=panel.host.bridge.path(selectedFolder)
        }
        Info {
            Layout.fillWidth:true
            visible:panel.checking || !panel.found
            text:panel.checking?"Checking this folder…":"Choose the Kolboo folder that contains history.json or settings.json."
        }
        ColumnLayout {
            visible:panel.found && !panel.checking
            enabled:!panel.busy
            Layout.fillWidth:true
            spacing:10
            Repeater {
                model:!panel.expanded?[]:[["history","Transcripts and corrections","file-text"],["audio","Recordings","wave"],
                    ["settings","Models, language and theme","settings"],["shortcuts","Shortcuts","keyboard"],["words","Spelling hints","captions"]]
                delegate:Setting {
                    id:choice
                    required property var modelData
                    readonly property string key:modelData[0]
                    visible:!!(key==="history" || key==="audio" ? panel.discovery.history:panel.discovery.settings)
                    active:(key!=="history" || !!panel.host.config.keepText) && (key!=="audio" || !!panel.host.config.keepAudio)
                    label:modelData[1]; glyph:modelData[2]
                    help:active?"":(key==="history"?"Enable Save text":"Enable Save audio")+" in Data & privacy to import this."
                    Toggle {
                        checked:!!panel.picks[choice.key] && choice.active
                        onClicked:panel.picks=Object.assign({},panel.picks,{[choice.key]:checked})
                    }
                }
            }
            Setting {
                visible:panel.options.history || panel.options.audio
                label:"History type"
                Choice { id:mode; model:["All history","Dictations only","Meetings only"]; currentIndex:0 }
            }
            Setting {
                visible:panel.options.audio
                label:"Recording files"
                help:transfer.currentIndex===0?"Move the originals to Kol. Kolboo keeps its text. You can return audio until you delete it or it expires.":"Keep an independent copy in each app."
                Choice { id:transfer; model:["Move to Kol","Copy to Kol"]; currentIndex:0 }
            }
            Tap {
                visible:!!panel.discovery.settings
                Layout.fillWidth:true
                glyph:panel.showProviders?"down":"next"
                alignLeft:true
                text:"Providers and keys · "+Object.keys(panel.providers).length+" selected"
                onClicked:panel.showProviders=!panel.showProviders
            }
            Info {
                Layout.fillWidth:true
                visible:!!panel.discovery.settings
                text:panel.discovery.local?"Selected providers import missing wallet keys on confirmation. Existing keys stay in place unless you choose to replace them.":
                    "Only the original Kolboo folder on this device can import wallet keys. For a backup, choose a new key."
            }
            Repeater {
                model:panel.expanded && panel.showProviders ? panel.discovery.providers || []:[]
                delegate:Setting {
                    id:provider
                    required property var modelData
                    readonly property var selected:panel.providers[modelData.legacy]
                    readonly property var actions:panel.discovery.local?["missing","keep","new","replace"]:["keep","new"]
                    label:panel.name(modelData)
                    glyph:Theme.providerIcon(modelData.id)
                    help:modelData.issue || (modelData.base ?
                        modelData.base+"\n"+modelData.speech+" speech · "+modelData.text+" cleanup"+
                        (modelData.exists?(modelData.update?" · Add missing models":" · Already added"):" · New") :
                        (modelData.managed?"Your shared access setting stays in place.":modelData.id==="fireworks"?"Files":["openai","groq"].includes(modelData.id)?"Dictation and cleanup":"Meetings"))
                    Choice {
                        visible:!!provider.selected
                        implicitWidth:176
                        model:provider.actions.map(key=>panel.keyLabels[key])
                        currentIndex:provider.actions.indexOf(provider.selected?.key)
                        onActivated:i=>panel.pickProvider(provider.modelData,provider.actions[i])
                    }
                    Toggle {
                        visible:!provider.modelData.issue
                        checked:!!provider.selected
                        onClicked:panel.pickProvider(provider.modelData,checked?provider.actions[0]:"")
                    }
                }
            }
        }
        Rectangle {
            id:summaryBox
            Layout.fillWidth:true
            implicitHeight:preview.implicitHeight+28
            visible:!!panel.result && !panel.busy
            color:Theme.shade; radius:10
            ColumnLayout {
                id:preview
                x:14; y:14; width:parent.width-28; spacing:6
                Type { strong:true; text:panel.result?.cancelled?"Stopped":panel.result?.restored!==undefined?"Returned to Kolboo":panel.result?.applied?"Imported":"Preview" }
                Info { Layout.fillWidth:true; text:panel.description(); color:Theme.ink }
                Repeater {
                    model:panel.result?.applied && !panel.result.cancelled ? (panel.result.providers || []).filter(row=>row.key==="new") : []
                    delegate:KeySetup {
                        required property var modelData
                        host:panel.host
                        provider:modelData.id
                    }
                }
            }
        }
        Info { id:failure; Layout.fillWidth:true; visible:!!text; color:Theme.red; text:panel.error }
        RowLayout {
            Layout.fillWidth:true
            visible:panel.busy
            Info {
                Layout.fillWidth:true
                text:(panel.stopping?"Stopping…":panel.progress.stage || "Preparing…")+
                    (panel.progress.total>1?" · "+panel.progress.done+" of "+panel.progress.total:"")
            }
            Tap {
                text:"Stop"; glyph:"stop"; enabled:!panel.stopping
                onClicked:panel.host.call("import.cancel")
            }
        }
        RowLayout {
            visible:!panel.busy && panel.found && !panel.checking
            Layout.fillWidth:true
            Info {
                Layout.fillWidth:true
                text:panel.hasResults?(panel.host.status.busy?"Finish dictation to import.":"Confirm to apply the changes above."):
                    panel.result?.token?"Nothing new to import.":panel.result?"":"Preview first. No files or keys will change."
            }
            Tap {text:panel.result?"Preview again":"Preview";glyph:"eye";kind:panel.hasResults?"quiet":"primary";onClicked:panel.run(false)}
            Tap {
                visible:panel.hasResults && !panel.host.status.busy
                text:"Import"; glyph:"folder-sync"; kind:"primary"
                onClicked:panel.confirm()
            }
        }
        Setting {
            visible:!!panel.moved.files
            label:"Moved recordings"
            help:(panel.moved.files || 0)+" original files · "+((panel.moved.bytes || 0)/1048576).toFixed(1)+" MiB"
            Tap {
                enabled:!panel.busy && !panel.host.status.busy
                glyph:"retry"; text:"Return to Kolboo"
                onClicked:panel.host.ask("Return recordings","Move "+panel.moved.files+" originals back and remove their audio from Kol? Both apps keep their transcripts. Files with conflicting names stay in Kol.",()=>panel.request("import.restore",{files:panel.moved.files,confirmed:true}),true)
            }
        }
    }
}
