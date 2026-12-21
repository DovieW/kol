pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "SettingsSearch.mjs" as Search

ColumnLayout {
    id: side
    required property var cfg
    required property bool portal
    required property int section
    required property string version
    signal select(int page, var result)
    readonly property bool searching: !!search.text.trim()
    function clearSearch() { search.clear() }
    spacing:8
    Type { text:"Settings"; size:19; strong:true; Layout.leftMargin:8 }
    Field {
        id:search
        Layout.fillWidth:true
        placeholderText:"Find a setting"
        Accessible.name:"Find a setting"
        font.pixelSize:13
        leftPadding:28; rightPadding:side.searching?29:4
        onTextChanged: if (side.searching) results.currentIndex=0
        Keys.onEscapePressed:event=>{
            event.accepted=side.searching
            if (event.accepted) clear()
        }
        Keys.onDownPressed:event=>{
            event.accepted=side.searching
            if (event.accepted) results.incrementCurrentIndex()
        }
        Keys.onUpPressed:event=>{
            event.accepted=side.searching
            if (event.accepted) results.decrementCurrentIndex()
        }
        onAccepted:results.pick(Math.max(0,results.currentIndex))
        Glyph { name:"search"; width:15; x:8; anchors.verticalCenter:parent.verticalCenter }
        Tap {
            visible: side.searching; glyph:"close"; tip:"Clear search"; compact:true
            kind:"quiet"; anchors.right:parent.right; anchors.verticalCenter:parent.verticalCenter
            onClicked:{ search.clear(); search.forceActiveFocus() }
        }
    }
    Shortcut {
        sequences:[StandardKey.Find]; enabled:side.visible
        onActivated:{ search.forceActiveFocus(); search.selectAll() }
    }
    FocusScroll {
        id: navigation
        visible: !side.searching
        Layout.fillWidth:true; Layout.fillHeight:true
        clip:true; contentWidth:availableWidth; contentHeight:nav.implicitHeight
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            id: nav
            width:navigation.availableWidth
            height:Math.max(implicitHeight,navigation.availableHeight)
            spacing:side.height<500?2:6
            Repeater {
                model:Search.tabs
                delegate:Tap {
                    required property var modelData
                    Layout.fillWidth:true
                    visible:(modelData[0]!==1 || !!side.cfg.featureCleanup) && (modelData[0]!==6 || !!side.cfg.featureRules)
                    compact:side.height<429
                    text:modelData[1]; glyph:modelData[2]; alignLeft:true
                    kind:side.section===modelData[0]?"active":"quiet"
                    onClicked:side.select(modelData[0],null)
                }
            }
            Item { Layout.fillHeight:true }
            Type { visible:side.height>=413; Layout.leftMargin:12; size:12; color:Theme.muted; text:"Kol "+side.version }
        }
    }
    ListView {
        id:results
        visible:side.searching
        Layout.fillWidth:true; Layout.fillHeight:true; clip:true
        model:Search.results(search.text,side.cfg,Theme.modsInstalled,Qt.platform.os,side.portal)
        function pick(index) {
            const result=model[index]
            if (!result) return
            currentIndex=index
            positionViewAtIndex(index,ListView.Contain)
            side.select(result.page,result)
        }
        onModelChanged: if(count) positionViewAtBeginning()
        ScrollBar.vertical:ScrollBar {}
        spacing:3
        delegate: ItemDelegate {
            id:match
            required property int index
            required property var modelData
            width:results.width-7; padding:8; hoverEnabled:true
            Accessible.name:modelData.name+" in "+modelData.group
            Keys.onReturnPressed:clicked()
            onClicked:results.pick(index)
            contentItem:Column {
                spacing:3
                Type { width:parent.width; text:match.modelData.name; strong:true; size:13; wrapMode:Text.Wrap }
                Type { width:parent.width; text:match.modelData.group; size:12; color:Theme.muted }
            }
            background:Rectangle {
                radius:8
                color:match.ListView.isCurrentItem?Theme.shade:match.hovered?Theme.hover:"transparent"
                border.width:match.visualFocus?2:0; border.color:Theme.accent
            }
        }
        Info { visible:!results.count; width:parent.width-16; x:8; y:10; text:"No settings found. Try another search." }
    }
}
