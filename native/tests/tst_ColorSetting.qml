import QtQuick
import QtQuick.Controls
import QtTest
import "../window"

Item {
    id: fixture
    width: 580
    height: 560
    property var config: ({recordingColor:"#ffae52,#ee629c", accentColor:"#48bc78"})
    function save(patch) { config=Object.assign({},config,patch) }
    ColorSetting { id:picker; label:"Recording color"; host:fixture; key:"recordingColor"; width:fixture.width }
    ColorSetting { id:backgroundPicker; label:"Background"; host:fixture; key:"overlayBackground"; width:fixture.width; y:65 }
    TestCase {
        name:"Gradient"
        when:windowShown
        function find(item,match) {
            if (!item.visible) return null
            if (match(item)) return item
            for (const child of item.children) {
                const result=find(child,match)
                if (result) return result
            }
            return null
        }
        function test_libraryAndTransparency() {
            fixture.save({overlayBackground:"#21262d,#0d1117",overlayOpacity:70,borderOpacity:45})
            const overlay=fixture.Overlay.overlay
            mouseClick(find(backgroundPicker,item=>item.text==="Graphite" && item.click !== undefined))
            tryVerify(()=>!!find(overlay,item=>item.text==="Transparent"))
            mouseClick(find(overlay,item=>item.text==="Transparent"))
            compare(fixture.config.overlayOpacity,0)
            compare(fixture.config.borderOpacity,45)
            verify(picker.saveGradient("Twilight",["#112233","#445566"]))
            verify(!picker.saveGradient("twilight",["#112233","#445566"]))
            compare(backgroundPicker.saved.length,1)
            backgroundPicker.preset(backgroundPicker.saved[0].colors)
            compare(fixture.config.overlayOpacity,100)
            compare(backgroundPicker.currentName,"Twilight")
            picker.removeGradient(0)
            compare(fixture.config.overlayBackground,"#112233,#445566")
        }
        function test_commitWhileFocused() {
            const trigger=find(picker,item=>item.text==="Sunset" && item.click !== undefined)
            verify(trigger)
            mouseClick(trigger)
            const overlay=fixture.Overlay.overlay
            tryVerify(()=>!!find(overlay,item=>item.text==="Mix colors…"))
            const swatch=find(overlay,item=>item instanceof Button && item.Accessible.name==="Blue")
            verify(swatch)
            compare(swatch.width,swatch.height)
            compare(swatch.contentItem.width,swatch.contentItem.height)
            mouseClick(find(overlay,item=>item.text==="Mix colors…"))
            const field=find(overlay,item=>item.selectAll !== undefined)
            verify(field)
            field.forceActiveFocus()
            field.selectAll()
            for (const code of [Qt.Key_1, Qt.Key_2, Qt.Key_3, Qt.Key_A, Qt.Key_B, Qt.Key_C]) keyClick(code)
            compare(field.text,"123abc")
            // Closing the host need not cause an editingFinished signal first.
            picker.flush()
            compare(fixture.config.recordingColor,"#123abc,#ee629c")
            mouseClick(find(overlay,item=>item.tip==="Add color"))
            compare(picker.stops.length,3)
            waitForRendering(fixture,100)
            const third=picker.stops[2]
            mouseClick(find(overlay,item=>item.tip==="Reverse gradient"))
            compare(picker.stops,[third,"#ee629c","#123abc"])
            mouseClick(find(overlay,item=>item.tip==="Remove color"))
            compare(picker.stops,["#ee629c","#123abc"])
            const name=find(overlay,item=>item.objectName==="gradientName")
            verify(name)
            name.text="My mix"
            waitForRendering(fixture,100)
            mouseClick(find(overlay,item=>item.text==="Save copy" && item.click !== undefined))
            tryCompare(picker.saved,"length",1)
            tryVerify(()=>!!find(overlay,item=>item instanceof Button && item.Accessible.name==="My mix"))
            compare(picker.saved[0].colors,"#ee629c,#123abc")
            keyClick(Qt.Key_Escape)
            picker.removeGradient(0)
        }
    }
}
