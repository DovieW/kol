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
        function listen(action,index) {
            const button=findChild(section,"capture-"+action+"-"+index)
            verify(!!button)
            button.clicked()
            tryVerify(()=>button.activeFocus && fixture.editing)
        }
        function test_captureOwnsKeys() {
            listen("quick",0)
            keyClick(Qt.Key_Escape)
            tryVerify(()=>!fixture.editing)
            verify(!fixture.interrupted)
            verify(!fixture.config.shortcutBindings)
            listen("quick",0)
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
            listen("cancel",0)
            keyClick(Qt.Key_Escape,Qt.ControlModifier)
            compare(fixture.config.shortcutBindings.cancel,["Ctrl+Esc"])
            listen("cancel",1)
            keyClick(Qt.Key_Escape)
            compare(fixture.config.shortcutBindings.cancel,["Ctrl+Esc","Esc"])
        }
        function test_reassignAcrossStates() {
            listen("send",1)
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
