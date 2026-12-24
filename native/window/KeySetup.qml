import QtQuick
import QtQuick.Layouts
ColumnLayout {
    id: root
    required property var host
    required property string provider
    property bool external: false
    property var state: ({})
    property string task: "transcribe"
    property string selectedModel: task === "text" ? host.config.cleanupModel : host.config.model
    property var fileWorkbench: null
    signal fileDefault(string providerId, string modelId)
    property bool canAdopt: true
    signal adopted()
    property var overview: null
    readonly property var access: overview ? overview.access : external && !fileWorkbench && !state.providers ? {providers:Theme.accounts} : state
    readonly property var permission: external ? access.providers?.[provider] || null : null
    readonly property var suggestion: {
        const pick = access.defaults?.[task]
        if (!external || !pick || (overview && pick.provider !== provider)) return null
        if (!fileWorkbench && pick.provider.startsWith("custom-")) return null
        const account = access.providers?.[pick.provider]
        return account?.granted && account.configured && account.models?.[task]?.includes(pick.model) ? pick : null
    }
    readonly property string modsHelp: overview && !access.providers ? "Check access to see available models."
        : !permission ? fileWorkbench ? "Grant transcribe under AI Providers in Desktop Mods for file requests." : "Grant this build under AI Providers in Desktop Mods. No local key or fallback is used."
        : !permission.granted ? "Grant " + (fileWorkbench ? "transcribe" : "Kol") + " access to " + Theme.provider(provider) + " under AI Providers in Desktop Mods."
        : !permission.configured ? "Save your " + Theme.provider(provider) + " key in Desktop Mods."
        : overview && host.config.cleanup && host.config.cleanupProvider === provider && !permission.models?.text?.includes(host.config.cleanupModel)
            ? "The selected cleanup model is not available through Desktop Mods."
        : overview && !selectedModel && permission.models?.transcribe?.length ? "Access granted. Available for dictation."
        : overview && !selectedModel && permission.models?.text?.length ? "Cleanup access only. Grant dictation access in Desktop Mods."
        : !permission.models?.[task]?.includes(selectedModel) ? "This model is not available through Desktop Mods."
        : "Access granted. Key saved in Desktop Mods."
    property bool waiting: false
    property string feedback: ""
    Layout.fillWidth: true
    spacing: 9
    function run(action) {
        const pick = provider
        waiting = true
        const args = {provider}
        if (action === "save") {
            args.key = secret.text
            args.endpoint = endpoint.text
            secret.clear()
        }
        host.call("auth." + action, args, value => {
            waiting = false
            if (pick !== provider || external) return
            state = value
            if(!fileWorkbench) host.checkedKeys=Object.assign({},host.checkedKeys,{[provider]:!!value.ready})
            feedback = state.ready ? (state.source === "environment" ? "Using environment key" : "Key available in system wallet") : (state.error || "No saved key found")
            if (value.endpoint) endpoint.text = value.endpoint
        }, () => waiting = false)
    }
    function checkGrant() {
        const pick = provider
        state = {}
        waiting = true
        const ready = info => {
            waiting = false
            if (pick !== provider || !external) return
            if (overview) overview.access = info
            else state = info
            if (!fileWorkbench) Theme.discover(info)
        }
        const fail = () => waiting = false
        if (fileWorkbench) fileWorkbench.action("providers", {}, ready, fail)
        else host.call("mods.status", {}, ready, fail)
    }
    onExternalChanged: { state = {}; feedback = ""; if (secret) secret.clear() }
    onProviderChanged: { state = {}; feedback = ""; if (secret) secret.clear(); if (endpoint) endpoint.clear() }
    Setting {
        visible: !root.external
        glyph: root.overview ? "" : Theme.providerIcon(root.provider)
        label: root.overview ? "API key" : Theme.provider(root.provider) + " API key"
        help: root.waiting ? "Checking system wallet…" : root.feedback
            || (Theme.custom.some(p=>p.id===root.provider && p.litellm)
                ? "Use a LiteLLM virtual key. Keep the admin key on the server."
                : "Reuse an existing key or save a new one.")
        active: !root.waiting
        Tap {
            text: "Check existing"; compact: true
            onClicked: root.run("status")
        }
        Tap {
            visible: root.state.source === "wallet"
            text: "Remove"; compact: true; kind: "delete"
            onClicked: root.host.ask("Remove key", "This removes the " + Theme.provider(root.provider) + " key from the shared Transcribe wallet, including terminal access.", () => root.run("remove"),true)
        }
    }
    Tap {
        visible: !root.external && !root.state.ready && ["openai","groq"].includes(root.provider)
        kind:"quiet"
        text:"Create a key and paste it below"
        onClicked:Qt.openUrlExternally(root.provider==="groq"?"https://console.groq.com/keys":"https://platform.openai.com/api-keys")
    }
    Field {
        id: endpoint
        visible: !root.external && root.provider === "microsoft"
        Layout.fillWidth: true
        placeholderText: "https://… (Azure endpoint)"
    }
    RowLayout {
        Layout.fillWidth: true
        visible: !root.external
        enabled: !root.waiting && root.state.source !== "environment"
        spacing: 8
        Field {
            id: secret
            Layout.fillWidth: true
            placeholderText: root.state.ready ? "Enter a replacement key" : "Paste API key"
            echoMode: TextInput.Password
            maximumLength: 4096
            inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhHiddenText
            onAccepted: if (save.enabled) root.run("save")
        }
        Tap {
            id: save
            glyph: "lock"
            text: "Save key"
            enabled: !!secret.text.trim()
            onClicked: root.run("save")
        }
    }
    Setting {
        visible: Theme.modsInstalled && root.external
        label: "Desktop Mods"
        help: root.waiting ? "Checking access…" : root.modsHelp
        Tap { text: "Check access"; compact: true; enabled: !root.waiting; onClicked: root.checkGrant() }
    }
    Setting {
        visible: Theme.modsInstalled && !!root.suggestion && root.canAdopt && (root.suggestion.provider !== root.provider || root.suggestion.model !== root.selectedModel)
        label: "Mods default"
        help: root.suggestion ? Theme.provider(root.suggestion.provider) + " · " + root.suggestion.model : ""
        Tap {
            text: root.overview && root.task === "transcribe" ? "Use for dictation" : "Use default"; compact: true
            enabled: !!root.suggestion
            onClicked: {
                const s = root.suggestion
                if (root.fileWorkbench) { root.fileDefault(s.provider,s.model); return }
                const params = root.task === "text" ? {cleanupProvider:s.provider, cleanupModel:s.model,serviceTier:"default",effort:"auto"} : {provider:s.provider, model:s.model}
                params[s.provider + "Source"] = "mods"
                root.host.ask("Use Mods default", "Use " + s.model + " and route both dictation and cleanup requests for " + Theme.provider(s.provider) + " through Desktop Mods?", () => root.host.save(params, () => root.adopted()))
            }
        }
    }
}
