pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: hint
    required property var host
    required property string provider
    required property bool missing
    required property bool hasOptions
    property bool checking: false
    Layout.fillWidth: true
    visible: missing
    Info {
        Layout.fillWidth: true
        color: Theme.warn
        text: hint.hasOptions ? "Your saved model is unavailable. Choose another model."
            : Theme.modsInstalled && Theme.managed(hint.provider)
            ? "Your selection is saved. In Desktop Mods → AI Providers, check the key and allow Kol for this task."
            : "Your saved provider is unavailable. Check AI providers or choose another provider."
    }
    Tap {
        visible: Theme.modsInstalled && Theme.managed(hint.provider)
        enabled: !hint.checking
        text: hint.checking ? "Checking…" : "Check Desktop Mods again"
        onClicked: {
            hint.checking = true
            hint.host.call("mods.status", {}, data => {
                hint.checking = false
                Theme.discover(data)
                hint.host.flash(hint.missing ? "Still unavailable. Check provider access and model settings." : "Access restored.")
            }, () => { hint.checking = false })
        }
    }
}
