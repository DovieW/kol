import QtQuick
import QtTest
import "../window"
import "../window/SettingsSearch.mjs" as Search

Item {
    width:600; height:440
    SettingsNavigation {
        id:side
        width:170; height:425
        cfg:({featureCleanup:true,featureRules:false,customProviders:[{id:"custom-one",name:"Echo AI"}]})
        portal:false; section:0; version:"4"
    }
    Flickable {
        id:view
        x:200; width:360; height:350; contentHeight:1250
        Setting { id:first; label:"Here"; x:10; y:12; width:330 }
        Setting { id:last; label:"There"; x:10; y:1180; width:330 }
    }
    SettingHighlight { id:marker; viewport:view }
    TestCase {
        name:"SettingsSearch"
        when:windowShown
        SignalSpy { id:spy; target:side; signalName:"select" }
        function test_restricted_features() {
            const managed={featureCli:false,featureMeetings:false,featureYouTube:false,featureFiles:false,
                           featureMods:false,featureBrowser:false,featureScreenshots:false}
            const cfg=Object.assign({featureCleanup:true,featureRules:true,managedFeatures:managed,
                                    customProviders:[{id:"custom-stale",name:"Stale provider",source:"mods"}]},managed)
            for (const query of ["Command line","YouTube","Meetings","Desktop Mods","Stale provider",
                                 "Browser connection","Allow screenshot context"])
                compare(Search.results(query,cfg,true,"windows",false).length,0,query)
            compare(Search.results("Command line",{featureCli:false},false,"windows",false)[0].page,2)
        }
        function test_terms() {
            const run=text=>Search.results(text,side.cfg,false,"windows",false)
            compare(run("shared transcripts").length,0)
            compare(Search.results("shared transcripts",{sharedAvailable:true},false,"windows",false)[0].page,2)
            compare(run("kol has focus")[0].page,8)
            compare(run("clipboard warnings")[0].page,8)
            compare(run("jitter")[0].anchor,"Smoothness")
            compare(run("mic startup")[0].expand,"startup")
            compare(run("run benchmark")[0].anchor,"Microphone startup benchmark")
            compare(run("compare settings")[0].anchor,"Microphone startup benchmark")
            compare(run("compare formats")[0].anchor,"Compare formats")
            compare(run("echo api")[0].anchor,"provider-custom-one")
            compare(run("light llm")[0].anchor,"litellm-")
            compare(run("customer budget")[0].page,7)
            compare(run("overlay opacity").length,2)
            compare(run("chrome").length,0)
            compare(run("desktop mods").length,0)
            compare(run("  ? ").length,0)
            compare(run("instructions")[0].page,1)
            compare(run("stop and send")[0].anchor,"shortcut-send")
        }
        function test_keyboard() {
            const field=side.children.find(child=>child instanceof Field)
            verify(field)
            field.forceActiveFocus()
            field.text="opacity"
            wait(50)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(spy.count,1)
            compare(spy.signalArguments[0][1].anchor,"Border opacity")
            keyClick(Qt.Key_Escape)
            compare(side.searching,false)
        }
        function test_jump() {
            verify(marker.jump(view.contentItem,"There"))
            compare(view.contentY,900)
            tryVerify(()=>marker.opacity>.95)
            verify(marker.jump(view.contentItem,"Invisible|Here"))
            compare(view.contentY,0)
            compare(marker.target,first)
            tryCompare(marker,"target",null,2500)
            compare(marker.opacity,0)
        }
    }
}
