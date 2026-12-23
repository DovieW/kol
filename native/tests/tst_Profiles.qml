import QtQuick
import QtQuick.Controls
import QtTest
import "../window"

Item {
    id: host
    width:780
    height:540
    property var bridge: ({newId:() => "created"})
    property var config: ({})
    property var lastPatch
    property var profileData: ({cleanupKeys:["cleanupModel","cleanupProvider","screenMode"]})
    function ask(title,message,confirm,destructive) { confirm() }
    function beforeProfileChange(action) { action() }
    function save(patch,done) {
        lastPatch = patch
        config = Object.assign({}, config, patch)
        if (done) done()
    }
    Column {
        ProfilePicker { id: overlay; host:host; group:"overlayPresets" }
        ProfilePicker { id: picker; host:host; group:"profiles" }
        ProfilePicker { id: clean; host:host; group:"cleanupProfiles" }
    }
    TestCase {
        name:"Profiles"
        when:windowShown
        function init() {
            host.config = {
                activeProfile:"one",profiles:[{id:"one",name:"Work",values:{language:"fr"}},
                    {id:"two",parent:"one",name:"Code",values:{timer:true}}],
                cleanupProfiles:[],screenEnabled:true,screenMode:"window",cleanupModel:"model",cleanupProvider:"provider"
            }
        }
        function cleanup() { picker.editor.close(); clean.editor.close() }
        function test_defaultOverlayAndDelete() {
            host.profileData=Object.assign({},host.profileData,{overlayDefaults:[{id:"orbit",name:"Orbit"}]})
            const menu=findChild(overlay,"overlayPreset")
            compare(menu.currentText,"Default")
            compare(menu.count,2)
            host.save({overlayPresets:[{id:"mine",name:"Mine",values:{}}],overlayPreset:"mine"})
            compare(overlay.selected,"mine")
            compare(overlay.current.name,"Mine")
            tryCompare(menu,"currentText","Mine",300)
            compare(menu.textAt(menu.count-1),"Delete overlay preset…")
            menu.activated(menu.count-1)
            compare(host.config.overlayPresets.length,0)
            compare(menu.currentText,"Default")
            host.save({overlayPreset:"orbit"})
            tryCompare(menu,"currentText","Orbit",300)
            menu.activated(0)
            compare(menu.count,2)
        }
        function test_menuActionsKeepSelection() {
            const menu=findChild(picker,"activeProfile")
            compare(menu.currentText,"Work")
            compare(menu.count,5)
            for (const create of [true,false]) {
                const index=picker.firstAction+(create?0:1)
                menu.currentIndex=index
                menu.activated(index)
                tryCompare(picker.editor,"visible",true)
                compare(picker.creating,create)
                compare(menu.currentText,"Work")
                compare(host.config.activeProfile,"one")
                picker.editor.close()
            }
        }
        function test_settings() {
            picker.manage(false)
            tryCompare(picker.editor, "visible", true)
            compare(picker.parents.length,0)
            picker.reset("language")
            compare(host.lastPatch.inherit,["language"])
            picker.editor.close()
            picker.manage(true)
            tryCompare(picker.editor, "visible", true)
            compare(picker.parents.length,2)
            picker.commit(false)
            compare(host.config.activeProfile,"created")
            compare(picker.current.parent,"one")
            compare(picker.current.values,{})
            picker.choose("two")
            compare(picker.current.name,"Code")
        }
        function test_cleanup() {
            clean.manage(true)
            tryCompare(clean.editor,"visible",true)
            clean.commit(false)
            compare(clean.current.values,{cleanupModel:"model",cleanupProvider:"provider",screenMode:"window"})
            clean.manage(false)
            clean.commit(true)
            compare(host.config.cleanupProfiles,[])
        }
    }
}
