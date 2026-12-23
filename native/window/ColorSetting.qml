pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Setting {
    id: picker
    required property var host
    required property string key
    readonly property bool globalAccent: key==="accentColor"
    readonly property string value: host.config[key] || (globalAccent ? "#48bc78" : "")
    readonly property bool application: globalAccent || key==="foregroundColor" || key==="backgroundColor"
    readonly property bool followsAccent:key==="recordingColor" || key==="loadingColor"
    readonly property string fallback:followsAccent ? Theme.accentStops.join(",") :
        key==="overlayBackground" ? Theme.tone("#21262d", Theme.baseAccent,.09).toString()+","+Theme.tone("#0d1117",Theme.baseAccent,.035).toString() :
        key==="overlayForeground" || key==="overlayBorder" ? host.config.overlayForeground ||
            (host.config.overlayBackground && Qt.color(host.config.overlayBackground.split(",")[0]).hslLightness>.58 ? "#151922" : "#f8f8fc") :
        key==="backgroundColor" ? Theme.canvas.toString() : Theme.ink.toString()
    readonly property var stops:(value || fallback).split(",")
    readonly property var solids: [
        ["Blue","#58a6ff"], ["Teal","#25b5ae"], ["Green","#48bc78"], ["Amber","#f5ae42"],
        ["Coral","#ff785f"], ["Rose","#ee70a2"], ["Violet","#a78bfa"], ["Silver","#c6ced8"]
    ]
    readonly property var gradients: (globalAccent || followsAccent ? [] : [
        ["Graphite","#21262d,#0d1117"], ["Ink","#161735,#0a111a"], ["Porcelain","#ffffff,#edf2fa"]
    ]).concat([
        ["Ocean","#38d5cb,#599aff"], ["Sunset","#ffae52,#ee629c"], ["Aurora","#77d9eb,#58a6ff,#aa9aff"],
        ["Forest","#23aa93,#56d778,#c0ec68"], ["Nebula","#ab79ff,#ec77bf,#6bafff"], ["Ember","#ef5468,#ff984d,#ffe064"]
    ])
    readonly property bool backgroundFill:key==="overlayBackground"
    readonly property bool transparentFill:backgroundFill && host.config.overlayOpacity===0
    readonly property var saved:host.config.savedGradients || []
    readonly property string currentName:saved.find(entry=>entry.colors===value)?.name ||
        solids.concat(gradients).find(s=>s[1]===value)?.[0] || "Custom"
    function save(value) {
        const patch={[key]:value}
        if (transparentFill) patch.overlayOpacity=100
        host.save(patch)
    }
    function saveGradient(name,colors) {
        const clean=name.trim()
        if (!clean || colors.length<2 || saved.length>=64 ||
            saved.some(item=>item.name.toLowerCase()===clean.toLowerCase())) return false
        host.save({savedGradients:[{name:clean,colors:colors.join(",")},...saved]})
        return true
    }
    function removeGradient(index) {
        host.save({savedGradients:saved.filter((entry,i)=>i!==index)})
    }
    function flush() {
        if (menu.visible && menu.custom) hex.commit()
        if (settle.running) { settle.stop(); save(menu.draft.join(",")) }
    }
    function preset(value) {
        save(value)
        menu.close()
    }
    component Strip: Rectangle {
        id:strip
        required property var colors
        implicitHeight:14; radius:7
        gradient:Gradient {
            orientation:Gradient.Horizontal
            GradientStop { position:0; color:strip.colors[0] }
            GradientStop { position:strip.colors.length===3 ? .5 : 0; color:strip.colors.length===3?strip.colors[1]:strip.colors[0] }
            GradientStop { position:1; color:strip.colors[strip.colors.length-1] }
        }
    }
    Button {
        id:trigger
        objectName:"color-"+picker.key
        implicitWidth:picker.application?200:154; implicitHeight:38
        text:picker.transparentFill ? "Transparent" :
             !picker.value ? (picker.followsAccent?"App accent":"Automatic") : picker.currentName
        Accessible.name:picker.label+" · "+text
        background:Rectangle {
            color:trigger.hovered?Theme.hover:Theme.paper
            border.color:trigger.visualFocus || menu.visible ? Theme.accent:Theme.line
            radius:9
        }
        contentItem:RowLayout {
            spacing:7
            Strip { visible:!picker.transparentFill; colors:picker.stops; implicitWidth:picker.stops.length>1?32:16; implicitHeight:16; radius:8 }
            Grid {
                visible:picker.transparentFill; columns:4
                Repeater {
                    model:16
                    Rectangle {
                        required property int index
                        width:4; height:4
                        color:(index+Math.floor(index/4))%2 ? "#999999" : "#eeeeee"
                    }
                }
            }
            Type { Layout.fillWidth:true; text:trigger.text }
            Glyph { name:"down" }
        }
        onClicked:menu.visible ? menu.close() : menu.open()
    }
    Popup {
        id:menu
        parent:trigger
        margins:8
        x:trigger.width-width; y:trigger.height+5
        width:310; padding:14
        focus:true
        modal:false
        closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background:Rectangle {color:Theme.paper; border.color:Theme.line; radius:12}
        property bool custom:false
        property bool library:false
        property int deleting:-1
        readonly property bool duplicate:picker.saved.some(g=>g.name.toLowerCase()===gradientName.text.trim().toLowerCase())
        property var draft:["#48bc78"]
        property int index:0
        property real hue:0
        property real sat:1
        property real brightness:1
        function select(i) {
            index=i
            const c=Qt.color(draft[i])
            if (c.hsvHue>=0) hue=c.hsvHue
            sat=c.hsvSaturation
            brightness=c.hsvValue
            hex.text=draft[i]
        }
        function apply(colors,i) {
            settle.stop()
            draft=colors
            select(i)
            picker.save(colors.join(","))
        }
        function change() {
            const colors=draft.slice()
            colors[index]=Qt.hsva(hue,sat,brightness,1).toString()
            draft=colors
            hex.text=colors[index]
            if (!picker.application) picker.save(colors.join(","))
            else settle.restart()
        }
        Timer { id:settle; interval:180; onTriggered:picker.save(menu.draft.join(",")) }
        onAboutToShow: {
            custom=false
            library=false
            deleting=-1
            gradientName.text=""
            draft=picker.stops.slice()
            select(0)
        }
        onAboutToHide: picker.flush()
        contentItem:ColumnLayout {
            spacing:9
            RowLayout {
                Tap {
                    visible:menu.custom || menu.library; glyph:"back"; tip:"Presets"; kind:"quiet"; compact:true
                    onClicked:{
                        picker.flush()
                        menu.custom=false
                        menu.library=false
                    }
                }
                Type { text:menu.library ? "My gradients" : menu.custom ? "Mix colors" : picker.label; strong:true; Layout.fillWidth:true }
                Tap { glyph:"close"; kind:"quiet"; compact:true; tip:"Close"; onClicked:menu.close() }
            }
            ColumnLayout {
                visible:!menu.custom && !menu.library
                Layout.fillWidth:true; spacing:9
                RowLayout {
                    visible:!picker.globalAccent
                    Layout.fillWidth:true
                    Tap {
                        text:picker.followsAccent?"Follow app accent":"Automatic"; compact:true
                        glyph:!picker.value && !picker.transparentFill?"check":""
                        kind:!picker.value && !picker.transparentFill?"active":"normal"
                        Layout.fillWidth:true; onClicked:picker.preset("")
                    }
                    Tap {
                        visible:picker.backgroundFill; text:"Transparent"; compact:true
                        kind:picker.transparentFill?"active":"normal"
                        glyph:picker.transparentFill?"check":""
                        Layout.fillWidth:true
                        onClicked:{ picker.host.save({overlayOpacity:0}); menu.close() }
                    }
                }
                Type { text:"Solid colors"; size:12; color:Theme.muted }
                RowLayout {
                    spacing:7
                    Repeater {
                        model:picker.solids
                        delegate:Button {
                            id:solid
                            required property var modelData
                            implicitWidth:29; implicitHeight:29
                            Layout.minimumWidth:29; Layout.maximumWidth:29
                            Layout.minimumHeight:29; Layout.maximumHeight:29
                            padding:3; horizontalPadding:3; verticalPadding:3
                            Accessible.name:modelData[0]
                            Hint { target:solid; text:solid.modelData[0] }
                            background:Rectangle {
                                color:"transparent"; radius:width/2
                                border.color:solid.visualFocus || solid.hovered || picker.value===solid.modelData[1] ? Theme.accent : "transparent"
                            }
                            contentItem:Rectangle {radius:width/2; color:solid.modelData[1]}
                            onClicked:picker.preset(modelData[1])
                        }
                    }
                }
                Type { text:"Gradients"; size:12; color:Theme.muted }
                GridLayout {
                    Layout.fillWidth:true
                    columns:3; columnSpacing:5; rowSpacing:5
                    Repeater {
                        model:picker.gradients
                        delegate:Button {
                            id:button
                            required property var modelData
                            implicitWidth:82; implicitHeight:48; padding:6
                            Layout.fillWidth:true
                            Accessible.name:modelData[0]
                            background:Rectangle {
                                color:button.hovered ? Theme.hover : Theme.paper; radius:8
                                border.color:button.visualFocus || picker.value===button.modelData[1] ? Theme.accent : Theme.line
                            }
                            contentItem:ColumnLayout {
                                spacing:3
                                Strip { colors:button.modelData[1].split(","); Layout.fillWidth:true; implicitHeight:10 }
                                Type { text:button.modelData[0]; size:12; Layout.alignment:Qt.AlignHCenter }
                            }
                            onClicked:picker.preset(modelData[1])
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth:true
                    Tap {
                        text:"My gradients"; visible:picker.saved.length>0
                        Layout.fillWidth:true; compact:true
                        onClicked:{ menu.deleting=-1; menu.library=true }
                    }
                    Tap {
                        text:"Mix colors…"; Layout.fillWidth:true; kind:"active"; compact:true
                        onClicked:menu.custom=true
                    }
                }
            }
            ColumnLayout {
                visible:menu.library; Layout.fillWidth:true
                Info { Layout.fillWidth:true; Layout.preferredWidth:260; text:"Choose a gradient to apply a copy. Removing it from this list leaves applied colors in place." }
                ListView {
                    Layout.fillWidth:true; Layout.preferredHeight:Math.min(258,count*46)
                    clip:true; model:picker.saved; boundsBehavior:Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    delegate: RowLayout {
                        id:entry
                        required property var modelData
                        required property int index
                        width:ListView.view.width-10; height:46
                        Button {
                            id:applySaved
                            Layout.fillWidth:true; implicitHeight:40
                            Accessible.name:entry.modelData.name
                            background:Rectangle {
                                color:applySaved.hovered?Theme.hover:Theme.paper; radius:8
                                border.color:applySaved.visualFocus || picker.value===entry.modelData.colors?Theme.accent:Theme.line
                            }
                            contentItem:RowLayout {
                                Strip { colors:entry.modelData.colors.split(","); implicitWidth:52 }
                                Type { Layout.fillWidth:true; text:entry.modelData.name; elide:Text.ElideRight }
                            }
                            onClicked:picker.preset(entry.modelData.colors)
                        }
                        Tap {
                            compact:true; glyph:"trash"; tip:"Remove from My gradients"
                            text:menu.deleting===entry.index?"Remove":""
                            kind:menu.deleting===entry.index?"delete":"quiet"
                            onClicked:{
                                if (menu.deleting!==entry.index) { menu.deleting=entry.index; return }
                                const index=entry.index
                                menu.deleting=-1
                                if (picker.saved.length===1) menu.library=false
                                picker.removeGradient(index)
                            }
                        }
                    }
                }
            }
            ColumnLayout {
                visible:menu.custom; Layout.fillWidth:true; spacing:10
                Info { Layout.fillWidth:true; Layout.preferredWidth:260; text:"Changes apply here. Presets stay unchanged. Save a copy to use in other color pickers." }
                Strip { colors:menu.draft; Layout.fillWidth:true; implicitHeight:22 }
                RowLayout {
                    spacing:5
                    Repeater {
                        model:menu.draft.length
                        delegate:Button {
                            id:stop
                            required property int index
                            implicitHeight:32; implicitWidth:32; padding:4
                            Accessible.name:"Color "+(index+1)
                            background:Rectangle {
                                radius:10; color:stop.hovered?Theme.hover:"transparent"
                                border.width:2; border.color:stop.visualFocus || menu.index===stop.index ? Theme.accent : "transparent"
                            }
                            contentItem:Rectangle {radius:6; color:menu.draft[stop.index] || Theme.accent}
                            onClicked:menu.select(index)
                        }
                    }
                    Tap {
                        glyph:"plus"; tip:"Add color"; compact:true; visible:menu.draft.length<3
                        onClicked: {
                            const next=menu.draft.slice()
                            next.push(Qt.hsva((menu.hue+.2)%1, Math.max(.5,menu.sat), Math.max(.7,menu.brightness),1).toString())
                            menu.apply(next,next.length-1)
                        }
                    }
                    Item { Layout.fillWidth:true }
                    Tap {
                        glyph:"retry"; tip:"Reverse gradient"; compact:true; enabled:menu.draft.length>1
                        onClicked:menu.apply(menu.draft.slice().reverse(),menu.draft.length-menu.index-1)
                    }
                    Tap {
                        glyph:"trash"; tip:"Remove color"; compact:true; enabled:menu.draft.length>1
                        onClicked: {
                            const next=menu.draft.slice()
                            next.splice(menu.index,1)
                            menu.apply(next,Math.min(menu.index,next.length-1))
                        }
                    }
                }
                Rectangle {
                    id:spectrum
                    Layout.fillWidth:true; implicitHeight:96; radius:6
                    gradient:Gradient {
                        orientation:Gradient.Horizontal
                        GradientStop {position:0; color:"white"}
                        GradientStop {position:1; color:Qt.hsva(menu.hue,1,1,1)}
                    }
                    Rectangle {
                        anchors.fill:parent; radius:6
                        gradient:Gradient {
                            GradientStop {position:0; color:"transparent"}
                            GradientStop {position:1; color:"black"}
                        }
                    }
                    Rectangle {
                        x:menu.sat*spectrum.width-6; y:(1-menu.brightness)*spectrum.height-6
                        width:12; height:12; radius:6
                        border.width:2; border.color:"white"; color:"transparent"
                        Rectangle { anchors.fill:parent; anchors.margins:-1; radius:7; color:"transparent"; border.color:"#88000000" }
                    }
                    MouseArea {
                        anchors.fill:parent; cursorShape:Qt.CrossCursor
                        function pick(x,y) {
                            menu.sat=Math.min(1,Math.max(0,x/width))
                            menu.brightness=Math.min(1,Math.max(0,1-y/height))
                            menu.change()
                        }
                        onPressed:e=>pick(e.x,e.y)
                        onPositionChanged:e=>{ if (pressed) pick(e.x,e.y) }
                    }
                }
                Slider {
                    id:hues
                    Accessible.name:"Hue"
                    Layout.fillWidth:true; implicitHeight:20
                    value:menu.hue
                    onMoved:{ menu.hue=value;menu.change() }
                    background:Rectangle {
                        y:(hues.height-height)/2; x:6; width:hues.width-12; height:12; radius:6
                        gradient:Gradient {
                            orientation:Gradient.Horizontal
                            GradientStop {position:0; color:"#f00"}
                            GradientStop {position:.166; color:"#ff0"}
                            GradientStop {position:.333; color:"#0f0"}
                            GradientStop {position:.5; color:"#0ff"}
                            GradientStop {position:.666; color:"#00f"}
                            GradientStop {position:.833; color:"#f0f"}
                            GradientStop {position:1; color:"#f00"}
                        }
                    }
                    handle:Rectangle {
                        x:hues.visualPosition*(hues.width-width); y:(hues.height-height)/2
                        width:16;height:16; radius:8; border.width:2;border.color:"white";color:Qt.hsva(menu.hue,1,1,1)
                    }
                }
                RowLayout {
                    Type { text:"Hex"; color:Theme.muted }
                    Field {
                        id:hex; maximumLength:7; Layout.fillWidth:true; Accessible.name:"Hex color"
                        onEditingFinished: commit()
                        function commit() {
                            if (!/^#?[0-9a-f]{6}$/i.test(text)) {text=menu.draft[menu.index];return}
                            const next=menu.draft.slice()
                            next[menu.index]="#"+text.replace("#","").toLowerCase()
                            if (next[menu.index]!==menu.draft[menu.index]) menu.apply(next,menu.index)
                        }
                    }
                }
                RowLayout {
                    visible:menu.draft.length>1
                    Field {
                        id:gradientName; objectName:"gradientName"
                        placeholderText:"Name this gradient"; maximumLength:32
                        Accessible.name:"Gradient name"; Layout.fillWidth:true; Layout.minimumWidth:80
                    }
                    Tap {
                        text:"Save copy"; kind:"active"; compact:true
                        enabled:!!gradientName.text.trim() && !menu.duplicate && picker.saved.length<64
                        onClicked:{
                            picker.flush()
                            if (picker.saveGradient(gradientName.text,menu.draft)) {
                                gradientName.text=""
                                menu.custom=false
                                menu.library=true
                            }
                        }
                    }
                }
                Info {
                    Layout.fillWidth:true; Layout.preferredWidth:260
                    visible:menu.draft.length===1 || menu.duplicate || picker.saved.length>=64
                    text:menu.draft.length===1?"Use + to add a second color.":menu.duplicate?"Choose a different name.":"Remove a gradient before saving another."
                }
            }
        }
    }
}
