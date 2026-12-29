pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import "ShortcutGuide.mjs" as Guide
ColumnLayout {
    id: panel
    Layout.fillWidth:true
    spacing:16
    required property bool sites
    readonly property string keyField:sites ? "pattern" : "app"
    readonly property string group:sites ? "siteRules" : "appRules"
    required property var host
    readonly property var route:host.status.route
    readonly property var profiles:host.config.profiles || []
    readonly property var cleanups:host.config.cleanupProfiles || []
    readonly property var presets:(host.profileData?.overlayDefaults || []).filter(row=>row.id===overlayId).concat(host.config.overlayPresets || [])
    property string profileId:""
    property string cleanupId:""
    property string overlayId:""
    property string delivery:""
    property string language:""
    property string micId:""
    readonly property var devices:host.enabledMics || host.devices || []
    readonly property var destinations:["","paste","copy","history"]
    readonly property string inherited: Guide.ruleDelivery(host.config, profileId)
    readonly property string destination: delivery || (sites ? "" : inherited)
    readonly property bool simplePaste: (host.config.plasmaPaste==="copy" ? host.defaultPasteMode :
                                          host.config.plasmaPaste)==="simple"
    readonly property bool advanced:!!(profileId || cleanupId || overlayId || delivery || language || micId)
    readonly property bool validLanguage:!language || /^(auto|[a-z]{2})$/.test(language)
    readonly property var additional: Object.keys(original).filter(field =>
        ![keyField,"profile","overlayPreset","cleanupProfile","delivery","language","device","provider","model","cleanup",
          "cleanupModel","cleanupProvider","screenMode","effort","serviceTier","cleanupPrompt","autoEnter"].includes(field))
    Component.onCompleted: {
        if(!sites && host.settingsPage===6 && host.status.lastApp) {
            const index=rules.findIndex(r=>r.app.toLowerCase()===host.status.lastApp.toLowerCase())
            if(index>=0)edit(index)
            else address.text=host.status.lastApp
        }
    }
    property bool modified:false
    property var pendingRule:null
    property bool creating:false
    enabled:!creating
    readonly property bool existing: editing >= 0 && address.text.trim()===original[keyField]
    readonly property bool dirty: modified && !(existing && canSave)
    function changed() { host.afterSave=null; modified=true; debounce.restart() }
    function flush() { if (existing && modified && canSave) save() }
    Timer { id:debounce; interval:350; onTriggered:panel.flush() }
    readonly property bool canSave:validLanguage && !creating && !!address.text.trim() && prompt.text.trim().length <= 8192 &&
                                  !rules.some((r,i)=>i!==editing && (sites ? r.pattern===address.text.trim() : r.app.toLowerCase()===address.text.trim().toLowerCase())) &&
                                  (advanced || additional.length>0 || enter.currentIndex>0 || !!speechProvider || cleanup.currentIndex>0 || missingWriter || image.currentIndex>0)

    readonly property var rules: host.config[group] || []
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
        address.text = r[keyField] || ""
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
        const item={[keyField]:address.text.trim()}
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
        host.save({[group]:next},()=>{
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
    function switchRule(index,pattern="") {
        const load=()=>{
            panel.edit(index)
            if (index<0 && pattern) address.text=pattern
        }
        if (modified && !(existing && canSave)) host.ask("Discard edits","Replace the unfinished rule?",load,true)
        else { flush(); host.whenSaved(load) }
    }
    Info {
        Layout.fillWidth:true; visible:!!panel.route?.origin
        text:visible ? "Last setup · "+panel.route.origin+" · "+Theme.provider(panel.route.provider)+" · "+panel.route.model+
            (panel.host.config.featureCleanup ? " · Cleanup "+(panel.route.cleanup?"on":"off") : "")+
            (panel.route.delivery==="history" ? " · History only" : panel.route.delivery==="copy" ? " · Copy to clipboard" :
             " · Auto-enter "+(panel.route.enter?"on":"off")) : ""
    }
    Info { Layout.fillWidth:true; text:panel.sites ?
        "Site rules include child paths in Chrome and Chromium. They apply after app and extension rules. More specific paths take priority." :
        "Dictate once, then use the detected app. Kol applies your active profile, the app’s profile, then individual overrides. Site rules apply last in Chrome." }
    Repeater {
        model:panel.rules
        delegate: RowLayout {
            required property var modelData
            required property int index
            Layout.fillWidth:true
            Type { text:parent.modelData[panel.keyField]; Layout.fillWidth:true; elide:Text.ElideRight }
            Tap { text:"Edit"; glyph:"edit"; onClicked:panel.switchRule(parent.index) }
            Tap { text:"Remove"; glyph:"trash"; kind:"quiet"; enabled:!panel.modified && !panel.pendingRule; onClicked:{
                const next=panel.rules.slice()
                next.splice(parent.index,1)
                panel.host.ask("Remove rule",panel.sites ? "Remove this site’s overrides?" : "Remove this app’s overrides?",
                               ()=>panel.host.save({[panel.group]:next},()=>panel.edit(-1)),true)
            }}
        }
    }
    Type {
        text:panel.sites ? (panel.editing<0 ? "New site rule" : "Edit site rule") :
                          (panel.editing<0 ? "New rule" : "Edit rule")
        objectName:panel.sites ? "New site rule" : "New rule"
        strong:true
    }
    RowLayout {
        Field {
            id:address
            objectName:panel.sites ? "siteAddress" : "appAddress"
            Accessible.name:panel.sites ? "Site or path" : "Application ID or executable"
            placeholderText:panel.sites ? "https://example.com/chat" : "Application ID or executable"
            Layout.fillWidth:true
            maximumLength:1024
            onTextEdited:panel.changed()
        }
        Tap { text:"Use last app"; visible:!panel.sites; enabled:!!panel.host.status.lastApp; onClicked:{address.text=panel.host.status.lastApp;panel.changed()} }
    }
    Setting {
        label:"Settings profile"; glyph:"layers"
        help:panel.profiles.length ? (panel.sites ? "Inherit the app and broader site settings or choose a profile." :
              "Inherit settings from the toolbar profile unless you override them here.") :
              "Choose New settings profile from the Global settings menu."
        Choice {
            enabled:!!panel.profiles.length
            model:[panel.sites ? "Inherit" : "Use active profile"].concat(panel.profiles.map(row=>row.name))
            currentIndex:panel.profiles.findIndex(row=>row.id===panel.profileId)+1
            onActivated:i=>{panel.profileId=panel.profiles[i-1]?.id || ""; panel.changed()}
        }
    }
    Setting {
        label:"Overlay preset"; glyph:"wave"
        Choice {
            model:["Inherit","Default"].concat(panel.presets.map(row=>row.name))
            currentIndex:!panel.overlayId ? 0 : panel.presets.findIndex(row=>row.id===panel.overlayId)+2
            onActivated:i=>{panel.overlayId=i===1 ? "personal" : panel.presets[i-2]?.id || ""; panel.changed()}
        }
    }
    Setting {
        label:"Delivery"; glyph:"send"
        help:panel.delivery==="paste" ? "Always paste here, even if the default changes. Requires system access." : ""
        Choice {
            model:[panel.sites ? "Inherit" : "Inherit · "+({paste:"Paste",copy:"Copy",history:"History"})[panel.inherited],
                   "Paste at cursor","Copy only","Save to history only"]
            currentIndex:panel.destinations.indexOf(panel.delivery)
            onActivated:i=>{panel.delivery=panel.destinations[i]; panel.changed()}
        }
    }
    Setting { label:"Auto-enter"; glyph:"keyboard"; help:["copy","history"].includes(panel.destination) ? "Auto-enter requires paste delivery." : "Applies to Stop using rules. Site rules take priority over app rules. Chrome requires Kol’s extension."
        Choice { id:enter; objectName:panel.sites ? "siteEnter" : "appEnter"; onActivated:panel.changed(); model:["Inherit","Off","On"] }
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
        Choice { id:cleanup; objectName:panel.sites ? "siteCleanup" : "appCleanup"; onActivated:panel.changed(); model:["Inherit","Off","On"] }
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
        visible:!!panel.host.config.featureCleanup && panel.host.config.featureScreenshots!==false
        active:!!panel.host.config.screenEnabled && cleanup.currentIndex!==1
        help:!panel.host.config.screenEnabled ? "Disabled by the master switch in Cleanup." : "When you switch here during dictation, only an explicit screenshot choice captures a new image for cleanup."
        Choice {
            id:image; objectName:panel.sites ? "siteScreen" : "appScreen"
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
                 panel.canSave ? "" : panel.sites ? "Enter a site and choose at least one override." : "Enter an app and choose at least one override."
        }
        Tap {
            text:panel.editing>=0 ? "New rule" : "Clear"; kind:"quiet"
            onClicked:panel.switchRule(-1)
        }
        Tap {
            id:saveRule
            visible:!panel.existing
            text:panel.editing>=0 ? "Rename rule" : panel.sites ? "Add site rule" : "Add rule"
            kind:"primary"; enabled:panel.canSave
            onClicked:panel.save()
        }
        Shortcut { sequences:[StandardKey.Save]; enabled:saveRule.visible && saveRule.enabled; onActivated:saveRule.clicked() }
    }
}
