pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
ColumnLayout {
    id: root
    required property var host
    readonly property var cfg: host.config
    property var access: ({})
    property bool testing: false
    property var imports: []
    spacing: 16
    function add(row) {
        host.call("provider.add",row,data=>{
            host.setSnapshot(data)
            if(row.source==="local") name.text=base.text=speech.text=rewrite.text=""
            host.flash("Saved. Select this provider in Dictation or Cleanup.")
        })
    }
    Panel {
        title:"AI providers"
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
    Repeater {
        model:[{id:"openai"},{id:"groq"}].concat(root.cfg.customProviders || [])
        delegate: Panel {
            id: row
            required property var modelData
            readonly property string key:modelData.id
            readonly property string sourceKey:key+"Source"
            title:Theme.provider(key)
            Setting {
                visible:!row.modelData.base
                label:"Access"
                Choice {
                    model:["My API key","Desktop Mods"]
                    currentIndex: root.cfg[row.sourceKey]==="mods"?1:0
                    onActivated:i=>root.host.save({sourceChosen:true,[row.sourceKey]:i?"mods":"local"})
                }
            }
            Info { visible:!!row.modelData.base; Layout.fillWidth:true; text:row.modelData.base || "" }
            KeySetup {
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
                visible: !row.modelData.base || !!row.modelData.speech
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
                    text: sample.running ? "Testing…" : "Test provider"
                    enabled: !root.testing && !!sample.modelId
                    onClicked: sample.test()
                }
            }
            Tap {
                visible:!!row.modelData.base; text:"Remove provider"; kind:"delete"
                onClicked:root.host.ask("Remove provider","Switch away from this provider and its rules first. Saved wallet keys are not deleted.",()=>root.host.save({customProviders:root.cfg.customProviders.filter(c=>c.id!==row.key)}),true)
            }
        }
    }
    Panel {
        title:"Add OpenAI-compatible provider"
        Info { Layout.fillWidth:true; text:"Use a trusted base URL, including /v1 if needed. Add at least one model. Only send audio or text to a service you trust. For shared keys, configure the endpoint in Desktop Mods and import it above." }
        Field { id:name; Layout.fillWidth:true; placeholderText:"Display name" }
        Field { id:base; Layout.fillWidth:true; placeholderText:"https://example.org/v1" }
        Field { id:speech; Layout.fillWidth:true; placeholderText:"Dictation model ID · audio/transcriptions" }
        Field { id:rewrite; Layout.fillWidth:true; placeholderText:"Cleanup model ID · chat/completions" }
        Tap {
            text:"Add provider"
            enabled:!!name.text.trim() && !!base.text.trim() && !!(speech.text.trim() || rewrite.text.trim())
            onClicked:root.add({source:"local",name:name.text.trim(),base:base.text.trim().replace(/\/+$/,""),speech:speech.text.trim(),text:rewrite.text.trim()})
        }
    }
}
