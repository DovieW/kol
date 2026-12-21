import QtQuick
import QtQuick.Controls

ScrollView {
    id: view
    function revealFocus() {
        const field = view.Window.window?.activeFocusItem
        const flick = contentItem as Flickable
        // Rebuilding a delegate can hand focus back to the loader for the
        // whole section. Only scroll to the next control, never the section.
        if (!visible || !field || !flick || !field.visible || field instanceof Loader) return
        let ancestor=field.parent
        while (ancestor && ancestor!==flick.contentItem) ancestor=ancestor.parent
        if (!ancestor) return
        const top=field.mapToItem(flick.contentItem,0,0).y
        const bottom=top+field.height
        const margin=9
        const minY=flick.originY
        const maxY=Math.max(minY,minY+flick.contentHeight-flick.height)
        if (top<flick.contentY+margin)
            flick.contentY=Math.max(minY,top-margin)
        else if (bottom>flick.contentY+flick.height-margin)
            flick.contentY=Math.min(maxY,bottom+margin-flick.height)
    }
    Connections {
        target:view.Window.window
        function onActiveFocusItemChanged() { Qt.callLater(view.revealFocus) }
    }
}
