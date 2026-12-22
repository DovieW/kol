pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: setup
    required property var host
    property string file: ""
    property string error: ""
    property string stateName: ""
    property int generation: 0
    property int attempts: 0
    readonly property bool active: stateName==="starting" || stateName==="waiting"
    readonly property bool ready: stateName==="ready"
    readonly property bool mismatch: stateName==="outdated"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(520,parent.width-32)
    padding: 24
    modal: true
    focus: true
    enter: Appear {}
    background: Rectangle { color: Theme.paper; radius: 16; border.color: Theme.line }

    function start(download) {
        const ticket=++generation
        poll.stop()
        if (!visible || download) file=""
        error=""
        stateName="starting"
        attempts=0
        open()
        host.call(download ? "browser.export" : "browser.install", {}, result=>{
            if (ticket!==generation) return
            if (download) file=result.file
            if (result.error) {
                failed(ticket,result.error)
                return
            }
            stateName="waiting"
            check()
        }, message=>failed(ticket,message),true)
    }
    function failed(ticket,message) {
        if (ticket!==generation) return
        stateName="failed"
        error=message
    }
    function check() {
        if (!visible || stateName!=="waiting") return
        const ticket=generation
        attempts++
        host.call("browser.status",{}, info=>{
            if (ticket!==generation) return
            if (info.connected && info.compatible) stateName="ready"
            else if (info.connected && !file) stateName="outdated"
            else if (attempts>=120) stateName=info.connected ? "outdated" : "timeout"
            else poll.restart()
        }, message=>failed(ticket,message),true)
    }
    onAboutToHide: {
        generation++
        poll.stop()
        stateName=""
    }
    Timer { id:poll; interval:1000; onTriggered:setup.check() }
    contentItem: ColumnLayout {
        spacing: 14
        RowLayout {
            spacing: 10
            Glyph {
                id:indicator
                name:setup.ready ? "check" : setup.active ? "refresh-cw" : "circle-alert"
                color:setup.error ? Theme.red : Theme.accent
                Layout.preferredWidth:20
                RotationAnimator on rotation {
                    running:setup.visible && setup.active && Theme.animate
                    from:0; to:360; duration:1500; loops:Animation.Infinite
                    onStopped:indicator.rotation=0
                }
            }
            Type {
                size:19; strong:true; Layout.fillWidth:true
                text:setup.ready ? "Browser connected" : setup.mismatch ? "Update the extension" :
                     setup.stateName==="starting" ? "Preparing the connection" :
                     setup.file && setup.active ? "Install the Kol extension" : setup.active ? "Waiting for Chrome or Chromium" : "Browser not connected"
            }
        }
        Info {
            Layout.fillWidth:true
            visible:!!setup.error
            color:Theme.red
            text:setup.error
        }
        Info {
            Layout.fillWidth:true
            visible:!!text
            text:setup.ready ? "Add full site rules here or use the Kol toolbar button in Chrome for quick changes." :
                 setup.mismatch ? "The installed extension uses a different version. Install the latest ZIP from Kol." :
                 setup.file ? "Kol saved the Chrome extension in Downloads. It connects automatically after installation." :
                 setup.stateName==="starting" || setup.error ? "" :
                 "Open Chrome or Chromium and select Kol in the Extensions menu. The extension connects automatically."
        }
        ColumnLayout {
            visible:!!setup.file && !setup.ready
            spacing:10
            RowLayout {
                Type { text:"1.  Open chrome://extensions"; strong:true; Layout.fillWidth:true }
                Tap {
                    compact:true; text:feedback.running ? "Copied" : "Copy address"
                    glyph:feedback.running ? "check" : "copy"
                    onClicked:{setup.host.copy("chrome://extensions"); feedback.restart()}
                    Timer { id:feedback; interval:1600 }
                }
            }
            Type { text:"2.  Turn on Developer mode."; strong:true }
            Type {
                Layout.fillWidth:true; wrapMode:Text.Wrap; strong:true
                text:"3.  Drag "+setup.file+" from Downloads onto the Extensions page."
            }
            Info {
                Layout.fillWidth:true
                text:"If your browser needs a folder, extract the ZIP, choose Load unpacked and select the folder containing manifest.json. Keep the folder in place."
            }
        }
        Info {
            visible:setup.stateName==="timeout"
            Layout.fillWidth:true
            text:"Open Kol from the browser’s Extensions menu, then try again."
        }
        RowLayout {
            Layout.fillWidth:true
            Tap {
                visible:!setup.ready && setup.stateName!=="starting" && (!setup.file || setup.mismatch)
                text:"Download ZIP"; glyph:"download"; onClicked:setup.start(true)
            }
            Item { Layout.fillWidth:true }
            Tap {
                visible:!setup.active && !setup.ready
                text:"Try again"; onClicked:setup.start(false)
            }
            Tap {
                text:setup.ready ? "Done" : "Close"
                kind:setup.ready ? "primary" : "normal"
                onClicked:setup.close()
            }
        }
    }
}
