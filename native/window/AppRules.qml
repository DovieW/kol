pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
Panel {
    id: panel
    title: "App rules"
    required property var host
    readonly property var route:host.status.route
    Info {
        Layout.fillWidth:true; visible:!!panel.route?.origin
        text:visible ? "Last setup · "+panel.route.origin+" · "+Theme.provider(panel.route.provider)+" · "+panel.route.model+(panel.host.config.featureCleanup ? " · Cleanup "+(panel.route.cleanup?"on":"off") : "")+" · Auto-enter "+(panel.route.enter?"on":"off") : ""
    }
    Component.onCompleted: {
        if(host.settingsPage===6 && host.status.lastApp) {
            const index=rules.findIndex(r=>r.app.toLowerCase()===host.status.lastApp.toLowerCase())
            if(index>=0)edit(index)
            else app.text=host.status.lastApp
        }
    }
    property bool modified:false
    property var pendingRule:null
    property bool creating:false
    enabled:!creating
    readonly property bool existing: editing >= 0 && app.text.trim()===original.app
    readonly property bool dirty: modified && !(existing && canSave)
    function changed() { host.afterSave=null; modified=true; debounce.restart() }
    function flush() { if (existing && modified && canSave) save() }
    Timer { id:debounce; interval:350; onTriggered:panel.flush() }
    readonly property bool canSave:!creating && !!app.text.trim() && prompt.text.trim().length <= 8192 &&
                                  !rules.some((r,i)=>i!==editing && r.app.toLowerCase()===app.text.trim().toLowerCase()) &&
                                  (enter.currentIndex>0 || !!speechProvider || cleanup.currentIndex>0 || missingWriter || image.currentIndex>0)

    readonly property var rules: host.config.appRules || []
    readonly property var models: host.models
    property int editing: -1
    property var original: ({})
    property string speechProvider:""
    property string speechModel:""
    property string writer:""
    readonly property int speechIndex:models.findIndex(m=>m.id===speechModel && m.provider===speechProvider)
    readonly property bool missingSpeech:!!speechProvider && speechIndex<0
    readonly property bool missingWriter:!!writer && !Theme.rewrites.includes(writer)
    function edit(i) {
        debounce.stop()
        modified=false
        editing = i
        const r = rules[i] || {}
        original=r
        speechProvider=r.provider || ""
        speechModel=r.model || ""
        writer=r.cleanupProvider || ""
        app.text = r.app || ""
        enter.currentIndex = r.autoEnter === undefined ? 0 : r.autoEnter ? 2 : 1
        cleanup.currentIndex = r.cleanup === undefined ? 0 : r.cleanup ? 2 : 1
        image.currentIndex = Theme.screenModes.indexOf(r.screenMode)+1
        writing.selected = r.cleanupModel || "gpt-6-luna"
        writing.effort = r.effort || "auto"
        writing.tier = r.serviceTier || "default"
        prompt.text = r.cleanupPrompt || ""
    }
    function save() {
        if (!canSave) return
        debounce.stop()
        const next=rules.slice()
        const item={app:app.text.trim()}
        if(enter.currentIndex) item.autoEnter=enter.currentIndex===2
        if(speechProvider) {
            item.provider=speechProvider
            item.model=speechModel
        }
        if(cleanup.currentIndex) item.cleanup=cleanup.currentIndex===2
        if(image.currentIndex>0) item.screenMode=Theme.screenModes[image.currentIndex-1]
        if(item.cleanup) {
            if(missingWriter) {
                for(const key of ["cleanupProvider","cleanupModel","serviceTier","effort"])
                    if(original[key]!==undefined) item[key]=original[key]
            } else if(rewrite.currentIndex>0) {
                item.cleanupProvider=writer
                item.cleanupModel=writing.selected
                item.serviceTier=writing.tier
                item.effort=writing.effort
            }
            if(prompt.text.trim()) item.cleanupPrompt=prompt.text.trim()
        }
        if (!host.config.featureCleanup && editing>=0) {
            for (const key of ["cleanup","cleanupProvider","cleanupModel","cleanupPrompt","screenMode","serviceTier","effort"]) {
                if (original[key]!==undefined) item[key]=original[key]
            }
        }
        const adding = !existing
        next[editing<0 ? next.length : editing]=item
        modified = false
        pendingRule=item
        creating=adding
        const owner=panel
        host.save({appRules:next},()=>{
            if (!owner || owner.pendingRule!==item) return
            owner.pendingRule=null
            owner.creating=false
            if (adding) owner.edit(-1)
            else owner.original=item
        },()=>{
            if (!owner || owner.pendingRule!==item) return
            owner.pendingRule=null
            owner.creating=false
            owner.modified=true
        })
    }
    function switchRule(index) {
        if (dirty) host.ask("Discard edits","Replace the unfinished rule?",()=>panel.edit(index),true)
        else { flush(); host.whenSaved(()=>panel.edit(index)) }
    }
    Info { Layout.fillWidth:true; text:"Dictate once in the app, then use its detected name. Site rules in the Kol extension take priority in Chrome." }
    Repeater {
        model:panel.rules
        delegate: RowLayout {
            required property var modelData
            required property int index
            Layout.fillWidth:true
            Type { text:parent.modelData.app; Layout.fillWidth:true; elide:Text.ElideRight }
            Tap { text:"Edit"; onClicked:panel.switchRule(parent.index) }
            Tap { text:"Remove"; kind:"quiet"; enabled:!panel.modified && !panel.pendingRule; onClicked:{
                const next=panel.rules.slice()
                next.splice(parent.index,1)
                panel.host.ask("Remove rule","Remove this app’s overrides?",()=>panel.host.save({appRules:next},()=>panel.edit(-1)),true)
            }}
        }
    }
    Type { text:panel.editing<0?"New rule":"Edit rule"; strong:true }
    RowLayout {
        Field { id:app; onTextEdited:panel.changed(); Layout.fillWidth:true; placeholderText:"Application ID or executable"; maximumLength:200 }
        Tap { text:"Use last app"; enabled:!!panel.host.status.lastApp; onClicked:{app.text=panel.host.status.lastApp;panel.changed()} }
    }
    Setting { label:"Auto-enter"; help:!panel.host.config.paste || (panel.host.input.plasma && ["copy","simple"].includes(panel.host.config.plasmaPaste)) ? "Inactive. Auto-enter requires standard verified paste." : "Send after verified paste on toggle stop. Chrome requires Kol’s extension."
        Choice { id:enter; onActivated:panel.changed(); model:["Default","Off","On"] }
    }
    Setting { label:"Transcription"
        Choice {
            implicitWidth:270
            currentIndex:panel.missingSpeech?-1:panel.speechIndex+1
            displayText:panel.missingSpeech?"Unavailable · "+panel.speechModel:currentText
            onActivated:i=>{
                const m=panel.models[i-1]
                panel.changed()
                panel.speechProvider=m?.provider || ""
                panel.speechModel=m?.id || ""
            }
            icons:[""].concat(panel.models.map(m=>Theme.providerIcon(m.provider)))
            model:["Default"].concat(panel.models.map(m=>Theme.provider(m.provider)+" · "+m.label))
        }
    }
    Setting { visible:!!panel.host.config.featureCleanup; label:"Cleanup"; help:"On sends text to a second model."
        Choice { id:cleanup; onActivated:panel.changed(); model:["Default","Off","On"] }
    }
    Setting {
        label:"Screenshot"
        visible:!!panel.host.config.featureCleanup
        active:!!panel.host.config.screenEnabled && cleanup.currentIndex!==1
        help:!panel.host.config.screenEnabled ? "Disabled by the master switch in Cleanup." : "Used only when cleanup runs. Default follows Cleanup."
        Choice {
            id:image
            model:["Default"].concat(Theme.screenLabels)
            onActivated:panel.changed()
        }
    }
    Setting { label:"Cleanup provider"; visible:!!panel.host.config.featureCleanup && cleanup.currentIndex===2
        Choice {
            id:rewrite
            icons:[""].concat(Theme.rewrites.map(id=>Theme.providerIcon(id)))
            model:["Default"].concat(Theme.rewrites.map(id=>Theme.provider(id)))
            currentIndex:panel.writer ? Theme.rewrites.indexOf(panel.writer)+1 : 0
            displayText:panel.missingWriter?"Unavailable · "+panel.original.cleanupModel:currentText
            onActivated:i=>{
                panel.changed()
                panel.writer=Theme.rewrites[i-1] || ""
                writing.selected=panel.writer?Theme.firstModel(panel.writer):""
                writing.tier="default"
                writing.effort="auto"
            }
        }
    }
    RewriteChoices {
        useNative:true
        id:writing
        visible:!!panel.host.config.featureCleanup && cleanup.currentIndex===2 && rewrite.currentIndex>0
        provider:panel.writer || "openai"
        onPicked:(name,speed,level)=>{panel.changed();selected=name;tier=speed;effort=level}
    }
    Type { text:"Instructions (blank uses default)"; visible:!!panel.host.config.featureCleanup && cleanup.currentIndex===2 }
    Area { id:prompt; onTextChanged:if(activeFocus)panel.changed(); visible:!!panel.host.config.featureCleanup && cleanup.currentIndex===2; Layout.fillWidth:true; Layout.minimumHeight:82 }
    Type { text:"Browser connection"; strong:true }
    Info { Layout.fillWidth:true; text:"In chrome://extensions, enable Developer mode and drag the ZIP onto the page. If your browser requires a folder, extract the ZIP, choose Load unpacked and keep the folder in place." }
    Tap { text:"Download extension ZIP"; glyph:"download"; onClicked:panel.host.call("browser.export",{},name=>panel.host.flash("Saved "+name+" in Downloads.")) }
    Tap { text:"Connect Chrome / Chromium"; onClicked:panel.host.ask("Connect browser","Register Kol’s local helper for this user?",()=>panel.host.call("browser.install",{},()=>panel.host.flash("Registered. Reconnect in the Kol extension."))) }
}
