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
        appRules:[{app:"Editor",autoEnter:true},{app:"Mail",autoEnter:false}],
        siteRules:[],screenEnabled:true
    })
    property var status: ({})
    property var input: ({})
    property var models: []
    property var afterSave: null
    property var writes: []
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
    AppRules { id:editors; host:fixture; width:fixture.width; visible:!cleanup.visible }
    TestCase {
        name:"Autosave"
        when: windowShown
        readonly property var rules:find(editors,o=>o.objectName==="appEditor")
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
            editors.sites=true
            const site=find(editors,o=>o.objectName==="siteEditor")
            const address=find(site,o=>o.objectName==="siteAddress")
            editors.openSite("https://example.com/work")
            compare(address.text,"https://example.com/work")
            verify(!editors.dirty)
            site.delivery="copy"
            site.language="es"
            site.micId="desk"
            site.overlayId="personal"
            find(site,o=>o.objectName==="siteEnter").currentIndex=1
            find(site,o=>o.objectName==="siteCleanup").currentIndex=2
            find(site,o=>o.objectName==="siteScreen").currentIndex=2
            site.changed()
            editors.sites=false
            verify(editors.dirty)
            verify(!rules.modified)
            editors.sites=true
            const button=find(site,o=>o instanceof Tap && o.text==="Add site rule")
            verify(button.enabled)
            button.clicked()
            fixture.respond(true)
            compare(fixture.config.siteRules,[{pattern:"https://example.com/work",autoEnter:false,delivery:"copy",
                overlayPreset:"",device:"desk",language:"es",cleanup:true,screenMode:"window"}])
            compare(address.text,"")
            editors.openSite("https://example.com/work")
            compare(site.editing,0)
            compare(site.micId,"desk")
            compare(find(site,o=>o.objectName==="siteScreen").currentIndex,2)
            site.delivery="paste"
            site.changed()
            editors.flush()
            fixture.respond(true)
            compare(fixture.config.siteRules[0].delivery,"paste")
            verify(!editors.dirty)
            editors.discard()
            editors.sites=false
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
