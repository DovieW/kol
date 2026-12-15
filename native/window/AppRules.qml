pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
Panel {
    id: panel
    title: "App rules"
    Info { Layout.fillWidth:true; text:"Use the Kol extension alone, or enable Browser Mods sharing in its popup. Save the matching build to Downloads. In chrome://extensions turn on Developer mode, choose Load unpacked and select that folder. Keep the folder in place." }
    Tap { text:"Download compatible extension"; onClicked:panel.host.call("browser.export",{},()=>panel.host.flash("Saved in Downloads. Load unpacked in Chrome, then connect.")) }
    Tap {
        text:"Connect Chrome / Chromium"
        onClicked:panel.host.ask("Connect browser","Register Kol’s local helper for the Kol extension in this user account?",()=>panel.host.call("browser.install",{},()=>panel.host.flash("Registered. Reconnect in the Kol extension.")))
    }
    required property var host
    readonly property var rules: host.config.appRules || []
    readonly property var models: host.models
    property int editing: -1
    function edit(i) {
        editing = i
        const r = rules[i] || {}
        app.text = r.app || ""
        enter.currentIndex = r.autoEnter === undefined ? 0 : r.autoEnter ? 2 : 1
        speech.currentIndex = models.findIndex(m=>m.id === r.model && m.provider === r.provider)+1
        cleanup.currentIndex = r.cleanup === undefined ? 0 : r.cleanup ? 2 : 1
        rewrite.currentIndex = [""].concat(Theme.rewrites).indexOf(r.cleanupProvider || "")
        writing.selected = r.cleanupModel || "gpt-6-luna"
        writing.effort = r.effort || "auto"
        writing.tier = r.serviceTier || "default"
        prompt.text = r.cleanupPrompt || ""
    }
    function save() {
        const next=rules.slice()
        const item={app:app.text.trim()}
        if(enter.currentIndex) item.autoEnter=enter.currentIndex===2
        if(speech.currentIndex>0) {
            const selected=models[speech.currentIndex-1]
            item.provider=selected.provider
            item.model=selected.id
        }
        if(cleanup.currentIndex) item.cleanup=cleanup.currentIndex===2
        if(item.cleanup) {
            if(rewrite.currentIndex) {
                item.cleanupProvider=Theme.rewrites[rewrite.currentIndex-1]
                item.cleanupModel=writing.selected
                item.serviceTier=writing.tier
                item.effort=writing.effort
            }
            if(prompt.text.trim()) item.cleanupPrompt=prompt.text.trim()
        }
        next[editing<0 ? next.length : editing]=item
        host.save({appRules:next},()=>edit(-1))
    }
    Info { Layout.fillWidth:true; text:"Dictate once in the app, then use its detected name. Site rules in the Kol extension take priority in Chrome." }
    Repeater {
        model:panel.rules
        delegate: RowLayout {
            required property var modelData
            required property int index
            Layout.fillWidth:true
            Type { text:parent.modelData.app; Layout.fillWidth:true; elide:Text.ElideRight }
            Tap { text:"Edit"; onClicked:panel.edit(parent.index) }
            Tap { text:"Remove"; kind:"quiet"; onClicked:{
                const next=panel.rules.slice()
                next.splice(parent.index,1)
                panel.host.save({appRules:next},()=>panel.edit(-1))
            }}
        }
    }
    Type { text:panel.editing<0?"New rule":"Edit rule"; strong:true }
    RowLayout {
        Field { id:app; Layout.fillWidth:true; placeholderText:"Application ID or executable"; maximumLength:200 }
        Tap { text:"Use last app"; enabled:!!panel.host.status.lastApp; onClicked:app.text=panel.host.status.lastApp }
    }
    Setting { label:"Auto-enter"; help:"Send after verified paste on toggle stop. Chrome requires Kol’s extension."
        Choice { id:enter; model:["Default","Off","On"] }
    }
    Setting { label:"Transcription"; Choice { id:speech; implicitWidth:270; model:["Default"].concat(panel.models.map(m=>Theme.provider(m.provider)+" · "+m.label)) } }
    Setting { label:"Rewrite"; help:"On sends text to a second model."
        Choice { id:cleanup; model:["Default","Off","On"] }
    }
    Setting { label:"Rewrite provider"; visible:cleanup.currentIndex===2
        Choice { id:rewrite; onActivated:i=>{writing.selected=Theme.firstModel(Theme.rewrites[i-1]);writing.tier="default";writing.effort="auto"}; model:["Default"].concat(Theme.rewrites.map(id=>Theme.provider(id))) }
    }
    RewriteChoices {
        useNative:true
        id:writing
        visible:cleanup.currentIndex===2 && rewrite.currentIndex>0
        provider:Theme.rewrites[rewrite.currentIndex-1] || "openai"
        onPicked:(name,speed,level)=>{selected=name;tier=speed;effort=level}
    }
    Type { text:"Instructions (blank uses default)"; visible:cleanup.currentIndex===2 }
    Area { id:prompt; visible:cleanup.currentIndex===2; Layout.fillWidth:true; Layout.minimumHeight:82 }
    RowLayout {
        Layout.alignment:Qt.AlignRight
        Tap { text:"Cancel"; visible:panel.editing>=0; onClicked:panel.edit(-1) }
        Tap { text:"Save rule"; kind:"primary"; enabled:!!app.text.trim() && (enter.currentIndex>0 || speech.currentIndex>0 || cleanup.currentIndex>0); onClicked:panel.save() }
    }
}
