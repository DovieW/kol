pragma ComponentBehavior: Bound
import QtQuick
import "ShortcutGuide.mjs" as Guide
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Item {
    id: root
    required property var host
    property bool setup: false
    property int section: setup ? 0 : host.settingsPage
    property var providerAccess: ({})
    readonly property var release: host.status.update || ({})
    readonly property bool canUpdate: !release.checking && !release.queued && !!release.installed
    function requestUpdate(restore) {
        const title = restore ? "Restore Kol " + release.previous : "Check for updates"
        const detail = restore ? "Kol will restore your previous app and pause updates. Your data stays in place. Older versions may not understand newer settings."
                               : "Kol will check the " + release.channel + " channel and restart if an update is available."
        host.ask(title, detail + " This window will close. Kol waits until dictation is idle.",
                 () => host.call(restore ? "update.rollback" : "update.check", {}, () => host.finish(false)), restore)
    }
    Connections {
        target:root.host
        function onActiveChanged(){ if(root.host.active) root.refreshAccess() }
    }
    Component.onCompleted: {
        if ((!cfg.featureRules && section===6) || (!cfg.featureCleanup && section===1)) section=0
        if (section===6 && host.settingsJump) {
            const jump=host.settingsJump
            host.settingsJump=null
            Qt.callLater(()=>root.reveal(jump))
        }
        refreshAccess()
    }
    property int accessCheck: 0
    function refreshAccess() {
        const owner=root, check=++accessCheck
        function receive(data) {
            if (!owner || check!==owner.accessCheck) return
            owner.providerAccess=data
            Theme.discover(data)
        }
        if (!Theme.modsInstalled) { receive({}); return }
        host.call("mods.status",{},receive,()=>receive({}),true)
    }
    readonly property bool sharedAvailable: !setup && !!host.bridge?.hasSharedTranscripts?.()
    readonly property var cfg: host.config
    readonly property bool dirty: !setup && (section===1 && (cleanup.item as CleanupPanel)?.invalid===true ||
        section===6 && (rules.item as AppRules)?.dirty===true || section===7 && (providers.item as ProviderPanel)?.dirty===true)
    readonly property bool popupOpen: (comparison.item as IndicatorComparison)?.visible===true || catalogFile.visible
    function flush() {
        if (language.activeFocus) language.focus = false
        audio.flush()
        accent.flush()
        foreground.flush()
        backgroundPicker.flush()
        if (rules.item) (rules.item as AppRules).flush()
        if (cleanup.item) (cleanup.item as CleanupPanel).flush()
        if (comparison.item) (comparison.item as IndicatorComparison).flush()
    }
    // Keep visited panels alive for unsaved fields, but defer their first layout.
    component Section: Loader {
        required property int page
        property bool visited: false
        Layout.fillWidth: true
        visible: root.section === page
        active: visible || visited
        onLoaded: visited = true
    }
    Loader {
        id: comparison
        active: false
        sourceComponent: IndicatorComparison { host: root.host }
    }
    function refresh(file) {
        host.call("catalog.refresh",{file},data=>{host.setSnapshot(data);host.flash("Updated rewrite models.")})
    }
    FileDialog { id:catalogFile; nameFilters:["JSON files (*.json)"]; onAccepted: root.refresh(root.host.bridge.path(selectedFile)) }
    property var pendingJump: null
    readonly property bool searching: sidebar.searching
    function clearSearch() { sidebar.clearSearch() }
    SettingHighlight { id:marker; viewport:scroll.contentItem as Flickable }
    function reveal(result) {
        pendingJump=result
        if (!result) return
        if (result.page===6) {
            const panel=rules.item as AppRules
            panel.sites=result.expand==="sites"
            if (result.address) panel.openSite(result.address)
        }
        if (result.expand==="header") { host.highlightProfile(); return }
        if (result.expand.startsWith("overlay")) {
            comparison.active=true
            ;(comparison.item as IndicatorComparison).reveal(result)
            return
        }
        if (result.expand==="mods") (providers.item as ProviderPanel).showIntegration()
        if (result.expand==="import") (importer.item as ImportPanel).expanded=true
        audio.reveal(result.expand)
        settled.restart()
    }
    // Loaders and nested layouts need a polish pass before the final coordinates exist.
    Timer {
        id:settled; interval:55
        onTriggered: {
            const item=root.pendingJump
            if (!item || item.page!==root.section) return
            const anchor=item.anchor.startsWith("shortcut-") ?
                (shortcuts.item as ShortcutsPanel).reveal(item.anchor.slice(9)) : item.anchor
            marker.jump(column,anchor)
        }
    }
    function setSection(next,result=null) {
        if (section===next) { reveal(result); return }
        function go() {
            root.flush()
            root.host.whenSaved(()=>{
                root.section = next
                scroll.contentItem.contentY = 0
                if (Theme.animate) revealSection.restart()
                Qt.callLater(()=>root.reveal(result))
            })
        }
        if (dirty) host.ask("Discard edits", "Leave without saving your changes?", () => {
            if (section===1) (cleanup.item as CleanupPanel).discard()
            if (section===6) (rules.item as AppRules).discard()
            go()
        }, true)
        else go()
    }
    NumberAnimation {
        id: revealSection; target: column; property: "opacity"
        from: 0.78; to: 1; duration: 125; easing.type: Easing.OutQuad
    }
    RowLayout {
        anchors.fill: parent; spacing: 0
        Rectangle {
            Layout.fillHeight: true; Layout.preferredWidth: 196
            visible: !root.setup
            color: Theme.paper
            Rectangle { anchors.right: parent.right; height: parent.height; width: 1; color: Theme.line }
            SettingsNavigation {
                id:sidebar
                anchors.fill:parent; anchors.margins:14
                cfg:Object.assign({},root.cfg,{sharedAvailable:root.sharedAvailable,managedFeatures:root.host.managedFeatures || {}}); portal:root.host.keys.backend==="Wayland portal"
                section:root.section; version:(root.host.status.version || "") + (root.release.revision ? " · " + root.release.revision.slice(0,7) : "")
                onSelect:(page,result)=>root.setSection(page,result)
            }
        }
        ColumnLayout {
            Layout.fillHeight: true; Layout.fillWidth: true; spacing: 0
            FocusScroll {
                id: scroll
                Layout.fillHeight: true; Layout.fillWidth: true
                clip: true
                contentWidth: availableWidth
                contentHeight: column.implicitHeight + 48
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: root.section===6 && contentHeight>availableHeight ?
                    ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                ColumnLayout {
                    id: column
                    x: (scroll.availableWidth - width) / 2; y: 24
                    width: Math.min(630, scroll.availableWidth - 40)
                    spacing: 16
                    ColumnLayout {
                        visible: root.setup
                        Layout.fillWidth: true; spacing: 7
                        Type { text: "Make Kol yours"; strong: true; size: 26; font.letterSpacing: -0.6 }
                        Info {
                            Layout.fillWidth: true; size: 14
                            text: "Open the library whenever you’re ready. Dictation needs a microphone and provider access. You can finish setup in Settings. Text and audio are saved locally by default."
                        }
                    }
                    VoiceSetup { setup: root.setup; onManage:root.setSection(7); host: root.host; visible: root.section === 0 }
                    AudioSetup { id:audio; host: root.host; visible: root.section === 0 }
                    Panel {
                        visible: !root.setup && root.section === 0
                        Setting {
                            label: "Language hint"
                            help: "Auto-detect, or enter a two-letter language code such as en or he."
                            Field {
                                id: language
                                implicitWidth: 96; text: root.cfg.language
                                maximumLength: 4
                                onEditingFinished: {
                                    const value = text.trim().toLowerCase() || "auto"
                                    if (value !== root.cfg.language) root.host.save({language:value})
                                    text = Qt.binding(() => root.cfg.language)
                                }
                            }
                        }
                    }
                    Panel {
                        visible: root.section === 8
                        title: "Errors & alerts"
                        Setting {
                            label: "Pause when Kol has focus"
                            help: "Off skips copying, pasting and Enter silently. Turn on to pause and offer a retry instead."
                            Toggle { checked: !!root.cfg.pauseOnKolFocus; onClicked: root.host.save({pauseOnKolFocus:checked}) }
                        }
                        Setting {
                            label: "Show clipboard warnings"
                            help: "Show a notice if Kol cannot restore the clipboard or replaces an unsupported item. Paste and send errors still appear."
                            Toggle { checked: root.cfg.showClipboardWarnings !== false; onClicked: root.host.save({showClipboardWarnings:checked}) }
                        }
                    }
                    Section { id: shortcuts; page: root.setup ? 0 : 3; sourceComponent: Component { ShortcutsPanel { host: root.host; setup: root.setup } } }
                    Loader { id:providers; Layout.fillWidth:true; active:root.section===7; visible:active; sourceComponent:Component { ProviderPanel { host:root.host; access:root.providerAccess } } }
                    Section { id: cleanup; page: 1; sourceComponent: Component { CleanupPanel { onManage:root.setSection(7); host: root.host } } }
                    Panel {
                        visible:root.section===7
                        title:"Model catalog"
                        Setting {
                            label:"Check on launch"
                            help:"Fetch model metadata from models.dev once a day. No keys or recordings are sent."
                            Toggle { checked:root.cfg.autoCatalog; onClicked:root.host.save({autoCatalog:checked}) }
                        }
                        RowLayout {
                            Tap { text:"Update now"; onClicked:root.refresh("") }
                            Tap { text:"Import JSON"; onClicked:catalogFile.open() }
                        }
                    }
                    Section { page: 0; visible:!root.setup && root.section===0; sourceComponent: Component { Words { host: root.host } } }
                    Panel {
                        visible:root.section===0 && !root.setup
                        title:"Auto-enter"
                        Setting {
                            label:"Send by default"
                            help:root.cfg.ruleEnterDefault ? "Stop using rules sends Enter after pasting. Set exceptions to Off in Rules." :
                                 "Stop using rules only sends in apps or sites set to On. Ordinary shortcuts stay unchanged."
                            Toggle { checked:!!root.cfg.ruleEnterDefault; onClicked:root.host.save({ruleEnterDefault:checked}) }
                        }
                        Setting {
                            label:"Remember Enter changes"
                            help:"Click ↵ on the overlay to change this recording. Click back to the rule to clear the timer immediately. Each stop renews an override."
                            Choice {
                                readonly property var seconds:[0,30,60,120,300,900,1800]
                                model:["This recording only","30 seconds","1 minute","2 minutes","5 minutes","15 minutes","30 minutes"]
                                currentIndex:seconds.indexOf(root.cfg.enterOverrideSeconds ?? 300)
                                onActivated:i=>root.host.save({enterOverrideSeconds:seconds[i]})
                            }
                        }
                        Setting {
                            label:"Allow Enter after switching apps"
                            help:"Let rules and the overlay send Enter to a different destination. Focus protection takes priority."
                            Toggle { checked:root.cfg.allowCrossAppEnter ?? true; onClicked:root.host.save({allowCrossAppEnter:checked}) }
                        }
                        Setting {
                            label:"Check focus before pasting"
                            help:"Stop if the destination changes. On Windows, also verify the pasted text before Enter. Leave off for editors that cannot report text."
                            active:!root.host.status.busy
                            Toggle { checked:!!root.cfg.protectPasteFocus; onClicked:root.host.save({protectPasteFocus:checked}) }
                        }
                        Setting {
                            visible: Qt.platform.os === "windows"
                            label: "Check clipboard availability before pasting"
                            help: "If another app is using the clipboard, Kol retries the check for about half a second before pasting. It sends Ctrl+V only once."
                            active: !root.host.status.busy
                            Toggle { checked: root.cfg.checkClipboardAvailability !== false; onClicked: root.host.save({checkClipboardAvailability:checked}) }
                        }
                        Setting {
                            visible: Qt.platform.os === "windows" && !root.cfg.protectPasteFocus
                            label: "Wait for paste before pressing Enter"
                            help: "When enabled, Kol waits up to 1.5 seconds for the app to read the clipboard. Some apps paste successfully without a detectable read, so Kol may skip Enter."
                            active: !root.host.status.busy
                            Toggle { checked: root.cfg.requireClipboardRead === true; onClicked: root.host.save({requireClipboardRead:checked}) }
                        }
                    }
                    Panel {
                        visible:root.section===0 && !root.setup
                        title:"Dictation spacing"
                        Setting {
                            label:"Add a space between dictations"
                            help:"When pasting again in the same field, add a leading space unless the last dictation sent Enter."
                            Toggle { checked:root.cfg.autoSpace ?? true; onClicked:root.host.save({autoSpace:checked}) }
                        }
                        Setting {
                            visible:root.cfg.autoSpace ?? true
                            label:"Continue within"
                            help:"The timer restarts when each paste finishes."
                            Choice {
                                readonly property var seconds:[30,60,120,300,900,1800]
                                model:["30 seconds","1 minute","2 minutes","5 minutes","15 minutes","30 minutes"]
                                currentIndex:seconds.indexOf(root.cfg.autoSpaceSeconds ?? 60)
                                onActivated:i=>root.host.save({autoSpaceSeconds:seconds[i]})
                            }
                        }
                    }
                    Panel {
                        visible:root.section===0 && !root.setup
                        title:"Recording queue"
                        Setting {
                            label:"Delivery override"
                            visible:!!root.cfg.activeProfile
                            help:"Pin a destination or inherit it from the parent profile. Paste still needs system access."
                            Choice {
                                readonly property var profile: root.cfg.profiles?.find(row=>row.id===root.cfg.activeProfile)
                                model:["Inherit","Paste at cursor","Copy only","Save to history only"]
                                currentIndex:Math.max(0,["inherit","paste","copy","history"].indexOf(profile?.values.delivery))
                                onActivated:i => root.host.save(i ? {delivery:["","paste","copy","history"][i]} : {inherit:["delivery"]})
                            }
                        }
                        Setting {
                            label:"Record while processing"
                            help:"Record while earlier messages finish. Up to five can be in flight. Paste follows recording order, and pauses if a message needs your help."
                            Toggle { checked:!!root.cfg.allowQueue; onClicked: root.host.save({allowQueue:checked}) }
                        }
                        Setting {
                            label:"Race transcription requests"
                            help:"Send each audio chunk to the same model twice in parallel. Use the first valid transcript. Both requests may be billed. Replaces automatic retry and excludes live transcription."
                            Toggle { checked:!!root.cfg.raceSpeech; onClicked:root.host.save({raceSpeech:checked}) }
                        }
                        Setting {
                            active:!root.cfg.raceSpeech
                            label:"Retry unanswered dictations"
                            help:"For recordings of 60 seconds or less, try once more if the provider doesn’t confirm a result. Both attempts may be billed. Excludes live transcription."
                            Toggle { checked:!!root.cfg.retryUnconfirmed; onClicked:root.host.save({retryUnconfirmed:checked}) }
                        }
                    }
                    Panel {
                        visible:root.section===2
                        title:"Features"
                        Info { Layout.fillWidth:true; text:"Hide tools you don’t use. Turning a feature off keeps its settings and saved transcripts." }
                        Repeater {
                            model:[
                                ["featureFiles","Files","Transcribe local audio and video."],
                                ["featureYouTube","YouTube","Transcribe videos and playlists, or use captions."],
                                ["featureMeetings","Meetings","Record a meeting, take notes and follow live captions."],
                                ["featureShared","Shared transcripts","Show transcripts from other apps and profiles."],
                                ["featureCleanup","Cleanup","Let a second model edit transcripts. Also enables screenshot options."],
                                ["featureRules","Rules","Customize dictation for apps and websites."],
                                ["featureCli","Command line","Allow local commands to manage Kol and access saved history."]
                            ]
                            delegate:Setting {
                                id:feature
                                visible:root.host.managedFeatures?.[modelData[0]]===undefined &&
                                        (modelData[0]!=="featureShared" || root.sharedAvailable)
                                required property var modelData
                                readonly property bool working:modelData[0]==="featureMeetings" ?
                                    !!root.host.meeting?.transcription?.active : root.host.fileJobs.some(j=>
                                    modelData[0]===(j.kind==="file"?"featureFiles":"featureYouTube"))
                                glyph:({featureFiles:"file",featureYouTube:"brand-youtube",featureShared:"shared",featureCleanup:"cleanup",featureRules:"rules",featureMeetings:"meeting"})[modelData[0]] || "features"
                                label:modelData[1]
                                active:!working
                                help:working ? "Pause or finish your active transcriptions first." : modelData[2]
                                Toggle { checked:!!root.cfg[feature.modelData[0]]; onClicked:root.host.save({[feature.modelData[0]]:checked}) }
                            }
                        }
                    }
                    Panel {
                        visible:root.section===2 && !!root.cfg.featureMeetings
                        title:"Meeting controls"
                        Setting {
                            glyph:"panel-top"
                            label:"Show when minimized"
                            help:"Keep a small, movable set of controls on screen while recording."
                            Toggle { checked:root.cfg.meetingMini!==false; onClicked:root.host.save({meetingMini:checked}) }
                        }
                        Setting {
                            label:"Meeting control position"
                            glyph:"move"
                            active:root.cfg.meetingMini!==false
                            Choice {
                                readonly property var positions:["topLeft","top","topRight","left","right","bottomLeft","bottom","bottomRight"]
                                model:["Top left","Top","Top right","Middle left","Middle right","Bottom left","Bottom","Bottom right"]
                                currentIndex:positions.indexOf(root.cfg.meetingPosition || "bottomRight")
                                onActivated:index=>root.host.save({meetingPosition:positions[index]})
                            }
                        }
                    }
                    Section { id:rules; page: 6; sourceComponent: Component { AppRules { host: root.host } } }
                    Panel {
                        visible: root.section === 4
                        title: "Appearance"
                        Setting {
                            label: "Theme"
                            Choice {
                                model: ["System","Light","Dark"]
                                currentIndex: ["system","light","dark"].indexOf(root.cfg.theme)
                                onActivated: index => root.host.save({theme:model[index].toLowerCase()})
                            }
                        }
                        ColorSetting { id:accent; host:root.host; key: "accentColor"; label: "App accent" }
                        Setting {
                            label:"Link colors"; glyph:root.cfg.colorsLinked===false?"unlink":"link"
                            help:root.cfg.colorsLinked===false ? "Foreground colors apply to body text, headings and hints. Kol adjusts contrast for readability." :
                                "Use the accent to tint text and surfaces."
                            Toggle { checked:root.cfg.colorsLinked!==false; onClicked:root.host.save({colorsLinked:checked}) }
                        }
                        ColorSetting { id:foreground; visible:root.cfg.colorsLinked===false; host:root.host; key:"foregroundColor"; label:"Foreground" }
                        ColorSetting { id:backgroundPicker; visible:root.cfg.colorsLinked===false; host:root.host; key:"backgroundColor"; label:"Background"
                            help:"A custom background sets the light or dark appearance." }
                    }
                    Panel {
                        visible: root.section === 4
                        title: "Dictation controls"
                        Setting {
                            label: "Recording overlay"
                            help: root.cfg.overlay==="off" ? "Off" : "Presets, colors, motion and controls."
                            Tap { text:"Style overlay"; glyph:"wave"; onClicked:{ comparison.active=true; (comparison.item as IndicatorComparison).open() } }
                        }
                        Info {
                            Layout.fillWidth:true
                            color:Theme.warn
                            text:root.host.status.overlayDesktopWarning || ""
                            visible:root.cfg.overlay!=="off" && !!text
                        }
                        Setting {
                            label:"Show Dictate button"
                            help:"Stop and Cancel always appear while recording."
                            Toggle { checked:!!root.cfg.showDictate; onClicked:root.host.save({showDictate:checked}) }
                        }
                        Tap {
                            objectName:text; text:"Restore theme and overlay styles"
                            kind:"quiet"
                            onClicked:root.host.ask("Restore appearance", "Use dark mode, linked green colors and the default overlay? Your saved presets will remain available.", () => root.host.save(root.host.appearanceDefaults))
                        }
                    }
                    Panel {
                        visible: root.section === 4
                        title: root.release.supported ? "Startup and updates" : "Startup"
                        Setting {
                            label: "Start Kol at login"
                            help: "Start Kol automatically when you sign in."
                            Toggle { checked: root.cfg.startAtLogin; onClicked: root.host.save({startAtLogin:checked}) }
                        }
                        Setting {
                            label: "Show main window at login"
                            help: "Turn off to start in the tray."
                            Toggle { checked: root.cfg.showAtLogin !== false; onClicked: root.host.save({showAtLogin:checked}) }
                        }
                        Setting {
                            label: "Close to tray"
                            help: "Keep shortcuts active when you close the main window. Turn off to quit Kol instead."
                            Toggle { checked: root.cfg.closeToTray !== false; onClicked: root.host.save({closeToTray:checked}) }
                        }
                        Setting {
                            visible: Qt.platform.os === "windows"
                            label: "Launch and update method"
                            help: "Used for sign-in, automatic updates and restarts. Git Bash requires Git for Windows."
                            Choice {
                                model: ["Native","Git Bash"]
                                currentIndex: root.cfg.startupMethod==="gitbash" ? 1 : 0
                                onActivated: index => root.host.save({startupMethod:index ? "gitbash" : "native"})
                            }
                        }
                        Setting {
                            visible: !!root.release.externallyManaged
                            label: "Kol " + (root.release.version || "")
                            help: "Your software manager installs updates."
                        }
                        Setting {
                            visible: !!root.release.supported
                            label: "Automatic updates"
                            help: "Install releases when Kol is idle in the tray. Updates may restart Kol."
                            Toggle { checked:root.cfg.autoUpdate !== false; onClicked:root.host.save({autoUpdate:checked}) }
                        }
                        Setting {
                            visible: !!root.release.supported && root.cfg.autoUpdate !== false
                            label: "Check for updates at startup"
                            help: "Check at the first idle opportunity after launch."
                            Toggle { checked:root.cfg.updateOnStartup !== false; onClicked:root.host.save({updateOnStartup:checked}) }
                        }
                        Setting {
                            visible: !!root.release.supported
                            label: "Update channel"
                            help: root.release.managedChannel ? "Set by your organization." : "Preview includes early builds."
                            Choice {
                                enabled: !root.release.managedChannel && !root.release.checking && !root.release.queued
                                model: ["Stable","Preview"]
                                currentIndex: root.release.channel === "preview" ? 1 : 0
                                onActivated: index => root.host.call("update.channel",{ channel:index ? "preview" : "stable" })
                            }
                        }
                        Setting {
                            visible: !!root.release.supported
                            label: "Kol " + (root.release.version || "") + (root.release.revision ? " · " + root.release.revision : "")
                            help: {
                                const u = root.release
                                if (!u.installed) return "Install the packaged app to use updates."
                                if (u.error) return u.error
                                if (u.checking) return "Checking for updates…"
                                if (u.queued) return "Waiting for Kol to be idle in the tray."
                                if (u.pinned) return "Updates are on hold after a rollback."
                                if (u.paused) return "Your organization has paused updates."
                                if (u.policyPending) return "Waiting for the work update policy."
                                if (!u.eligible) return "Waiting for your turn in the rollout."
                                const last = u.checkedAt ? " · " + new Date(u.checkedAt).toLocaleString() : ""
                                return ({"unknown":"No checks yet", "current":"Up to date", "failed":"Last check failed",
                                         "installed":"Update installed", "checking":"Last check interrupted",
                                         "deferred":"Update deferred", "installing":"Installing", "rollback":"Previous version restored"})[u.lastResult] + last
                            }
                            Tap {
                                enabled: root.canUpdate && (!!root.release.pinned || !!root.release.eligible)
                                text: root.release.pinned ? "Resume updates" : "Check now"
                                onClicked: root.release.pinned ? root.host.call("update.resume") : root.requestUpdate(false)
                            }
                        }
                        Setting {
                            visible: !!root.release.supported && !!root.release.previous
                            label: "Previous version"
                            help: "Restore the verified app and hold automatic updates."
                            Tap { enabled:root.canUpdate; text:"Restore " + (root.release.previous || ""); onClicked:root.requestUpdate(true) }
                        }
                    }
                    Section { page: 5; sourceComponent: Component { DataPanel { host: root.host } } }
                    Section {
                        id:importer
                        page:root.setup?0:5
                        sourceComponent:Component {
                            ImportPanel {
                                host:root.host
                                onShowResult:target=>{
                                    const viewport=scroll.contentItem as Flickable
                                    const y=target.mapToItem(viewport.contentItem,0,0).y
                                    viewport.contentY=Math.max(0,Math.min(y-16,viewport.contentHeight-viewport.height))
                                }
                            }
                        }
                    }
                }
            }
            Rectangle {
                visible: root.setup
                implicitHeight: 74; Layout.fillWidth: true; color: Theme.paper
                Rectangle { width: parent.width; height: 1; color: Theme.line }
                RowLayout {
                    anchors.centerIn: parent
                    width: column.width
                    Info { Layout.fillWidth:true; text: (root.host.selectedMic ? "Mic detected" : "No microphone") + " · " + Guide.guide(root.cfg,root.host.keys,root.host.bridge).label + " · " + (!root.cfg.paste ? "Save to history only" : root.host.copyOnly ? "Copy to clipboard" : root.host.input.ready ? "Paste available" : "Paste not ready") }
                    Tap {
                        text: "Open library"; kind: "primary"
                        enabled: !root.host.status.busy
                        onClicked: root.host.save({onboarded:true}, () => root.host.switchTo("library"))
                    }
                }
            }
        }
    }
}
