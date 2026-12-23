import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 660
    height: 520
    property var config: ({paste:true, toggle:"F3", send:"F4", protectPasteFocus:false})
    readonly property var keys: ({backend:"Test", assigned:{}, requested:{}})
    readonly property var status: ({busy:false})
    readonly property var input: ({backend:"Test"})
    readonly property bool active: true
    readonly property bool copyOnly: false
    property bool editing: false
    property bool interrupted: false
    property var pending: null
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
        function test_escapeForCancel() {
            listen("cancel")
            keyClick(Qt.Key_Escape,Qt.ControlModifier)
            compare(fixture.config.shortcutBindings.cancel,["Ctrl+Esc"])
            listen("cancel")
            keyClick(Qt.Key_Escape)
            compare(fixture.config.shortcutBindings.cancel,["Ctrl+Esc","Esc"])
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
