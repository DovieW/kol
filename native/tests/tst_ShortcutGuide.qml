import QtQuick
import QtTest
import "../window/ShortcutGuide.mjs" as Guide

TestCase {
    name:"ShortcutGuide"

    function test_pinnedPasteKeepsItsDestination() {
        const config={paste:false,plasmaPaste:"copy",profiles:[
            {id:"family",values:{delivery:"paste"}},
            {id:"editor",parent:"family",values:{}}
        ]}
        compare(Guide.ruleDelivery(config,"editor"),"paste")
        compare(Guide.ruleDelivery(config,""),"history")
        config.paste=true
        compare(Guide.ruleDelivery(config,""),"copy")
        compare(Guide.delivery(config,"paste"),"paste")
        config.profiles[1].values.delivery="history"
        compare(Guide.ruleDelivery(config,"editor"),"history")
    }

    function test_macPasteRechecksBeforeOfferingSettings() {
        const calls=[]
        let openSettings=null
        let ready=true
        const host={
            input:{backend:"macOS",ready:false},
            call:(action,params,done)=>{
                calls.push(action)
                if (action==="paste.status") done({backend:"macOS",ready})
            },
            flash:message=>calls.push("flash"),
            ask:(label,message,accept)=>{ openSettings=accept }
        }
        Guide.checkMacPaste(host)
        verify(host.input.ready)
        compare(openSettings,null)
        compare(calls,["paste.status","flash"])
        ready=false
        Guide.checkMacPaste(host)
        verify(!host.input.ready)
        compare(calls,["paste.status","flash","paste.status"])
        openSettings()
        compare(calls[3],"paste.grant")
    }
    function test_nativeKeyLabels() {
        const config={onboarded:false,paste:true,toggle:"Ctrl+K"}
        const bridge={shortcutText:key=>key==="Ctrl+K" ? "⌘K" : key}
        const keys={requested:{toggle:"Ctrl+K"},assigned:{toggle:"⌘J"}}
        compare(Guide.guide(config,keys,bridge).key,"⌘K")
        compare(Guide.bindings(config).start[0],"Ctrl+K")
        config.onboarded=true
        compare(Guide.guide(config,keys,bridge).key,"⌘J")
    }
    function test_onboardingAndPortal() {
        const config={onboarded:false,paste:true,toggle:"F3",send:"F4"}
        const keys={requested:{toggle:"F3",send:"F4"},assigned:{send:"F4"}}
        compare(Guide.guide(config,keys).key,"F3")
        config.onboarded=true
        compare(Guide.guide(config,keys).key,"")
        keys.assigned.toggle="F10"
        compare(Guide.guide(config,keys).text,"Press F10 to start. Press it again to paste into the active app.")
    }
    function test_configuredHoldUsesAssignedKey() {
        const config={onboarded:true,paste:true,toggle:"F3",shortcutHoldMs:{F3:450,F8:100}}
        const keys={requested:{toggle:"F3",hold:"F8"},assigned:{toggle:"F10",hold:"F8"}}
        compare(Guide.guide(config,keys).text,"Hold F10 for 450 ms to start. Hold it again for 450 ms to paste into the active app.")
        config.shortcutBindings={hold:["F8"]}
        compare(Guide.guide(config,keys).text,"Hold F8 for 100 ms to dictate. Release it to finish.")
    }
    function test_splitAndShared() {
        const config={onboarded:true,paste:true,shortcutBindings:{start:["F5","F3"],stop:["F6"],send:["F3"]}}
        const keys={requested:{start:"F5",stop:"F6","start-send":"F3"},
                    assigned:{start:"F5",stop:"F7","start-send":"F3"}}
        compare(Guide.guide(config,keys).text,"Press F5 to start. Press F7 to paste into the active app.")
        delete keys.assigned.start
        compare(Guide.guide(config,keys).text,"Press F3 to start. Press it again to paste and send Enter.")
        config.delivery="copy"
        compare(Guide.guide(config,keys).text,"Press F3 to start. Press it again to copy to the clipboard.")
        config.delivery="history"
        compare(Guide.guide(config,keys).text,"Press F3 to start. Press it again to save to history.")
    }
    function test_otherWaysToRecord() {
        const config={onboarded:true,toggle:"F3",shortcutBindings:{hold:["F8"],quick:["F9"]}}
        const keys={requested:{hold:"F8",quick:"F9"},assigned:{hold:"F8",quick:"F9"}}
        compare(Guide.guide(config,keys).text,"Press F9 to record without an overlay. Choose Stop in Kol to finish.")
        delete keys.assigned.quick
        compare(Guide.guide(config,keys).text,"Hold F8 to dictate. Release it to finish.")
        config.shortcutBindings={start:[]}
        compare(Guide.guide(config,keys).label,"No start shortcut")
    }
}
