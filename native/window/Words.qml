pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
Panel {
    id: words
    required property var host
    readonly property var cfg: host.config
    readonly property var current: host.models.find(m => m.provider === cfg.provider && m.id === cfg.model)
    readonly property bool supports: !!current?.prompt || (cfg.featureCleanup && cfg.cleanup)

    title: "Names & spelling"
    Info {
        Layout.fillWidth: true
        text: (words.current?.prompt ? (words.cfg.featureCleanup && words.cfg.cleanup ?
                  "Speech recognition and cleanup use these spelling hints." : "Speech recognition uses these spelling hints.") :
              (words.supports ? "Only cleanup uses these spelling hints with this speech model." :
                  "This model doesn’t use hints. Choose a compatible model or turn on cleanup.")) +
              " For a specific correction, use exact replacements."
    }
    // Compose fast additions against the latest submitted list. An older
    // acknowledgement must never clear newer input or roll the list back.
    property var pending: ({})
    function items(key) { return pending[key] || cfg[key] || [] }
    function submit(key, next, done=null) {
        pending[key]=next
        const finish=()=>{
            if (words && words.pending[key]===next) delete words.pending[key]
        }
        host.save({[key]:next}, ()=>{
            finish()
            if (words && done) done()
        },finish)
    }
    function add() {
        const word = field.text.trim()
        const model = scope.currentIndex ? cfg.model : ""
        if (!word) return
        const terms=items("vocabulary")
        if (terms.some(v => v.word === word && v.model === model)) {
            host.flash("Spelling already saved")
            return
        }
        const input=field.text
        submit("vocabulary",terms.concat([{word,model}]),()=>{
            if (field.text===input) field.clear()
        })
    }
    RowLayout {
        enabled: words.supports
        Field { id: field; Layout.fillWidth: true; maximumLength: 128; placeholderText: "Name or term"; onAccepted: words.add() }
        Choice { id: scope; model: ["All compatible models",words.current?.label || "Current model"] }
        Tap { text: "Add"; kind: "primary"; enabled: !!field.text.trim(); onClicked: words.add() }
    }
    Repeater {
        model: words.cfg.vocabulary
        delegate: RowLayout {
            id: rule
            required property var modelData
            required property int index
            Layout.fillWidth: true
            Type { text: rule.modelData.word; Layout.fillWidth: true; wrapMode: Text.Wrap }
            Type { text: rule.modelData.model || "All models"; color: Theme.muted; size: 13 }
            Tap {
                tip: "Remove word"; glyph: "close"; compact: true; kind: "quiet"
                onClicked: words.submit("vocabulary", words.items("vocabulary").filter(v =>
                    v.word!==rule.modelData.word || v.model!==rule.modelData.model))
            }
        }
    }
    Tap {
        id:exact; checkable:true; text:"Exact replacements" + (words.cfg.replacements?.length ? " · "+words.cfg.replacements.length : "")
        glyph:checked ? "down":"next"; kind:"quiet"; alignLeft:true
    }
    Info { visible:exact.checked; Layout.fillWidth:true; text:"Kol replaces matching words locally after transcription and any cleanup. Matches are case-sensitive." }
    RowLayout {
        visible:exact.checked
        Field { id:before; Layout.fillWidth:true; maximumLength:128; placeholderText:"Heard phrase" }
        Type { text:"→" }
        Field { id:after; Layout.fillWidth:true; maximumLength:128; placeholderText:"Replace with" }
        Tap { text:"Add"; enabled:!!before.text.trim() && !!after.text.trim()
            onClicked:{
                const from=before.text, to=after.text
                words.submit("replacements",words.items("replacements").concat([{from:from.trim(),to:to.trim()}]),()=>{
                    if (before.text===from && after.text===to) { before.clear(); after.clear() }
                })
            }
        }
    }
    Repeater {
        model:exact.checked ? words.cfg.replacements || [] : []
        delegate: RowLayout {
            id: pair
            required property int index
            required property var modelData
            Type { Layout.fillWidth:true; wrapMode:Text.Wrap; text:pair.modelData.from+" → "+pair.modelData.to }
            Tap { glyph:"close"; tip:"Remove replacement"; onClicked:words.submit("replacements",words.items("replacements").filter(r=>
                r.from!==pair.modelData.from || r.to!==pair.modelData.to)) }
        }
    }
}
