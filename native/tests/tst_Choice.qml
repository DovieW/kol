import QtQuick
import QtTest
import "../window"

Item {
    width: 480; height: 420
    Choice {
        id: menu
        width: 320
        model: ["Global settings", "USB microphone", "OpenAI"]
        icons: ["layers", "", "brand-openai"]
        details: ["", "12 uses", ""]
    }
    TestCase {
        name: "MenuGeometry"
        when: windowShown
        function test_rowsHaveCenteredLabels() {
            menu.popup.open()
            tryCompare(menu.popup,"opened",true)
            tryVerify(()=>!!menu.popup.contentItem.itemAtIndex(2))
            for (let i=0;i<menu.count;++i) {
                const row=menu.popup.contentItem.itemAtIndex(i)
                for (const item of row.contentItem.children) {
                    if (!item.visible) continue
                    verify(item.height>=item.implicitHeight)
                    const center=item.mapToItem(row,0,item.height/2)
                    verify(Math.abs(center.y-row.height/2)<=1)
                }
            }
            menu.popup.close()
        }
    }
}
