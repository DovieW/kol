pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: dialog
    required property var host
    signal draftChanged(var config)
    property string providerId: ""
    property string endpoint: ""
    property string username: ""
    property bool configured: false
    property bool resolving: false
    property bool saving: false
    property string error: ""
    readonly property bool member: account.currentIndex === 1
    readonly property bool custom: identity.currentIndex === 1
    readonly property string identifier: custom ? manual.text.trim() : username
    readonly property string aliasText: organization.text.trim()
    readonly property bool valid: acceptable(identifier) && (!member || acceptable(aliasText))
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(490, parent.width-32)
    padding: 22
    modal: true
    focus: true
    closePolicy: saving ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
    enter: Appear {}
    background: Rectangle { color: Theme.paper; radius: 16; border.color: Theme.line }

    function acceptable(value) {
        return /^[\x20-\x7e]{1,256}$/.test(value)
    }
    function edit(id, url, config) {
        providerId = id
        endpoint = url
        configured = !!config
        account.currentIndex = config?.organization ? 1 : 0
        organization.text = config?.organization || ""
        identity.currentIndex = config?.identity === "custom" ? 1 : 0
        manual.text = config?.id || ""
        error = ""
        open()
        if (!username && !resolving) {
            resolving = true
            host.call("provider.username", {}, name => {
                username = name
                resolving = false
            }, () => resolving = false, true)
        }
    }
    function apply(config) {
        if (!providerId) {
            draftChanged(config)
            close()
            return
        }
        const providers = host.config.customProviders.slice()
        const index = providers.findIndex(p => p.id === providerId && p.base === endpoint && p.source === "local")
        if (index < 0) {
            error = "This provider has changed. Reopen its settings and try again."
            return
        }
        const provider = Object.assign({}, providers[index])
        if (config) provider.litellm = config
        else delete provider.litellm
        providers[index] = provider
        saving = true
        host.save({customProviders:providers}, () => {
            saving = false
            close()
        }, message => { saving = false; error = message })
    }
    contentItem: ColumnLayout {
        spacing: 14
        enabled: !dialog.saving
        Type { size: 19; strong: true; text: "LiteLLM budgets" }
        Info {
            Layout.fillWidth: true
            text: dialog.member
                ? "Set a default member budget in LiteLLM first. Kol sends the organization alias and member ID with each request."
                : "Set the customer’s spending limit in LiteLLM first. Kol sends the customer ID with each request."
        }
        Type {
            Layout.fillWidth: true
            visible: !!dialog.endpoint
            text: dialog.endpoint
            color: Theme.muted
            size: 13
        }
        Setting {
            label: "Track spending by"
            Choice {
                id: account
                objectName: "budgetAccount"
                model: ["Customer", "Organization member"]
            }
        }
        Setting {
            visible: dialog.member
            label: "Organization alias"
            Field {
                id: organization
                objectName: "budgetOrg"
                Layout.preferredWidth: 200
                placeholderText: "Alias in LiteLLM"
                Accessible.name: "Organization alias"
            }
        }
        Setting {
            label: dialog.member ? "Member ID" : "Customer ID"
            Choice {
                id: identity
                objectName: "budgetIdentity"
                model: ["System username", "Custom ID"]
            }
        }
        Field {
            id: manual
            objectName: "budgetId"
            visible: dialog.custom
            Layout.fillWidth: true
            placeholderText: dialog.member ? "Unique member ID" : "Customer ID in LiteLLM"
            Accessible.name: placeholderText
        }
        Info {
            Layout.fillWidth: true
            visible: !dialog.custom
            text: dialog.username ? "On this computer, Kol will send “"+dialog.username+"”."
                : dialog.resolving ? "Looking up your username…" : "Username unavailable. Choose Custom ID."
            color: dialog.username || dialog.resolving ? Theme.muted : Theme.red
        }
        Info {
            Layout.fillWidth: true
            visible: !!text
            color: Theme.red
            text: dialog.error || ((dialog.member && dialog.aliasText && !dialog.acceptable(dialog.aliasText))
                || (dialog.custom && dialog.identifier && !dialog.acceptable(dialog.identifier))
                ? "Use 1–256 printable ASCII characters per field." : "")
        }
        RowLayout {
            Layout.fillWidth: true
            Tap {
                visible: dialog.configured
                text: "Disable"
                kind: "delete"
                onClicked: dialog.apply(null)
            }
            Item { Layout.fillWidth: true }
            Tap { text: "Cancel"; onClicked: dialog.close() }
            Tap {
                objectName: "saveBudget"
                text: dialog.configured ? "Save" : "Enable"
                kind: "primary"
                enabled: dialog.valid
                onClicked: {
                    const config = dialog.custom ? {identity:"custom", id:dialog.identifier} : {identity:"username"}
                    if (dialog.member) config.organization = dialog.aliasText
                    dialog.apply(config)
                }
            }
        }
    }
}
