pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

Panel {
    id: panel
    title: "Rules"
    required property var host
    readonly property bool dirty: apps.dirty || web.dirty
    function flush() { apps.flush(); web.flush() }
    function discard() { apps.edit(-1); web.edit(-1) }
    function openSite(address) { web.switchRule(web.rules.findIndex(r=>r.pattern===address),address) }
    property bool sites:false
    readonly property bool browserAllowed: host.config.featureBrowser !== false
    onBrowserAllowedChanged: if (!browserAllowed) sites = false
    RowLayout {
        visible:panel.browserAllowed
        Layout.fillWidth:true
        Tap { text:"Apps"; Layout.fillWidth:true; kind:panel.sites?"quiet":"active"; onClicked:panel.sites=false }
        Tap { text:"Sites"; Layout.fillWidth:true; kind:panel.sites?"active":"quiet"; onClicked:panel.sites=true }
    }
    RuleEditor {
        id:apps
        objectName:"appEditor"
        host:panel.host
        visible:!panel.sites || !panel.browserAllowed
        sites:false
    }
    ColumnLayout {
        visible:panel.sites && panel.browserAllowed
        Layout.fillWidth:true
        spacing:16
        GridLayout {
            Layout.fillWidth:true
            columns:width >= 560 ? 2 : 1
            columnSpacing:8
            rowSpacing:8
            Type { objectName:text; text:"Browser connection"; strong:true; Layout.fillWidth:true }
            RowLayout {
                Layout.fillWidth:true
                spacing:8
                Tap { text:"Download extension ZIP"; Layout.fillWidth:true; glyph:"download"; onClicked:setup.start(true) }
                Tap { text:"Connect browser"; Layout.fillWidth:true; glyph:"link"; onClicked:setup.start(false) }
            }
        }
        Rectangle { Layout.fillWidth:true; implicitHeight:1; color:Theme.line }
        RuleEditor {
            id:web
            objectName:"siteEditor"
            host:panel.host
            sites:true
        }
    }
    BrowserSetup { id:setup; host:panel.host }
}
