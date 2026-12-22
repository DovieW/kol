pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import "ShortcutGuide.mjs" as Guide
Panel {
    id: panel
    title: "Rules"
    required property var host
    readonly property var route:host.status.route
    readonly property var profiles:host.config.profiles || []
    readonly property var cleanups:host.config.cleanupProfiles || []
    readonly property var presets:(host.profileData?.overlayDefaults || []).concat(host.config.overlayPresets || [])
    property string profileId:""
    property string cleanupId:""
    property string overlayId:""
    property string delivery:""
    property string language:""
    property string micId:""
    readonly property var devices:host.devices || []
    readonly property var destinations:["","paste","copy","history"]
    readonly property string inherited: Guide.ruleDelivery(host.config, profileId)
    readonly property string destination: delivery || inherited
    readonly property bool simplePaste: (host.config.plasmaPaste==="copy" ? host.defaultPasteMode :
                                          host.config.plasmaPaste)==="simple"
    readonly property bool advanced:!!(profileId || cleanupId || overlayId || delivery || language || micId)
    readonly property bool validLanguage:!language || /^(auto|[a-z]{2})$/.test(language)
    readonly property var additional: Object.keys(original).filter(field =>
        !["app","profile","overlayPreset","cleanupProfile","delivery","language","device","provider","model","cleanup",
          "cleanupModel","cleanupProvider","screenMode","effort","serviceTier","cleanupPrompt","autoEnter"].includes(field))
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
    readonly property bool dirty: site.dirty || (modified && !(existing && canSave))
    function changed() { host.afterSave=null; modified=true; debounce.restart() }
    function flush() { if (existing && modified && canSave) save() }
    Timer { id:debounce; interval:350; onTriggered:panel.flush() }
    readonly property bool canSave:validLanguage && !creating && !!app.text.trim() && prompt.text.trim().length <= 8192 &&
                                  !rules.some((r,i)=>i!==editing && r.app.toLowerCase()===app.text.trim().toLowerCase()) &&
                                  (advanced || additional.length>0 || enter.currentIndex>0 || !!speechProvider || cleanup.currentIndex>0 || missingWriter || image.currentIndex>0)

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
        profileId=r.profile || ""
        overlayId=r.overlayPreset==="" ? "personal" : r.overlayPreset || ""
        cleanupId=r.cleanupProfile==="" ? "default" : r.cleanupProfile || ""
        micId=r.device === "" ? "auto" : r.device || ""
        delivery=r.delivery || ""
        language=r.language || ""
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
        for (const key of additional) item[key]=original[key]
        if (profileId) item.profile=profileId
        if (overlayId) item.overlayPreset=overlayId==="personal" ? "" : overlayId
        if (cleanupId) item.cleanupProfile=cleanupId==="default" ? "" : cleanupId
        if (micId) item.device=micId==="auto" ? "" : micId
        if (delivery) item.delivery=delivery
        if (language) item.language=language
        if(enter.currentIndex) item.autoEnter=enter.currentIndex===2
        if(speechProvider) {
            item.provider=speechProvider
            item.model=speechModel
        }
        if(cleanup.currentIndex) item.cleanup=cleanup.currentIndex===2
        if(image.currentIndex>0) item.screenMode=Theme.screenModes[image.currentIndex-1]
        if(item.cleanup || item.cleanupProfile && item.cleanup !== false) {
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
        if (modified && !(existing && canSave)) host.ask("Discard edits","Replace the unfinished rule?",()=>panel.edit(index),true)
        else { flush(); host.whenSaved(()=>panel.edit(index)) }
    }
    property bool sites:false
    RowLayout {
        Layout.fillWidth:true
        Tap { text:"Apps"; Layout.fillWidth:true; kind:panel.sites?"quiet":"active"; onClicked:panel.sites=false }
        Tap { text:"Sites"; Layout.fillWidth:true; kind:panel.sites?"active":"quiet"; onClicked:panel.sites=true }
    }
    ColumnLayout {
        visible:!panel.sites
        Layout.fillWidth:true; spacing:16
        Info {
            Layout.fillWidth:true; visible:!!panel.route?.origin
            text:visible ? "Last setup · "+panel.route.origin+" · "+Theme.provider(panel.route.provider)+" · "+panel.route.model+
                (panel.host.config.featureCleanup ? " · Cleanup "+(panel.route.cleanup?"on":"off") : "")+
                (panel.route.delivery==="history" ? " · History only" : panel.route.delivery==="copy" ? " · Copy to clipboard" :
                 " · Auto-enter "+(panel.route.enter?"on":"off")) : ""
        }
        Info { Layout.fillWidth:true; text:"Dictate once, then use the detected app. Kol applies your active profile, the app’s profile, then individual overrides. Site rules apply last in Chrome." }
        Repeater {
            model:panel.rules
            delegate: RowLayout {
                required property var modelData
                required property int index
                Layout.fillWidth:true
                Type { text:parent.modelData.app; Layout.fillWidth:true; elide:Text.ElideRight }
                Tap { text:"Edit"; glyph:"edit"; onClicked:panel.switchRule(parent.index) }
                Tap { text:"Remove"; glyph:"trash"; kind:"quiet"; enabled:!panel.modified && !panel.pendingRule; onClicked:{
                    const next=panel.rules.slice()
                    next.splice(parent.index,1)
                    panel.host.ask("Remove rule","Remove this app’s overrides?",()=>panel.host.save({appRules:next},()=>panel.edit(-1)),true)
                }}
            }
        }
        Type { text:panel.editing<0?"New rule":"Edit rule"; strong:true }
        RowLayout {
            Field { id:app; onTextEdited:panel.changed(); Layout.fillWidth:true; placeholderText:"Application ID or executable"; maximumLength:1024 }
            Tap { text:"Use last app"; enabled:!!panel.host.status.lastApp; onClicked:{app.text=panel.host.status.lastApp;panel.changed()} }
        }
        Setting {
            label:"Settings profile"; glyph:"layers"
            help:panel.profiles.length ? "Inherit settings from the toolbar profile unless you override them here." :
                  "Choose New settings profile from the Global settings menu."
            Choice {
                enabled:!!panel.profiles.length
                model:["Use active profile"].concat(panel.profiles.map(row=>row.name))
                currentIndex:panel.profiles.findIndex(row=>row.id===panel.profileId)+1
                onActivated:i=>{panel.profileId=panel.profiles[i-1]?.id || ""; panel.changed()}
            }
        }
        Setting {
            label:"Overlay preset"; glyph:"wave"
            Choice {
                model:["Inherit","Personal"].concat(panel.presets.map(row=>row.name))
                currentIndex:!panel.overlayId ? 0 : panel.presets.findIndex(row=>row.id===panel.overlayId)+2
                onActivated:i=>{panel.overlayId=i===1 ? "personal" : panel.presets[i-2]?.id || ""; panel.changed()}
            }
        }
        Setting {
            label:"Delivery"; glyph:"send"
            help:panel.delivery==="paste" ? "Always paste in this app, even if the default changes. Requires system access." : ""
            Choice {
                model:["Inherit · "+({paste:"Paste",copy:"Copy",history:"History"})[panel.inherited],
                       "Paste at cursor","Copy only","Save to history only"]
                currentIndex:panel.destinations.indexOf(panel.delivery)
                onActivated:i=>{panel.delivery=panel.destinations[i]; panel.changed()}
            }
        }
        Setting { label:"Auto-enter"; glyph:"keyboard"; help:panel.destination!=="paste" || panel.simplePaste ? "Inactive. Auto-enter requires standard verified paste." : "Send after verified paste on toggle stop. Chrome requires Kol’s extension."
            Choice { id:enter; onActivated:panel.changed(); model:["Inherit","Off","On"] }
        }
        Setting {
            label:"Microphone"; glyph:"mic"
            Choice {
                model:["Inherit","Automatic"].concat(panel.devices.map(d=>panel.host.micName(d)))
                savedLabel:"Disconnected"
                currentIndex:!panel.micId ? 0 : panel.micId==="auto" ? 1 : panel.devices.some(d=>d.id===panel.micId) ?
                             panel.devices.findIndex(d=>d.id===panel.micId)+2 : -1
                onActivated:i=>{panel.micId=i===1 ? "auto" : panel.devices[i-2]?.id || ""; panel.changed()}
            }
        }
        Setting {
            label:"Language hint"; glyph:"captions"
            help:panel.validLanguage ? "Blank inherits. Use auto or a two-letter code." : "Enter auto or a two-letter code."
            Field { implicitWidth:100; placeholderText:"Inherit"; maximumLength:4; text:panel.language
                onTextEdited:{panel.language=text.toLowerCase().trim(); panel.changed()} }
        }
        Setting { label:"Transcription"; glyph:"file-text"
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
                model:["Inherit"].concat(panel.models.map(m=>Theme.provider(m.provider)+" · "+m.label))
            }
        }
        Setting { visible:!!panel.host.config.featureCleanup; label:"Cleanup"; glyph:"cleanup"; help:"On sends text to a second model."
            Choice { id:cleanup; onActivated:panel.changed(); model:["Inherit","Off","On"] }
        }
        Setting {
            label:"Cleanup profile"; glyph:"layers"
            visible:!!panel.host.config.featureCleanup && cleanup.currentIndex!==1
            help:panel.cleanups.length ? "Choose On above to enable cleanup even if it’s off by default." :
                  "Create profiles in Cleanup."
            Choice {
                model:["Inherit","Default settings"].concat(panel.cleanups.map(row=>row.name))
                currentIndex:!panel.cleanupId ? 0 : panel.cleanups.findIndex(row=>row.id===panel.cleanupId)+2
                onActivated:i=>{panel.cleanupId=i===1 ? "default" : panel.cleanups[i-2]?.id || ""; panel.changed()}
            }
        }
        Setting {
            label:"Screenshot"; glyph:"camera"
            visible:!!panel.host.config.featureCleanup
            active:!!panel.host.config.screenEnabled && cleanup.currentIndex!==1
            help:!panel.host.config.screenEnabled ? "Disabled by the master switch in Cleanup." : "Used only when cleanup runs."
            Choice {
                id:image
                model:["Inherit"].concat(Theme.screenLabels)
                onActivated:panel.changed()
            }
        }
        Setting { label:"Cleanup provider"; glyph:"server"; visible:!!panel.host.config.featureCleanup && (cleanup.currentIndex===2 || !!panel.cleanupId && cleanup.currentIndex!==1)
            Choice {
                id:rewrite
                icons:[""].concat(Theme.rewrites.map(id=>Theme.providerIcon(id)))
                model:["Inherit"].concat(Theme.rewrites.map(id=>Theme.provider(id)))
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
            visible:!!panel.host.config.featureCleanup && (cleanup.currentIndex===2 || !!panel.cleanupId && cleanup.currentIndex!==1) && rewrite.currentIndex>0
            provider:panel.writer || "openai"
            onPicked:(name,speed,level)=>{panel.changed();selected=name;tier=speed;effort=level}
        }
        Type { text:"Instructions (blank uses default)"; visible:!!panel.host.config.featureCleanup && (cleanup.currentIndex===2 || !!panel.cleanupId && cleanup.currentIndex!==1) }
        Area { id:prompt; onTextChanged:if(activeFocus)panel.changed(); visible:!!panel.host.config.featureCleanup && (cleanup.currentIndex===2 || !!panel.cleanupId && cleanup.currentIndex!==1); Layout.fillWidth:true; Layout.minimumHeight:82 }
        RowLayout {
            Layout.fillWidth:true
            Info {
                Layout.fillWidth:true
                text:panel.existing ? (panel.canSave ? "Changes save automatically" : "Choose an override, or remove the rule.") :
                     panel.canSave ? "" : "Enter an app and choose at least one override."
            }
            Tap {
                text:panel.editing>=0 ? "New rule" : "Clear"; kind:"quiet"
                onClicked:panel.switchRule(-1)
            }
            Tap {
                id:saveRule
                visible:!panel.existing
                text:panel.editing>=0 ? "Rename rule" : "Add rule"
                kind:"primary"; enabled:panel.canSave
                onClicked:panel.save()
            }
            Shortcut { sequences:[StandardKey.Save]; enabled:saveRule.visible && saveRule.enabled; onActivated:saveRule.clicked() }
        }
    }
    ColumnLayout {
        id:site
        visible:panel.sites
        Layout.fillWidth:true; spacing:14
        property string message:""
        property bool failed:false
        property bool saving:false
        readonly property var choices:panel.models.filter(m=>["gpt-transcribe","gpt-live-transcribe","gpt-realtime-whisper",
            "whisper-large-v3-turbo","whisper-large-v3"].includes(m.id) && ["openai","groq"].includes(m.provider))
        readonly property bool dirty:!!address.text.trim() || siteEnter.currentIndex>0 || siteCleanup.currentIndex>0 || speech.currentIndex>0
        function clear() {
            address.clear()
            siteEnter.currentIndex=siteCleanup.currentIndex=speech.currentIndex=0
            message=""
        }
        function save() {
            const rule={pattern:address.text.trim()}
            if (siteEnter.currentIndex>0) rule.autoEnter=siteEnter.currentIndex===2
            if (siteCleanup.visible && siteCleanup.currentIndex>0) rule.cleanup=siteCleanup.currentIndex===2
            const model=choices[speech.currentIndex-1]
            if (model) { rule.provider=model.provider; rule.model=model.id }
            saving=true
            message=""
            panel.host.call("browser.addRule",rule,result=>{
                site.saving=false
                site.failed=!result.saved
                if (result.saved) site.clear()
                site.message=result.error || (result.shared ? "Saved in Browser Mods." : "Saved in this browser.")
            },error=>{ site.saving=false; site.failed=true; site.message=error },true)
        }
        Type { text:"New site rule"; objectName:text; strong:true }
        Info {
            Layout.fillWidth:true
            text:"Applies to this address and its child paths in Chrome or Chromium. Site rules override app settings. Edit saved rules in the Kol extension."
        }
        ColumnLayout {
            enabled:!site.saving
            Layout.fillWidth:true; spacing:12
            Field {
                id:address; objectName:"siteAddress"; Accessible.name:"Site or path"
                Layout.fillWidth:true; placeholderText:"https://example.com/chat"; maximumLength:1024
                onTextEdited:site.message=""
            }
            Setting {
                label:"Transcription"; glyph:"file-text"
                Choice {
                    id:speech; implicitWidth:270
                    model:["Inherit"].concat(site.choices.map(m=>Theme.provider(m.provider)+" · "+m.label))
                }
            }
            Setting {
                label:"Auto-enter"
                help:"Requires verified paste."
                Choice { id:siteEnter; objectName:"siteEnter"; model:["Inherit","Off","On"] }
            }
            Setting {
                visible:!!panel.host.config.featureCleanup
                label:"Cleanup"; glyph:"cleanup"; help:"On sends text to a second model."
                Choice { id:siteCleanup; model:["Inherit","Off","On"] }
            }
            RowLayout {
                Layout.fillWidth:true
                Info {
                    Layout.fillWidth:true
                    text:site.message || "Enter a site and choose at least one override."
                    color:site.message && site.failed ? Theme.warn : Theme.muted
                }
                Tap { text:"Clear"; kind:"quiet"; onClicked:site.clear() }
                Tap {
                    text:"Add site rule"; kind:"primary"
                    enabled:!!address.text.trim() && (siteEnter.currentIndex>0 || speech.currentIndex>0 ||
                                                      siteCleanup.visible && siteCleanup.currentIndex>0)
                    onClicked:site.save()
                }
            }
        }
        Rectangle { Layout.fillWidth:true; implicitHeight:1; color:Theme.line }
        Type { objectName:text; text:"Browser connection"; strong:true }
        Info {
            Layout.fillWidth:true
            text:"Download the Kol extension to install or update it. If it’s already up to date, choose Connect browser."
        }
        RowLayout {
            spacing:8
            Tap { text:"Download extension ZIP"; glyph:"download"; onClicked:setup.start(true) }
            Tap { text:"Connect browser"; glyph:"link"; onClicked:setup.start(false) }
        }
    }
    function discard() { site.clear(); edit(-1) }
    BrowserSetup { id:setup; host:panel.host }
}
