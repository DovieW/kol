import QtQuick
import QtTest
import "../window"

TestCase {
    name:"ThemePalette"
    function cleanup() {
        Theme.sources={}
        Theme.dark=false
        Theme.baseAccent="#48bc78"
    }
    function contrast(a,b) {
        const x=Theme.luminance(a)+.05
        const y=Theme.luminance(b)+.05
        return Math.max(x/y,y/x)
    }
    function test_contrast() {
        for (const onDark of [false,true]) {
            for (const color of ["#ffffff","#000000","#ffffaa","#101055","#8197ac"]) {
                Theme.dark=onDark
                Theme.baseAccent=Qt.color(color)
                Theme.sources={colorsLinked:false, backgroundColor:color+",#313131",
                    foregroundColor:color+",#404040,#fefefe",accentColor:color+",#238abc"}
                for (const fg of [Theme.ink,Theme.heading,Theme.muted,Theme.accent,Theme.red,Theme.warn])
                    verify(contrast(fg,Theme.paper)>=4.5,fg+" on "+Theme.paper)
                verify(contrast(Qt.color("#ffffff"),Theme.solid)>=4.5)
            }
        }
    }
    function test_linking() {
        Theme.sources={colorsLinked:true,backgroundColor:"#ff0000"}
        const initial=Theme.canvas.toString()
        Theme.baseAccent="#58a6ff"
        verify(initial!==Theme.canvas.toString())
        Theme.sources={colorsLinked:false,backgroundColor:"#fff0f0"}
        compare(Theme.canvas.toString(),"#fff0f0")
    }
}
