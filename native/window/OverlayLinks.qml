pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "OverlayLinks.mjs" as Links

Popup {
    id: picker
    required property var panel
    objectName: "overlayLinkDialog"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(724, parent.width - 32)
    height: Math.min(770, parent.height - 32)
    modal: true
    focus: true
    padding: 18
    closePolicy: Popup.CloseOnEscape
    background: Rectangle { color: Theme.paper; border.color: Theme.line; radius: 14 }
    property var original: ({})
    property var selected: ({})
    property bool keepRecording: true
    readonly property int linking: Links.choices.filter(f=>selected[f.key] && !original[f.key]).length
    readonly property int unlinking: Links.choices.filter(f=>!selected[f.key] && original[f.key]).length
    readonly property int count: Links.choices.filter(f=>selected[f.key]).length
    readonly property real column: Math.floor((list.availableWidth - 30) * .304)

    function setChecked(fields,checked) {
        const next=Object.assign({},selected)
        for (const field of fields)
            if (!field.reason) next[field.key]=checked
        selected=next
    }
    function apply() {
        const edit=Links.changes(panel.base,original,selected,keepRecording)
        for (const f of Links.choices)
            if (original[f.key]!==selected[f.key]) panel.retain(f.keys)
        panel.write(edit)
        if (panel.external && panel.config.overlay==="off") panel.example(false)
        close()
    }
    onAboutToShow: {
        panel.flushColors()
        keepRecording=panel.showRecording
        original=Links.selection(panel.base)
        selected=original
        list.contentItem.contentY=0
    }
    onClosed: if (panel.visible) panel.focusLinkButton()

    component Cell: Column {
        id: cell
        required property var field
        required property bool recording
        required property bool linking
        readonly property string value: Links.valueName(picker.panel,field,recording,recording)
        readonly property string nextValue: linking && picker.keepRecording!==recording ?
            Links.valueName(picker.panel,field,recording,picker.keepRecording) : value
        Layout.preferredWidth: picker.column
        Layout.maximumWidth: picker.column
        spacing: 2
        Type {
            width: parent.width
            text: cell.value
            size: 13
            font.strikeout: cell.value!==cell.nextValue
            color: font.strikeout || cell.field.reason && !cell.recording ? Theme.muted : Theme.ink
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
        Type {
            visible: cell.value!==cell.nextValue
            width: parent.width
            text: cell.nextValue
            size: 13
            color: Theme.accent
            strong: true
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }
    }
    component LinkRow: CheckBox {
        id: row
        required property var modelData
        objectName: "link-"+modelData.key
        readonly property var storedKeys: modelData.keys
        readonly property bool pending: !modelData.reason && checked!==!!picker.original[modelData.key]
        Layout.fillWidth: true
        implicitHeight: Math.max(38,implicitContentHeight+12)
        enabled: !modelData.reason
        checked: !!picker.selected[modelData.key]
        hoverEnabled: true
        padding: 6
        indicator: null
        onClicked: picker.setChecked([modelData],checked)
        Accessible.name: modelData.label
        Accessible.description: "Recording "+rec.value+". Loading "+load.value+". "+(modelData.reason || "")
        background: Rectangle {
            radius: 7
            color: row.hovered ? Theme.hover : row.pending ? Theme.shade : "transparent"
            border.width: row.visualFocus ? 2 : 0
            border.color: Theme.accent
        }
        contentItem: RowLayout {
            spacing: 9
            Rectangle {
                implicitWidth: 17; implicitHeight: 17
                opacity: row.enabled ? 1 : 0
                radius: 5
                color: row.checked ? Theme.solid : Theme.canvas
                border.width: row.checked ? 0 : 1
                border.color: Theme.muted
                Glyph { anchors.centerIn: parent; name: "check"; color: "white"; width: 14; visible: row.checked }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Type {
                    Layout.fillWidth: true
                    text: row.modelData.label
                    size: 13
                    strong: row.pending
                    wrapMode: Text.Wrap
                }
                Type {
                    Layout.fillWidth: true
                    visible: !!row.modelData.reason || row.pending
                    text: row.modelData.reason || (row.checked ? "Will link" : "Will unlink")
                    size: 12
                    color: row.pending ? Theme.accent : Theme.muted
                    wrapMode: Text.Wrap
                }
            }
            Cell { id: rec; field: row.modelData; recording: true; linking: row.pending && row.checked }
            Cell { id: load; field: row.modelData; recording: false; linking: row.pending && row.checked }
        }
    }
    contentItem: ColumnLayout {
        spacing: 9
        RowLayout {
            Layout.fillWidth: true
            Type { text: "Link settings"; size: 19; strong: true; Layout.fillWidth: true }
            Tap { compact: true; kind: "quiet"; glyph: "close"; tip: "Cancel"; onClicked: picker.close() }
        }
        Info {
            Layout.fillWidth: true
            text: "Checked settings stay in sync. Uncheck a setting to keep both values and edit them separately."
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Tap {
                objectName: "linkAll"
                compact: true; text: "Select all"
                onClicked: picker.setChecked(Links.choices,true)
            }
            Tap {
                objectName: "linkNone"
                compact: true; text: "Clear all"
                onClicked: picker.setChecked(Links.choices,false)
            }
            Item { Layout.fillWidth: true }
            Type { text: picker.count+" of "+Links.choices.length+" linked"; color: Theme.muted; size: 13 }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 42
            radius: 9; color: Theme.canvas
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 9
                anchors.rightMargin: 19
                spacing: 9
                Type {
                    Layout.fillWidth: true
                    text: "For new links, keep"
                    size: 13; strong: true; wrapMode: Text.Wrap
                }
                Repeater {
                    model: ["Recording","Loading"]
                    delegate: Tap {
                        required property string modelData
                        required property int index
                        objectName: "keep"+modelData
                        text: modelData
                        glyph: index===0 ? "mic" : "refresh-cw"
                        Layout.preferredWidth: picker.column
                        compact: true; alignLeft: true
                        kind: picker.keepRecording===(index===0) ? "active" : "quiet"
                        Accessible.checked: picker.keepRecording===(index===0)
                        Accessible.name: "Keep "+modelData+" values for new links"
                        onClicked: picker.keepRecording=index===0
                    }
                }
            }
        }
        FocusScroll {
            id: list
            objectName: "linkList"
            Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: 0
            clip: true
            contentWidth: availableWidth
            contentHeight: rows.implicitHeight+6
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ScrollBar.vertical: ScrollBar {
                id: linkScroll
                parent: list
                x: list.width-width
                height: list.availableHeight
                policy: ScrollBar.AlwaysOn
                padding: 2
                contentItem: Rectangle {
                    implicitWidth: 5; implicitHeight: 5
                    radius: 3
                    color: Theme.muted
                    opacity: linkScroll.active || linkScroll.hovered ? .85 : .46
                }
            }
            ColumnLayout {
                id: rows
                width: list.availableWidth-13
                spacing: 7
                Repeater {
                    model: picker.visible ? Links.groups : []
                    delegate: ColumnLayout {
                        id: group
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        spacing: 1
                        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line; visible: group.index>0 }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.leftMargin: 6
                            Type { text: group.modelData.title; strong: true; size: 14; Layout.fillWidth: true }
                            Tap {
                                readonly property bool all: group.modelData.items.every(f=>!!f.reason || !!picker.selected[f.key])
                                objectName: "group-"+group.index
                                compact: true; kind: "quiet"
                                text: all ? "Clear group" : "Select group"
                                Accessible.name: text+" "+group.modelData.title
                                onClicked: picker.setChecked(group.modelData.items,!all)
                            }
                        }
                        Repeater { model: group.modelData.items; delegate: LinkRow {} }
                    }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.line }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Info {
                Layout.fillWidth: true
                text: picker.linking || picker.unlinking ?
                    [picker.linking ? "Link "+picker.linking+" from "+(picker.keepRecording?"Recording":"Loading") : "",
                     picker.unlinking ? "Unlink "+picker.unlinking : ""].filter(Boolean).join(" · ") :
                    "No changes"
            }
            Tap { text: "Cancel"; kind: "quiet"; onClicked: picker.close() }
            Tap {
                objectName: "applyLinks"; text: "Apply"; kind: "primary"
                enabled: picker.linking+picker.unlinking>0
                onClicked: picker.apply()
            }
        }
    }
}
