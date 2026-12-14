pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Panel {
    id: words
    required property var host
    readonly property var cfg: host.config
    readonly property var current: host.models.find(m => m.id === cfg.model)
    readonly property bool supports: !!current?.prompt
    opacity: supports ? 1 : .55
    title: "Vocabulary"
    Info {
        Layout.fillWidth: true
        text: words.supports ? "Give your model spelling hints for names and uncommon terms. These are sent to the provider with each matching dictation, not applied as replacements." : "This model doesn’t accept spelling hints."
    }
    function add() {
        const word = field.text.trim()
        const model = scope.currentIndex ? cfg.model : ""
        if (!word) return
        if (cfg.vocabulary.some(v => v.word === word && v.model === model)) {
            host.flash("Already in your vocabulary")
            return
        }
        host.save({vocabulary:cfg.vocabulary.concat([{word,model}])}, () => field.clear())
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
            enabled: words.supports
            Type { text: rule.modelData.word; Layout.fillWidth: true; wrapMode: Text.Wrap }
            Type { text: rule.modelData.model || "All models"; color: Theme.muted; size: 13 }
            Tap {
                tip: "Remove word"; glyph: "close"; compact: true; kind: "quiet"
                onClicked: words.host.save({vocabulary:words.cfg.vocabulary.filter((_,i) => rule.index !== i)})
            }
        }
    }
    HoverHandler { id: hover }
    ToolTip.visible: hover.hovered && !supports
    ToolTip.text: "This model doesn’t accept spelling hints."
}
