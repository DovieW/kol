import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 700
    height: 750
    property var config: ({
        cleanup:true,cleanupPrompt:"First",cleanupProvider:"groq",cleanupModel:"llama-3.3-70b-versatile",
        serviceTier:"default",effort:"auto",screenMode:"off",featureCleanup:true,paste:true,
        appRules:[{app:"Editor",autoEnter:true},{app:"Mail",autoEnter:false}]
    })
    property var status: ({})
    property var input: ({})
    property var models: []
    property var afterSave: null
    property var writes: []
    property var siteRequest:null
    function call(command,args,done) { siteRequest={command,args}; done({saved:true}) }
    function save(patch,done,failed) { writes.push({patch,done,failed}) }
    function whenSaved(action) { if (writes.length) afterSave=action; else action() }
    function respond(success) {
        const write=writes.shift()
        if (!success) { afterSave=null; write.failed(); return }
        config=Object.assign({},config,write.patch)
        write.done()
        if (afterSave && !writes.length) {
            const action=afterSave
            afterSave=null
            action()
        }
    }
    CleanupPanel { id:cleanup; host:fixture; width:fixture.width }
    AppRules { id:rules; host:fixture; width:fixture.width; visible:!cleanup.visible }
    TestCase {
        name:"Autosave"
        when: windowShown
        function find(item,match) {
            if (match(item)) return item
            for (const child of item.children) {
                const result=find(child,match)
                if (result) return result
            }
            return null
        }
        function test_siteRule() {
            cleanup.visible=false
            rules.sites=true
            const address=find(rules,o=>o.objectName==="siteAddress")
            address.text="https://example.com/work"
            find(rules,o=>o.objectName==="siteEnter").currentIndex=1
            const button=find(rules,o=>o instanceof Tap && o.text==="Add site rule")
            verify(button.enabled)
            button.clicked()
            compare(fixture.siteRequest,{command:"browser.addRule",args:{pattern:"https://example.com/work",autoEnter:false}})
            compare(address.text,"")
            rules.sites=false
        }
        function test_promptRetry() {
            cleanup.visible=true
            const prompt=find(cleanup,item=>item instanceof Area)
            verify(prompt)
            prompt.forceActiveFocus()
            prompt.text="New instructions"
            cleanup.flush()
            // Restoring the original while the first write is in flight must
            // still send a second write. Only the last acknowledgement counts.
            fixture.afterSave=()=>fail("navigated away during edit")
            prompt.text="First"
            compare(fixture.afterSave,null)
            cleanup.flush()
            compare(fixture.writes.length,2)
            fixture.respond(true)
            compare(fixture.config.cleanupPrompt,"New instructions")
            fixture.respond(false)
            verify(cleanup.edited)
            cleanup.flush()
            fixture.respond(true)
            compare(fixture.config.cleanupPrompt,"First")
            verify(!cleanup.edited)
            prompt.text="   "
            cleanup.flush()
            verify(cleanup.invalid)
            compare(fixture.writes.length,0)
            rules.forceActiveFocus()
            cleanup.discard()
            compare(prompt.text,"First")
        }
        function test_ruleRetryBeforeSwitch() {
            cleanup.visible=false
            rules.edit(0)
            const enter=find(rules,item=>item instanceof Choice && item.model[1]==="Off")
            verify(enter)
            enter.currentIndex=1
            enter.activated(1)
            rules.flush()
            enter.currentIndex=2
            enter.activated(2)
            rules.switchRule(1)
            compare(fixture.writes.length,2)
            fixture.respond(true)
            compare(fixture.config.appRules[0].autoEnter,false)
            fixture.respond(false)
            verify(rules.modified)
            compare(rules.editing,0)
            rules.switchRule(1)
            fixture.respond(true)
            compare(fixture.config.appRules[0].autoEnter,true)
            compare(rules.editing,1)
            verify(!rules.modified)
        }
        function test_ruleStoresExplicitDefaults() {
            cleanup.visible=false
            rules.edit(-1)
            const app=find(rules,item=>item instanceof Field && item.placeholderText==="Application ID or executable")
            app.text="Code"
            rules.delivery="paste"
            rules.overlayId="personal"
            rules.cleanupId="default"
            rules.save()
            fixture.respond(true)
            const index=fixture.config.appRules.length-1
            compare(fixture.config.appRules[index],{app:"Code",delivery:"paste",overlayPreset:"",cleanupProfile:""})
            rules.edit(index)
            compare(rules.delivery,"paste")
            compare(rules.overlayId,"personal")
            compare(rules.cleanupId,"default")
        }
    }
}
