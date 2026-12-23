pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

RowLayout {
    id: picker
    required property var host
    required property string group
    property bool narrow: false
    readonly property bool general: group === "profiles"
    readonly property bool overlay: group === "overlayPresets"
    readonly property string key: general ? "activeProfile" : overlay ? "overlayPreset" : "cleanupProfile"
    readonly property string noun: general ? "settings profile" : overlay ? "overlay preset" : "cleanup profile"
    readonly property string base: general ? "Global settings" : overlay ? "Default" : "Default settings"
    readonly property var rows: host.config[group] || []
    readonly property var allRows: (overlay ? (host.profileData?.overlayDefaults || []).filter(row=>row.id===selected) : []).concat(rows)
    readonly property string selected: host.config[key] || ""
    readonly property var current: allRows.find(item => item.id === selected)
    readonly property bool editable: rows.some(item => item.id === selected)
    readonly property int firstAction: allRows.length+1
    readonly property var scope: general ? current?.values || {} : ({})
    readonly property var overrides: Object.keys(scope)
    readonly property string icon: general ? "layers" : overlay ? "wave" : "cleanup"
    property bool creating: false
    property string error: ""
    property bool busy: false
    property string parentId: ""
    property string originalId: ""
    readonly property var parents: rows.filter(item => creating || !dependsOn(item, selected))
    function dependsOn(item, ancestor) {
        let next = item, i = 0
        while (next && i++ <= rows.length) {
            if (next.id === ancestor) return true
            next = rows.find(row => row.id === next.parent)
        }
        return false
    }
    function uniqueName(name) {
        let candidate = name, i = 1
        while (allRows.some(item => item.name.toLowerCase() === candidate.toLowerCase()))
            candidate = name.slice(0,58) + " " + (++i)
        return candidate
    }
    function syncSelection() {
        options.currentIndex = Qt.binding(() => picker.allRows.findIndex(item => item.id === picker.selected) + 1)
    }
    function choose(id) {
        // Keep the label bound to the confirmed selection while text fields flush.
        syncSelection()
        if (id !== selected) host.beforeProfileChange(() => host.save({[key]:id}))
    }
    function manage(makeNew) {
        host.beforeProfileChange(() => {
            error = ""
            creating = makeNew || !editable
            originalId = selected
            parentId = creating ? selected : current?.parent || ""
            nameField.text = creating ? uniqueName(general ? "New profile" : overlay ? "New preset" : "New cleanup") : current.name
            manager.open()
            nameField.forceActiveFocus()
            nameField.selectAll()
        })
    }
    function commit(remove) {
        if (busy) return
        if (originalId !== selected) { error = "The selection changed. Reopen this editor."; return }
        const next = rows.slice()
        const id = creating ? host.bridge.newId() : selected
        const index = next.findIndex(item => item.id === id)
        const patch = {}
        if (remove) {
            if (index < 0) return
            next.splice(index, 1)
            patch[key] = ""
        } else {
            const name = nameField.text.trim()
            const reserved = overlay && name.toLowerCase()==="default" &&
                             (creating || current?.name.toLowerCase()!=="default")
            if (!name || reserved || allRows.some(row => row.id !== id && row.name.toLowerCase() === name.toLowerCase())) {
                error = "Choose a unique name."
                return
            }
            const row = {name, id, values:creating ? {} : current.values}
            if (general) row.parent = parentId
            else if (creating) {
                const keys = overlay ? host.profileData.overlayKeys : host.profileData.cleanupKeys
                for (const field of keys) row.values[field] = host.config[field]
            }
            if (creating) { next.push(row); patch[key] = id }
            else next[index] = row
        }
        patch[group] = next
        busy = true
        host.save(patch, () => { busy = false; manager.close() }, message => {
            busy = false
            error = remove ? "Check for references in other profiles and app rules. " + message : message
            if (remove && !manager.visible && current) {
                nameField.text=current.name
                manager.open()
            }
        })
    }
    function reset(field) {
        const pairs = [["provider","model"],["cleanupProvider","cleanupModel","serviceTier","effort"]]
        const keys = pairs.find(pair => pair.slice(0,2).includes(field)) || [field]
        host.save({inherit:keys},null,reason => error = reason)
    }
    function fieldName(field) {
        const words = field.replace(/([A-Z])/g, " $1").toLowerCase()
        return words.charAt(0).toUpperCase() + words.slice(1)
    }
    spacing: 0
    Choice {
        id: options
        objectName: picker.key
        implicitWidth: picker.narrow ? 62 : picker.general ? 184 : 204
        Layout.minimumWidth: picker.general ? 62 : 110
        model: [picker.base].concat(picker.allRows.map(item => item.name),
                ["New " + picker.noun + "…"], picker.editable ? ["Edit " + picker.noun + "…"] : [],
                picker.overlay && picker.editable ? ["Delete overlay preset…"] : [])
        dividerBefore: picker.firstAction
        icons: model.map((_,i) => i < picker.firstAction ? picker.icon : i===picker.firstAction ? "plus" : i===picker.firstAction+1 ? "edit" : "trash")
        currentIndex: picker.allRows.findIndex(item => item.id === picker.selected) + 1
        // ComboBox resets to row zero when menu actions appear or disappear.
        onModelChanged: Qt.callLater(picker.syncSelection)
        displayText: width < 96 ? "" : currentText
        Accessible.name: picker.noun + " · " + currentText
        popup.width: Math.max(width, 256)
        popup.x: width - popup.width
        tip: picker.narrow ? currentText : picker.overlay ? "Choose or create an overlay preset" :
             picker.general ? "Choose or create a settings profile" : "Choose or create a cleanup profile"
        onActivated: i => {
            if (i < picker.firstAction) picker.choose(picker.allRows[i-1]?.id || "")
            else {
                picker.choose(picker.selected)
                if (i===picker.firstAction+2) {
                    const id=picker.selected
                    picker.host.beforeProfileChange(()=>{
                        if (id!==picker.selected || !picker.editable) return
                        picker.creating=false
                        picker.originalId=id
                        picker.host.ask("Delete overlay preset", "Remove “"+picker.current.name+"” and return to Default?", ()=>picker.commit(true),true)
                    })
                } else picker.manage(i===picker.firstAction)
            }
        }
    }
    property alias editor: manager
    Item {
        visible: false
        Popup {
            id: manager
            enter: Appear {}
            parent: Overlay.overlay
            anchors.centerIn: parent
            modal:true; focus:true; padding:22
            width: Math.min(548, parent ? parent.width - 32 : 548)
            height: Math.min(contents.implicitHeight + padding * 2, parent ? parent.height - 36 : 500)
            closePolicy: Popup.CloseOnEscape
            background:Rectangle { color:Theme.paper; border.color:Theme.line; radius:15 }
            contentItem: FocusScroll {
                contentWidth:availableWidth
                contentHeight:contents.implicitHeight
                clip:true
                ColumnLayout {
                    id: contents
                    width:manager.availableWidth; spacing:14
                    RowLayout {
                        Type { Layout.fillWidth:true; size:19; strong:true; text:(picker.creating ? "New " : "Edit ") + picker.noun }
                        Tap { glyph:"close"; tip:"Close"; kind:"quiet"; compact:true; onClicked:manager.close() }
                    }
                    Info {
                        Layout.fillWidth:true
                        text:picker.general ?
                            "Profiles inherit dictation, cleanup and overlay settings. Changes here apply to new recordings. Keys, permissions, shortcuts and privacy stay global." :
                            picker.creating ? "Start with the current settings. You can select this " + picker.noun + " in Rules." :
                            "Editing this " + picker.noun + " updates every profile and app that uses it."
                    }
                    Field {
                        id:nameField; objectName:"profileName"; placeholderText:"Name"; Accessible.name:"Name"; maximumLength:64; Layout.fillWidth:true
                        onAccepted:picker.commit(false)
                    }
                    Setting {
                        visible:picker.general; label:"Inherit from"
                        Choice {
                            model:["Global settings"].concat(picker.parents.map(item => item.name))
                            currentIndex:picker.parents.findIndex(item => item.id === picker.parentId) + 1
                            onActivated:i => picker.parentId = picker.parents[i-1]?.id || ""
                        }
                    }
                    Type {
                        visible:picker.general && !picker.creating
                        text:picker.overrides.length ? "Overrides" : "All settings inherited"
                        strong:true
                    }
                    Repeater {
                        model:manager.visible && !picker.creating ? picker.overrides : []
                        delegate: RowLayout {
                            required property string modelData
                            Layout.fillWidth:true
                            Type { Layout.fillWidth:true; text:picker.fieldName(parent.modelData) }
                            Tap {
                                glyph:"retry"; text:"Inherit"; compact:true; kind:"quiet"
                                onClicked:picker.reset(parent.modelData)
                            }
                        }
                    }
                    Info { visible:!!text; color:Theme.warn; text:picker.error; Layout.fillWidth:true }
                    RowLayout {
                        enabled:!picker.busy
                        Tap {
                            visible:!picker.creating; glyph:"trash"; text:"Delete"; kind:"delete"
                            onClicked:picker.host.ask("Delete " + picker.noun, "Remove “" + picker.current.name + "”? Dependent profiles and rules must be changed first.", () => picker.commit(true),true)
                        }
                        Item { Layout.fillWidth:true }
                        Tap {
                            text:picker.creating ? "Create and use" : "Save"
                            kind:"primary"; enabled:!!nameField.text.trim(); onClicked:picker.commit(false)
                        }
                    }
                }
            }
        }
    }
}
