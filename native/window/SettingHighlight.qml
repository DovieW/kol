import QtQuick

Rectangle {
    id: glow
    property Item target
    property Flickable viewport
    function locate(node, name) {
        if (!node || !node.visible) return null
        if (node.objectName===name) return node
        for (const item of node.children) {
            const match=locate(item,name)
            if(match) return match
        }
        return null
    }
    function jump(node,names) {
        for(const key of names.split("|")) {
            const item=locate(node,key)
            if (item) { show(item); return true }
        }
        return false
    }
    function show(item) {
        if (!item) return
        target=item
        origin=item.mapToItem(parent,0,0)
        if(viewport) {
            viewport.cancelFlick()
            const top=item.mapToItem(viewport.contentItem,0,0).y
            const y=top-Math.max(12,(viewport.height-height)/2)
            viewport.contentY=Math.max(viewport.originY,Math.min(y,viewport.originY+viewport.contentHeight-viewport.height))
        }
        pulse.restart()
    }
    property point origin
    parent:viewport ? viewport.contentItem : null
    x:Math.max(0,origin.x-5); y:Math.max(0,origin.y-5)
    width: target ? target.width+10 : 0
    height: !target ? 0 : (viewport && target.height > viewport.height-32 ? 56 : target.height+10)
    color: Qt.alpha(Theme.accent,.17)
    radius:10; z:100
    border.color:Qt.alpha(Theme.accent,.7)
    opacity:0
    visible: !!target && opacity>0
    SequentialAnimation {
        id: pulse
        NumberAnimation { target:glow; property:"opacity"; from:0; to:1; duration:145; easing.type:Easing.OutQuad }
        PauseAnimation { duration:1055 }
        NumberAnimation { target:glow; property:"opacity"; to:0; duration:800; easing.type:Easing.InOutQuad }
        ScriptAction { script:glow.target=null }
    }
}
