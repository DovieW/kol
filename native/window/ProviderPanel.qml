pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
ColumnLayout {
    id: root
    required property var host
    readonly property var cfg: host.config
    property var access: ({})
    property var draftBudget: null
    readonly property bool dirty:!!(name.text || base.text || speech.text || rewrite.text || draftBudget || configUrl.text)
    readonly property var organization: (cfg.customProviders || []).find(p => p.work)
    readonly property var syncStatus: host.status?.organization || {}
    property var fileAccess:null
    property bool checkedFiles:false
    Component.onDestruction: if (checkedFiles && host) host.call("workbench.detach")
    property bool testing: false
    property var imports: []
    spacing: 16
    function showIntegration() { integration.checked=true }
    function add(row) {
        host.call("provider.add",row,data=>{
            host.setSnapshot(data)
            if(row.source==="local") {
                name.text=base.text=speech.text=rewrite.text=""
                images.checked=false
                draftBudget=null
            }
            host.flash("Saved. Select this provider in Dictation or Cleanup.")
        })
    }
    LiteLLMBudget {
        id: budget
        host: root.host
        onDraftChanged: config => root.draftBudget = config
    }
    component BudgetSetting: Setting {
        id: link
        property string providerId: ""
        required property string endpoint
        required property var config
        objectName: "litellm-"+providerId
        label: "LiteLLM budgets"
        help: !config ? "Send a customer ID to a LiteLLM gateway."
            : (config.organization ? config.organization+" · " : "Customer · ")
              + (config.identity==="username" ? "System username" : config.id)
        Tap {
            text: link.config ? "Edit…" : "Set up…"
            onClicked: budget.edit(link.providerId, link.endpoint, link.config)
        }
    }
    Panel {
        visible: Theme.modsInstalled
        Tap {
            id: integration; objectName:text
            text:"Desktop Mods"
            kind:"quiet"; checkable:true; glyph:checked?"down":"next"; alignLeft:true
            Layout.fillWidth:true
        }
        ColumnLayout {
            visible:integration.checked; spacing:12; Layout.fillWidth:true
            Tap {
                text:"Check file permissions"
                visible:!!root.cfg.featureFiles || !!root.cfg.featureYouTube
                onClicked:{root.checkedFiles=true;root.host.call("workbench.providers",{},data=>root.fileAccess=data.providers || {})}
            }
            Info { Layout.fillWidth:true; text:"Desktop Mods keeps its own keys. Grant Kol for dictation and cleanup, and transcribe for files. Browser Mods shares site rules, not keys." }
            Tap {
                text:"Check Desktop Mods"
                onClicked:root.host.call("mods.status",{},data=>{
                    root.access=data
                    Theme.discover(data)
                    const rows=data.providers
                    root.imports=Object.values(rows).filter(r=>r.base && r.configured && r.granted)
                    const ready=["openai","groq"].filter(id=>rows[id]?.configured && rows[id]?.granted)
                    if(ready.some(id=>root.cfg[id+"Source"]!=="mods")) {
                        const patch={sourceChosen:true}
                        for(const id of ready) patch[id+"Source"]="mods"
                        root.host.ask("Use shared keys","Use Desktop Mods for "+ready.map(id=>Theme.provider(id)).join(" and ")+" in Dictation and Cleanup?",()=>root.host.save(patch))
                    } else if(ready.length) root.host.flash("Desktop Mods access refreshed.")
                    else root.host.flash("Connected. Only granted providers with saved keys can be used.")
                })
            }
            Repeater {
                model:Object.keys(Theme.accounts).filter(key=>key.startsWith("mods:"))
                delegate: Info {
                    required property string modelData
                    Layout.fillWidth:true
                    leadingIcon:Theme.providerIcon(modelData)
                    text: Theme.provider(modelData)+" · "+[Theme.options(modelData,"transcribe").length?"Dictation":"",Theme.options(modelData,"text").length?"Cleanup":""].filter(Boolean).join(", ")
                }
            }
            Repeater {
                model:root.imports
                delegate: Tap {
                    required property var modelData
                    text:"Import " + modelData.models.text[0]
                    tip:modelData.base
                    onClicked:root.add({source:"mods",base:modelData.base,name:modelData.models.text[0],speech:"",text:modelData.models.text[0]})
                }
            }
        }
    }
    Repeater {
        model:[{id:"openai"},{id:"groq"}].concat((root.cfg.customProviders || [])
            .filter(row => root.cfg.featureMods !== false || row.source !== "mods"))
        delegate: Panel {
            id: row
            objectName: "provider-"+key
            required property var modelData
            readonly property string key:modelData.id
            readonly property string sourceKey:key+"Source"
            title:Theme.provider(key)
            glyph:Theme.providerIcon(key)
            Info {
                Layout.fillWidth:true
                visible:root.cfg.provider===row.key
                text:"Selected for dictation · "+root.cfg.model
            }
            Info {
                Layout.fillWidth:true
                visible:Theme.modsInstalled && setup.external && !row.modelData.base
                text:"Desktop Mods · Dictation: "+(Theme.options(row.key,"transcribe").length?"available":"unavailable")
                    +" · Cleanup: "+(Theme.options(row.key,"text").length?"available":"unavailable")
                    +" · Files: "+(!root.fileAccess?"not checked":root.fileAccess[row.key]?.configured && root.fileAccess[row.key]?.granted && root.fileAccess[row.key]?.models?.transcribe?.length?"available":"unavailable")
            }
            Setting {
                visible:Theme.modsInstalled && !row.modelData.base
                label:"Access"
                Choice {
                    model:["My API key","Desktop Mods"]
                    currentIndex: root.cfg[row.sourceKey]==="mods"?1:0
                    onActivated:i=>root.host.save({sourceChosen:true,[row.sourceKey]:i?"mods":"local"})
                }
            }
            Setting {
                visible: !Theme.modsInstalled && setup.external
                label:"Shared provider unavailable"
                help:"Your saved provider connection could not be found."
                Tap {
                    visible:!row.modelData.base
                    text:"Use my API key"; glyph:"key-round"
                    onClicked:root.host.save({sourceChosen:true,[row.sourceKey]:"local"})
                }
            }
            Info { visible:!!row.modelData.base; Layout.fillWidth:true; text:row.modelData.base || "" }
            ColumnLayout {
                visible: !!row.modelData.work
                Layout.fillWidth: true
                spacing: 12
                Setting {
                    label: "Sync organization settings"
                    help: row.modelData.work?.url || ""
                    Toggle {
                        objectName: "organization-sync"
                        enabled: row.modelData.work?.features === undefined
                        checked: !!row.modelData.work?.sync
                        onClicked: {
                            const work = Object.assign({}, row.modelData.work, {sync: checked})
                            const updated = Object.assign({}, row.modelData, {work})
                            root.host.save({customProviders: root.cfg.customProviders.map(p => p.id === row.key ? updated : p)})
                        }
                    }
                }
                Setting {
                    visible: !!row.modelData.work?.sync
                    label: root.syncStatus.checking ? "Checking for changes…" :
                           root.syncStatus.error ? "Using the last saved settings" :
                           root.syncStatus.checkedAt ? "Checked " + Theme.date(root.syncStatus.checkedAt) : "Automatic updates"
                    help: root.syncStatus.error || "Kol checks every 15 minutes when idle."
                    Tap {
                        text: "Check now"
                        enabled: !root.syncStatus.checking && !root.host.status?.busy
                        onClicked: root.host.call("organization.refresh")
                    }
                }
                Setting {
                    label: "Suggested models"
                    help: [row.modelData.speech, row.modelData.text].filter(Boolean).join(" · ")
                    Tap {
                        text: "Use defaults"
                        onClicked: root.host.ask("Use suggested models",
                            "Follow the organization’s suggested models in Global settings. Your profiles, rules and cleanup switch will stay as they are.",
                            () => root.host.call("organization.defaults", {id:row.key}, data => root.host.setSnapshot(data)))
                    }
                }
            }
            BudgetSetting {
                visible: row.modelData.source==="local" && !!row.modelData.base
                providerId: row.key
                endpoint: row.modelData.base || ""
                config: row.modelData.litellm || null
            }
            Info {
                visible: !!row.modelData.work?.managedKey && !!row.modelData.work?.sync
                Layout.fillWidth: true
                text: row.modelData.work?.features ? "Your organization manages the key and feature settings." :
                          "Your organization supplies the API key. Pause sync to use your own key."
            }
            KeySetup {
                visible: !row.modelData.work?.managedKey || !row.modelData.work?.sync
                id: setup
                host:root.host
                provider:row.key
                external:(row.modelData.source || root.cfg[row.sourceKey])==="mods"
                overview:root
                task:row.modelData.text ? "text":"transcribe"
                selectedModel:row.modelData.text || (root.cfg.provider===row.key ? root.cfg.model : "")
                canAdopt:!row.modelData.base
            }
            Setting {
                id: sample
                readonly property var choices: (root.host.models || []).filter(m=>m.provider===row.key && !m.live)
                readonly property string modelId: choices.find(m=>m.id===setup.selectedModel)?.id
                    || choices.find(m=>m.id===setup.suggestion?.model)?.id || choices[0]?.id || ""
                property string result: ""
                property bool running: false
                visible: (!setup.external || Theme.modsInstalled) && (!row.modelData.base || !!row.modelData.speech)
                label: "Test transcription"
                help: !modelId ? "Check access to a transcription model first."
                    : modelId + " · Sends a short “Hello” sample. Charges may apply."
                      + (result ? "\n" + result : "")
                function test() {
                    if (root.testing || !modelId) return
                    const params = {provider:row.key, model:modelId, source:setup.external ? "mods":"local"}
                    root.testing = running = true
                    result = ""
                    function finish(message) {
                        root.testing = running = false
                        if (modelId === params.model && (setup.external ? "mods":"local") === params.source)
                            result = message
                    }
                    root.host.call("provider.test", params, text=>finish("Received “" + text + "”"), finish, true)
                }
                onModelIdChanged: result = ""
                Tap {
                    glyph:"play"
                    text: sample.running ? "Testing…" : "Test sample"
                    enabled: !root.testing && !!sample.modelId
                    onClicked: sample.test()
                }
            }
            Setting {
                visible:!!root.cfg.featureCleanup && row.modelData.source==="local" && !!row.modelData.text
                label:"Accepts image input"
                help:"For "+(row.modelData.text || "this model")+". Screenshot sharing is controlled separately in Cleanup."
                Toggle {
                    checked:!!row.modelData.imageInput
                    onClicked: {
                        const updated=Object.assign({},row.modelData,{imageInput:checked})
                        root.host.save({customProviders:root.cfg.customProviders.map(c=>c.id===row.key?updated:c)})
                    }
                }
            }
            Tap {
                visible:!!row.modelData.base && !(row.modelData.work && root.syncStatus.enrollmentRequired); text:"Remove provider"; kind:"delete"
                onClicked:root.host.ask("Remove provider","Switch away from this provider and its rules first. Saved wallet keys are not deleted.",()=>root.host.save({customProviders:root.cfg.customProviders.filter(c=>c.id!==row.key)}),true)
            }
        }
    }
    Panel {
        visible: !root.organization && !root.syncStatus.pending
        title: "Connect an organization"
        Info {
            Layout.fillWidth: true
            text: "Add a work provider from a trusted settings URL. You can still choose your own models."
        }
        Field {
            id: configUrl
            objectName: "organization-url"
            Layout.fillWidth: true
            placeholderText: "https://config.example.org"
            enabled: !root.syncStatus.checking
        }
        Tap {
            text: root.syncStatus.checking ? "Connecting…" : "Connect organization"
            enabled: !!configUrl.text.trim() && !root.syncStatus.checking && !root.host.status?.busy
            onClicked: {
                const url = configUrl.text.trim()
                root.host.ask("Trust this organization?",
                    url + " can supply an API key and change the gateway that receives your work key and dictation when you use this provider. Connecting keeps your current model selections.",
                    () => root.host.call("organization.connect", {url}, result => {
                        configUrl.clear()
                        root.host.flash(result?.managedKey
                            ? "Work key saved. Choose Use defaults or pick a model."
                            : "Work provider added. Save its API key, then choose Use defaults or pick a model.")
                    }))
            }
        }
    }
    Panel {
        title:"Add OpenAI-compatible provider"
        Info { Layout.fillWidth:true; text:"Use a trusted base URL, including /v1 if needed. Add at least one model. Only send audio or text to a service you trust." + (Theme.modsInstalled ? " For shared keys, configure the endpoint in Desktop Mods and import it above." : "") }
        Field { id:name; Layout.fillWidth:true; placeholderText:"Display name" }
        Field { id:base; Layout.fillWidth:true; placeholderText:"https://example.org/v1" }
        Field { id:speech; Layout.fillWidth:true; placeholderText:"Dictation model ID · audio/transcriptions" }
        Field { id:rewrite; visible:!!root.cfg.featureCleanup; Layout.fillWidth:true; placeholderText:"Cleanup model ID · chat/completions" }
        Setting {
            visible:!!rewrite.text.trim() && !!root.cfg.featureCleanup
            label:"Accepts image input"
            help:"Only enable this if the cleanup model supports images. Screenshot sharing is controlled separately in Cleanup."
            Toggle { id:images; checked:false }
        }
        BudgetSetting {
            endpoint: base.text.trim()
            config: root.draftBudget
        }
        Tap {
            text:"Add provider"
            enabled:!!name.text.trim() && !!base.text.trim() && !!(speech.text.trim() || rewrite.text.trim())
            onClicked:{
                const item={source:"local",name:name.text.trim(),base:base.text.trim().replace(/\/+$/,""),speech:speech.text.trim(),text:rewrite.text.trim()}
                if (item.text && images.checked && root.cfg.featureCleanup) item.imageInput=true
                if (root.draftBudget) item.litellm=root.draftBudget
                root.add(item)
            }
        }
    }
}
