pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: dialog
    required property bool windows
    required property bool portal
    property string oldKey
    property string before
    property string after
    property string mainKey
    property var modifiers: []
    property int page: 0
    readonly property bool mac: Qt.platform.os==="osx"
    readonly property var modifierKeys: ["Meta","Ctrl","Alt","Shift"]
    readonly property var sides: ["Left Alt","Right Alt","Left Ctrl","Right Ctrl","Left Shift","Right Shift","Left Win","Right Win"]
    readonly property var groups: [
        {title:"Function",columns:6,keys:Array.from({length:mac?20:24},(_,i)=>"F"+(i+1))},
        {title:"Typing",columns:10,keys:("1234567890QWERTYUIOPASDFGHJKLZXCVBNM").split("")},
        {title:"Navigation",columns:4,keys:["Left","Up","Down","Right","Home","End","PgUp","PgDown","Ins","Del","Backspace","Tab","Space","Return","Esc"]},
        ...windows ? [{title:"Numpad",columns:4,keys:["7","8","9","/","4","5","6","*","1","2","3","-","0",".","+"].map(k=>"Num+"+k)},
            {title:"More",columns:4,keys:["Menu","Pause","Print","ScrollLock","NumLock","CapsLock",
                "Volume Mute","Volume Up","Volume Down","Media Previous","Media Next","Media Stop","Toggle Media Play/Pause",
                ";","=",",","-",".","/","[","]","\\","'","`"]}] : []
    ]
    readonly property bool direct: sides.includes(mainKey)
    readonly property string combo: mainKey ? modifierKeys.filter(k=>modifiers.includes(k)).concat(mainKey).join("+") : ""
    readonly property bool bare: mainKey!=="" && !direct && !modifiers.length && !/^F\d+$/.test(mainKey)
    readonly property string issue: bare && mainKey==="Esc" ?
        (portal ? "Wayland reserves Escape. Add a modifier." :
         before || !after ? "Escape alone is only available while recording. Add a modifier." : "") :
        bare && !windows ? "Add a modifier to use this key." : ""
    signal chosen(string oldKey,string combo,string before,string after)
    function display(key) {
        if (key.startsWith("Num+")) return "Num "+key.slice(4)
        return ({Meta:windows?"Win":mac?"Control":"Super",Ctrl:mac?"Command":"Ctrl",Alt:mac?"Option":"Alt",
                 Return:"Enter",Ins:"Insert",Del:"Delete","Toggle Media Play/Pause":"Play / pause",
                 "Media Previous":"Previous","Media Next":"Next","Media Stop":"Stop","Volume Mute":"Mute",Left:"←",Up:"↑",Down:"↓",Right:"→"})[key] || key
    }
    function choose(old,idle,recording) {
        oldKey=old; before=idle; after=recording
        let key=old
        const mods=[]
        for (const mod of modifierKeys) {
            if (key.startsWith(mod+"+")) { mods.push(mod); key=key.slice(mod.length+1) }
        }
        modifiers=mods
        page=Math.max(0,groups.findIndex(group=>group.keys.includes(key)))
        mainKey=key
        scroll.contentItem.contentY=0
        open()
    }
    parent:Overlay.overlay
    anchors.centerIn:parent
    width:Math.min(576,parent.width-24)
    height:Math.min(parent.height-24,windows?548:422)
    padding:20; modal:true; focus:true
    enter:Appear {}
    background:Rectangle { color:Theme.paper; radius:16; border.color:Theme.line }
    component Keycap: Tap {
        required property string code
        text:dialog.display(code)
        Accessible.name:code
        objectName:"key-"+code
        kind:dialog.mainKey===code ? "active" : "normal"
        Layout.fillWidth:true; Layout.preferredWidth:1
        horizontalPadding:0
        compact:true
        Layout.preferredHeight:34
        onClicked:{
            if (dialog.modifierKeys.includes(code)) {
                if (dialog.direct) dialog.mainKey=""
                dialog.modifiers=dialog.modifiers.includes(code) ?
                    dialog.modifiers.filter(k=>k!==code) : dialog.modifiers.concat(code)
            } else {
                if (dialog.sides.includes(code)) dialog.modifiers=[]
                dialog.mainKey=code
            }
        }
    }
    contentItem:ColumnLayout {
        spacing:12
        RowLayout {
            Type { leadingIcon:"keyboard"; text:"Choose a shortcut"; strong:true; size:19; Layout.fillWidth:true }
            Tap { glyph:"close"; tip:"Close shortcut picker"; compact:true; onClicked:dialog.close() }
        }
        FocusScroll {
            id:scroll
            Layout.fillWidth:true; Layout.fillHeight:true
            clip:true; contentWidth:availableWidth; contentHeight:body.implicitHeight+4
            ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
            ColumnLayout {
                id:body
                width:scroll.availableWidth-10
                spacing:10
                Type { text:"Modifiers"; strong:true }
                RowLayout {
                    Layout.fillWidth:true; spacing:6
                    Repeater {
                        model:dialog.modifierKeys
                        delegate:Keycap {
                            required property string modelData
                            code:modelData
                            kind:dialog.modifiers.includes(code) ? "active" : "normal"
                        }
                    }
                }
                GridLayout {
                    columns:body.width<430 ? 3 : dialog.groups.length
                    Layout.fillWidth:true; columnSpacing:6; rowSpacing:6
                    Repeater {
                        model:dialog.groups
                        delegate:Tap {
                            required property var modelData
                            required property int index
                            text:modelData.title
                            objectName:"page-"+text
                            kind:index===dialog.page ? "active":"quiet"
                            compact:true; horizontalPadding:0
                            Layout.fillWidth:true; Layout.preferredWidth:1
                            onClicked:dialog.page=index
                        }
                    }
                }
                GridLayout {
                    id:grid
                    Layout.fillWidth:true
                    columns:Math.min(dialog.groups[dialog.page].columns, Math.max(2,Math.floor(body.width/(dialog.page===1?40:dialog.page===4?110:80))))
                    columnSpacing:6; rowSpacing:6
                    Repeater {
                        model:dialog.groups[dialog.page].keys
                        delegate:Keycap { required property string modelData; code:modelData }
                    }
                }
                Type { visible:dialog.windows; text:"Single modifier keys"; strong:true; Layout.topMargin:4 }
                GridLayout {
                    visible:dialog.windows; Layout.fillWidth:true
                    columns:body.width<350?2:4
                    columnSpacing:6; rowSpacing:6
                    Repeater {
                        model:dialog.windows ? dialog.sides : []
                        delegate:Keycap { required property string modelData; code:modelData }
                    }
                }
            }
        }
        Info {
            Layout.fillWidth:true; visible:!!text
            color:dialog.issue ? Theme.warn : Theme.muted
            text:dialog.issue || (dialog.direct ? "Triggers on press, including when used in another shortcut." :
                dialog.bare && dialog.mainKey!=="Esc" ? "Kol will take this key in every app, including while you type." : "")
        }
        RowLayout {
            Layout.fillWidth:true
            Type {
                Layout.fillWidth:true; strong:true; size:16
                text:dialog.modifierKeys.filter(k=>dialog.modifiers.includes(k)).map(k=>dialog.display(k))
                    .concat(dialog.mainKey ? dialog.display(dialog.mainKey) : "Choose a key").join(" + ")
            }
            Tap { text:"Cancel"; onClicked:dialog.close() }
            Tap {
                text:"Use shortcut"; kind:"primary"; objectName:"use-shortcut"
                enabled:!!dialog.combo && !dialog.issue && dialog.combo!==dialog.oldKey
                onClicked:{
                    dialog.close()
                    dialog.chosen(dialog.oldKey,dialog.combo,dialog.before,dialog.after)
                }
            }
        }
    }
}
