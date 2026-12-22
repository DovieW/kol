import QtQuick
import QtTest
import "../window"

Item {
    id: fixture
    width: 760
    height: 540
    property var requests: []
    function call(command,args,done,failed,quiet) {
        requests.push({command,done,failed,quiet})
    }
    BrowserSetup { id: setup; host: fixture }
    TestCase {
        name: "BrowserSetup"
        when: windowShown
        function take(command) {
            const request=fixture.requests.shift()
            verify(!!request)
            compare(request.command,command)
            verify(request.quiet)
            return request
        }
        function init() { fixture.requests=[] }
        function cleanup() {
            setup.close()
            tryCompare(setup,"visible",false)
        }
        function test_liveCheckAndCompletion() {
            setup.start(true)
            take("browser.export").done({file:"kol-chrome-1.4.0 (2).zip"})
            compare(setup.file,"kol-chrome-1.4.0 (2).zip")
            compare(setup.stateName,"waiting")
            tryCompare(setup,"opened",true)
            verify(setup.height<=fixture.height)
            take("browser.status").done({connected:false})
            tryVerify(()=>fixture.requests.length===1)
            take("browser.status").done({connected:true,compatible:true})
            verify(setup.ready)
            setup.check()
            compare(fixture.requests.length,0)
        }
        function test_alreadyInstalledAndOutdated() {
            setup.start(false)
            take("browser.install").done(true)
            take("browser.status").done({connected:true,compatible:false})
            verify(setup.mismatch)
            setup.start(true)
            take("browser.export").done({file:"kol-chrome-1.4.0.zip",error:"Could not register helper"})
            compare(setup.error,"Could not register helper")
            compare(setup.file,"kol-chrome-1.4.0.zip")
            verify(!setup.active)
            setup.start(false)
            take("browser.install").failed("Retry failed")
            compare(setup.error,"Retry failed")
        }
        function test_lateReplyCannotRestartCheck() {
            setup.start(true)
            const download=take("browser.export")
            setup.close()
            setup.start(false)
            download.done({file:"kol-chrome-1.4.0.zip"})
            take("browser.install").done(true)
            compare(setup.file,"")
            const check=take("browser.status")
            setup.close()
            check.done({connected:true,compatible:true})
            verify(!setup.ready && !setup.active)
            compare(fixture.requests.length,0)
        }
    }
}
