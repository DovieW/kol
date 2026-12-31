import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 660
    height: 520
    property var config: ({paste:true, toggle:"F3", send:"F4", protectPasteFocus:false})
    readonly property var keys: ({backend:"Windows", assigned:{}, requested:{}})
    readonly property var status: ({busy:false})
    readonly property var input: ({backend:"Test"})
    readonly property bool active: true
    readonly property bool copyOnly: false
    property bool editing: false
    property bool interrupted: false
    property var pending: null
    property string notice: ""
    function flash(message) { notice=message }
    signal shortcutCaptured(string combo)
    readonly property var bridge: QtObject {
        function shortcut(key,mods) { return key===Qt.Key_Escape ? (mods & Qt.ControlModifier ? "Ctrl+Esc" : "Esc") : key===Qt.Key_W ? "Ctrl+W" : "" }
    }
    function call(cmd,args) { if (cmd==="shortcuts.editing") editing=args.active }
    function save(patch) { config=Object.assign({},config,patch) }
    function ask(title,message,invoke) { pending=invoke }
    Shortcut { sequences:["Ctrl+W","Escape"]; onActivated:fixture.interrupted=true }
    FocusScroll {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        contentHeight: section.height+48
        Loader {
            id: section
            x: 10; y: 24; width: 630
            sourceComponent: ShortcutsPanel { host: fixture }
        }
    }
    TestCase {
        name:"ShortcutCapture"
        when:windowShown
        function init() {
            fixture.config={paste:true,toggle:"F3",send:"F4",protectPasteFocus:false}
            fixture.pending=null
            fixture.notice=""
            fixture.interrupted=false
        }
        function listen(action) {
            const palette=findChild(section,"addShortcut")
            const selected=section.item.presets.findIndex(p=>p[0]===section.item.labels[action])
            verify(selected>=0)
            palette.currentIndex=selected
            const button=findChild(section,"capture-new")
            verify(!!button)
            button.clicked()
            tryVerify(()=>button.activeFocus && fixture.editing)
        }
        function test_mousePicker() {
            const picker=findChild(section,"shortcut-picker")
            findChild(section,"addShortcut").currentIndex=0
            findChild(section,"choose-new").clicked()
            tryVerify(()=>picker.visible)
            verify(!fixture.editing)
            findChild(picker.contentItem,"key-Ctrl").clicked()
            compare(picker.combo,"")
            const lastKey=Qt.platform.os==="osx" ? "F20" : "F24"
            const combo="Ctrl+"+lastKey
            findChild(picker.contentItem,"key-"+lastKey).clicked()
            compare(picker.combo,combo)
            findChild(picker.contentItem,"use-shortcut").clicked()
            compare(section.item.shortcuts.map(row=>row.combo),["F3","F4",combo])
            findChild(section,"choose-F3").clicked()
            findChild(picker.contentItem,"key-Right Alt").clicked()
            compare(picker.combo,"Right Alt")
            findChild(picker.contentItem,"use-shortcut").clicked()
            compare(section.item.bindings.start,["Right Alt",combo])
            compare(section.item.bindings.stop,["Right Alt",combo])
            compare(fixture.config.shortcutOrder,["Right Alt","F4",combo])
            findChild(section,"choose-Right Alt").clicked()
            findChild(picker.contentItem,"page-Numpad").clicked()
            findChild(picker.contentItem,"key-Num+7").clicked()
            compare(picker.combo,"Num+7")
            picker.close()
            compare(section.item.shortcuts[0].combo,"Right Alt")
        }
        function test_stableOrder() {
            section.item.saveRow("F3","F3","hold","")
            section.item.saveRow("","F20","start","send")
            section.item.saveRow("F4","F23","quick","")
            compare(section.item.shortcuts.map(row=>row.combo),["F3","F23","F20"])
            section.active=false
            section.active=true
            compare(section.item.shortcuts.map(row=>row.combo),["F3","F23","F20"])
            section.item.saveRow("F23","","","")
            compare(fixture.config.shortcutOrder,["F3","F20"])
        }
        function test_captureOwnsKeys() {
            listen("quick")
            keyClick(Qt.Key_Escape)
            tryVerify(()=>!fixture.editing)
            verify(!fixture.interrupted)
            verify(!fixture.config.shortcutBindings)
            listen("quick")
            keyClick(Qt.Key_W,Qt.ControlModifier)
            tryVerify(()=>!fixture.editing)
            verify(!fixture.interrupted)
            compare(fixture.config.shortcutBindings.quick,["Ctrl+W"])
            section.forceActiveFocus()
            scroll.revealFocus()
            compare(scroll.contentItem.contentY,0)
            keyClick(Qt.Key_Escape)
            tryVerify(()=>fixture.interrupted)
        }
        function test_holdTime() {
            const delay=findChild(section,"hold-ms-F3")
            compare(delay.text,"0")
            delay.forceActiveFocus()
            delay.selectAll()
            keyClick(Qt.Key_4)
            keyClick(Qt.Key_5)
            keyClick(Qt.Key_0)
            keyClick(Qt.Key_Return)
            tryCompare(fixture.config.shortcutHoldMs,"F3",450)
            compare(findChild(section,"hold-ms-F4").text,"0")
            section.item.saveRow("F3","F3","quick","send")
            compare(findChild(section,"hold-ms-F3").text,"450")
            section.item.saveRow("F3","Right Alt","quick","send")
            compare(fixture.config.shortcutHoldMs,{"Right Alt":450})
            section.active=false
            section.active=true
            const renamed=findChild(section,"hold-ms-Right Alt")
            compare(renamed.text,"450")
            renamed.text="60001"
            renamed.editingFinished()
            verify(fixture.notice.includes("60000"))
            compare(renamed.text,"450")
            renamed.text=""
            renamed.editingFinished()
            compare(fixture.config.shortcutHoldMs,{})
            section.item.saveHold("F4",500)
            section.item.saveRow("F4","","","")
            compare(fixture.config.shortcutHoldMs,{})
        }
        function test_holdTimeCompact() {
            section.width=380
            tryVerify(()=>section.item.compact)
            const delay=findChild(section,"hold-ms-F3")
            verify(delay.visible)
            compare(delay.text,"0")
            const button=findChild(section,"capture-F3")
            tryVerify(()=>delay.x>=button.x+button.width)
            tryVerify(()=>delay.x+delay.width<=section.width-2*section.item.inset)
            section.width=630
        }
        function test_clipboardDefault() {
            const toggle=findChild(section,"keep-transcript-on-clipboard")
            verify(toggle.checked)
            toggle.toggle()
            toggle.clicked()
            compare(fixture.config.keepTranscriptOnClipboard,false)
            section.active=false
            section.active=true
            verify(!findChild(section,"keep-transcript-on-clipboard").checked)
            fixture.save({paste:false})
            verify(!findChild(section,"keep-transcript-on-clipboard").visible)
        }
        function test_escapeForCancel() {
            listen("cancel")
            keyClick(Qt.Key_Escape,Qt.ControlModifier)
            compare(fixture.config.shortcutBindings.cancel,["Ctrl+Esc"])
            listen("cancel")
            keyClick(Qt.Key_Escape)
            compare(fixture.config.shortcutBindings.cancel,["Ctrl+Esc","Esc"])
            const cancel=findChild(section,"hold-ms-Esc").parent
            verify(findChild(cancel,"shortcut-cancel").enabled)
            section.item.saveHold("Esc",600)
            compare(findChild(section,"hold-ms-Esc").text,"600")
            section.item.saveRow("Esc","","","")
            compare(fixture.config.shortcutBindings.cancel,["Ctrl+Esc"])
            compare(fixture.config.shortcutHoldMs,{})
        }
        function test_toggleEnter() {
            listen("toggleEnter")
            fixture.shortcutCaptured("Ctrl+Shift+F10")
            compare(section.item.bindings.toggleEnter,["Ctrl+Shift+F10"])
            compare(section.item.bindings.start,["F3"])
            const button=findChild(section,"capture-Ctrl+Shift+F10")
            verify(!!button)
            verify(button.Accessible.name.includes("Ctrl+Shift+F10"))
        }
        function test_reverseRule() {
            listen("reverseRule")
            fixture.shortcutCaptured("F24")
            compare(section.item.bindings.reverseRule,["F24"])
            compare(section.item.bindings.start,["F3"])
            findChild(section,"addShortcut").currentIndex=3
            findChild(section,"capture-new").clicked()
            fixture.shortcutCaptured("F19")
            compare(section.item.bindings.start,["F3","F19"])
            compare(section.item.bindings.reverseRule,["F24","F19"])
        }
        function test_optionalEnterRules() {
            findChild(section,"addShortcut").currentIndex=2
            findChild(section,"capture-new").clicked()
            fixture.shortcutCaptured("F8")
            compare(section.item.bindings.start,["F3","F8"])
            compare(section.item.bindings.stop,["F3"])
            compare(section.item.bindings.send,["F4"])
            compare(section.item.bindings.ruleStop,["F8"])
        }
        function test_startThenSend() {
            compare(section.item.shortcuts.length,2)
            const palette=findChild(section,"addShortcut")
            palette.currentIndex=1
            findChild(section,"capture-new").clicked()
            fixture.shortcutCaptured("F8")
            compare(section.item.bindings.start,["F3","F8"])
            compare(section.item.bindings.send,["F4","F8"])
            compare(section.item.shortcuts.length,3)
            const button=findChild(section,"capture-F8")
            button.clicked()
            fixture.shortcutCaptured("F9")
            compare(section.item.bindings.start,["F3","F9"])
            compare(section.item.bindings.send,["F4","F9"])
        }
        function test_editRecordingOnly() {
            const picker=findChild(section,"shortcut-stop")
            picker.forceActiveFocus()
            keyClick(Qt.Key_Down)
            tryVerify(()=>section.item.bindings.stop.length===0)
            compare(section.item.bindings.start,["F3"])
            compare(section.item.bindings.stop,[])
            compare(section.item.bindings.send,["F4","F3"])
            compare(section.item.shortcuts.length,2)
            section.item.saveRow("F3","","","")
            compare(section.item.bindings.start,[])
            compare(section.item.bindings.send,["F4"])
        }
        function test_mergeAndSearch() {
            compare(section.item.reveal("quick"),"addShortcut")
            compare(section.item.preset[1],"quick")
            listen("quick")
            fixture.shortcutCaptured("F4")
            compare(section.item.bindings.quick,["F4"])
            compare(section.item.bindings.send,["F4"])
            verify(!fixture.pending)
            compare(section.item.reveal("quick"),"shortcut-quick")
        }
        function test_reassignAcrossStates() {
            listen("send")
            fixture.shortcutCaptured("F3")
            verify(!fixture.editing)
            verify(!!fixture.pending)
            compare(section.item.bindings.stop,["F3"])
            fixture.pending()
            compare(fixture.config.shortcutBindings.start,["F3"])
            compare(fixture.config.shortcutBindings.stop,[])
            compare(fixture.config.shortcutBindings.send,["F4","F3"])
        }
    }
}
