pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
Panel {
    id: form
    required property var host
    function reveal(group) {
        if (group==="startup") startup.checked=true
        if (group==="mic" && expand.visible) expand.checked=true
    }
    readonly property bool comparing: !!host.status.comparing
    readonly property var report: host.formatReport || ({})
    readonly property bool sameMic: !!report.device && report.device===host.selectedMic?.id
    function median(samples) {
        return Array.from(samples).sort((a,b)=>a-b)[1]
    }
    function summary() {
        if (comparing) return "Opening the microphone · " + Math.min((report.step || 0)+1,report.total || 6)+" of "+(report.total || 6)
        if (!sameMic) return !report.device && !host.selectedMic ? report.message || "" : ""
        const options=report.startup || {}
        if (Object.keys(options).some(key=>options[key]!==host.config[key])) return ""
        if (report.message) return report.message
        if (report.repeatCurrent?.length===3) {
            const row=(label,off,actual)=>{
                const a=median(off), b=median(actual)
                return label+" · "+a+" ms → "+b+" ms ("+(a===b?"same":Math.abs(b-a)+" ms "+(b<a?"faster":"slower"))+")"
            }
            return "Median of 3 · All off ("+report.offRate/1000+" kHz) → Current ("+report.currentRate/1000+" kHz)"+
                "\n"+row("First dictation",report.direct,report.native)+
                "\n"+row("Repeat",report.repeatOff,report.repeatCurrent)+
                "\nStream reused "+report.reused+"/3 · Pre-roll "+median(report.coverage)+" ms"
        }
        if (report.direct?.length!==3 || report.native?.length!==3) return ""
        const speech=median(report.direct), preferred=median(report.native)
        const times="Median startup · 16 kHz " + speech + " ms     Native (" + report.rate/1000 + " kHz) " + preferred + " ms"
        const delta=Math.abs(speech-preferred)
        if (delta < Math.max(15,Math.min(speech,preferred)*.1)) return times+"\nBoth formats started at a similar speed."
        return times+"\n"+(preferred < speech ? "Native format" : "16 kHz")+" started "+delta+" ms faster in this test."
    }
    readonly property bool testing: !!host.status.test && !!host.status.recording
    // An edit can lose focus on the same click that reorders the device.
    // Keep the latest write until acknowledged so neither change is lost.
    property var saving: null
    readonly property var mics: {
        if (saving) return saving
        const saved=(host.config.microphones || []).slice()
        for (const d of host.devices.slice().sort((a,b)=>Number(b.default)-Number(a.default)).concat(host.offlineMics || [])) {
            if (!saved.some(m=>m.id===d.id))
                saved.push({id:d.id,name:"",enabled:true})
        }
        return saved
    }
    readonly property int hiddenCount:mics.filter(m=>!m.enabled).length
    readonly property var shown:mics.map((m,i)=>i).filter(i=>revealHidden.checked || mics[i].enabled)
    function commit(rows,forgotten="") {
        const patch={microphones:rows}
        if ((forgotten && forgotten===host.config.device) || rows.some(m=>m.id===host.config.device && !m.enabled)) patch.device=""
        saving=rows
        const settle=()=>{ if (saving===rows) saving=null }
        host.save(patch,()=>{
            settle()
            if (forgotten) host.call("microphone.forget",{id:forgotten})
        },settle)
    }
    function forget(id) {
        flush()
        commit(mics.filter(m=>m.id!==id),id)
    }
    signal flush()
    function change(index,patch) {
        const next=mics.slice()
        next[index]=Object.assign({},next[index],patch)
        commit(next)
    }
    function move(index,delta) {
        // A macOS button click can leave keyboard focus in the text field.
        // Save the name against its old row before changing device order.
        flush()
        const next=mics.slice()
        const target=shown[shown.indexOf(index)+delta]
        if (target===undefined) return
        const item=next[index]
        next[index]=next[target]
        next[target]=item
        commit(next)
    }
    title: "Microphone"
    RowLayout {
        Layout.fillWidth: true
        spacing: 10
        Choice {
            Layout.fillWidth: true
            model: form.host.micOptions
            details: form.host.micCounts || []
            popup.width: Math.max(width,400)
            currentIndex: !form.host.config.device ? 0 : form.host.micIndex < 0 ? -1 : form.host.micIndex + 1
            displayText: currentIndex < 0 ? "Microphone disconnected" : currentText
            onActivated: index => form.host.selectMic(index)
        }
        Tap {
            text: form.testing && !form.comparing ? "Stop test" : "Test mic"
            glyph: form.testing && !form.comparing ? "stop" : "mic"
            enabled: !form.comparing && (form.testing || !form.host.status.busy)
            onClicked: form.host.call("record", {command:form.testing ? "stop" : "test"})
        }
    }
    RowLayout {
        Layout.fillWidth:true
        spacing:12
        Tap {
            text:"Find my microphone"; glyph:"mic"
            enabled:!form.host.status.recording && !form.host.inMeeting
            onClicked:{ form.flush(); form.host.findMic() }
        }
        Info {
            Layout.fillWidth:true
            visible:!!form.host.status.recording || !!form.host.inMeeting
            text:"Finish recording to compare microphones."
        }
    }
    Rectangle {
        color: Theme.line; radius: 3; implicitHeight: 6
        Layout.fillWidth: true
        visible: form.testing && !form.comparing
        Rectangle { height: parent.height; radius: 3; color: Theme.solid; width: parent.width * Math.min(1,Math.max(0,form.host.levels.peak || 0)) }
    }
    Info {
        objectName:"microphoneStatus"
        Layout.fillWidth:true
        text:!form.host.selectedMic && !form.testing ?
             (!form.host.devices.length ? "Connect a microphone or check microphone access, then try Test mic." :
              !form.host.enabledMics.length ? "Show hidden mics under Names & priority and turn one on." :
              "This input is unavailable. Choose a connected mic or turn on Automatic fallback.") :
             (form.testing ? "Testing · " : "Current · ")+form.host.micLabel +
             (form.host.status.recording ? ". Changes apply to the next recording." : "")
    }
    Setting {
        label:"Automatic fallback"
        help:"If a mic disconnects or stops sending audio, continue the same recording on the next enabled mic."
        Toggle { checked:!!form.host.config.micFallback; onClicked:form.host.save({micFallback:checked}) }
    }
    Setting {
        label: "Minimum dictation length"
        help: "Silently discard shorter recordings. Set to 0 to keep all lengths."
        RowLayout {
            Field {
                objectName: "minimumDictationMs"
                implicitWidth: 84
                readonly property int saved: form.host.config.minimumDictationMs ?? 750
                text: String(saved)
                validator: IntValidator { bottom: 0; top: 5000 }
                onEditingFinished: {
                    if (acceptableInput && Number(text) !== saved)
                        form.host.save({minimumDictationMs: Number(text)})
                    text = Qt.binding(() => String(saved))
                }
            }
            Type { text: "ms" }
        }
    }
    Tap {
        id: startup; objectName:text
        visible: !!form.host.config.onboarded
        text: "Microphone startup"
        onPressed: if (checked && form.comparing) form.host.call("test.end")
        glyph: checked ? "down" : "next"
        alignLeft: true; checkable: true; kind: "quiet"
    }
    ColumnLayout {
        visible: startup.checked
        Layout.fillWidth: true
        spacing: 14
        Setting {
            label: "Keep microphone warm"
            help: "Keep the mic open after dictation for a faster next start. Kol shows when the mic is warm."
            Choice {
                readonly property var times: [0,15,30,60,120,300,600,1800]
                model: ["Off","15 seconds","30 seconds","1 minute","2 minutes","5 minutes","10 minutes","30 minutes"]
                currentIndex: times.indexOf(form.host.config.warmSeconds || 0)
                onActivated: index => form.host.save(index ? {warmSeconds:times[index]} : {warmSeconds:0,preRoll:false})
            }
        }
        Setting {
            label: "Include the last half second"
            visible: !!form.host.config.warmSeconds
            help: "While warm, keep up to 500 ms in memory and include it in the next dictation. Otherwise Kol discards idle audio."
            Toggle { checked: !!form.host.config.preRoll; onClicked: form.host.save({preRoll:checked}) }
        }
        Setting {
            label: "Ready sound"
            help: "Play a sound when the first audio reaches the recording."
            Toggle { checked: !!form.host.config.readySound; onClicked: form.host.save({readySound:checked}) }
        }
        Setting {
            label: "Use the microphone’s native format"
            help: Qt.platform.os === "osx"
                ? "Kol already uses the native format when the mic runs above or below 16 kHz. Turn this on to always use it."
                : "Try this if your microphone starts slowly. Kol still saves 16 kHz speech audio."
            Toggle { checked: !!form.host.config.nativeInput; onClicked: form.host.save({nativeInput:checked}) }
        }
        Setting {
            label:"Microphone startup benchmark"
            help:"Compare your settings with all startup options off. Each trial measures fresh audio, then repeats after 150 ms. No audio is saved or sent."
            Tap {
                text:form.comparing ? "Stop" : "Run benchmark"
                glyph:form.comparing ? "stop" : "timer"
                enabled:form.comparing || !form.host.status.busy
                onClicked:{
                    if (form.comparing) form.host.call("test.end")
                    else {
                        form.host.formatReport={total:12}
                        form.host.call("test.formats",{startup:true})
                    }
                }
            }
        }
        Setting {
            visible:!form.comparing
            label:"Compare formats"
            help:"Time the first audio from this mic three times per format. Settings stay unchanged."
            Tap {
                text:form.comparing ? "Stop" : "Compare"
                glyph:form.comparing ? "stop" : "timer"
                enabled:form.comparing || !form.host.status.busy
                onClicked:{
                    if (form.comparing) form.host.call("test.end")
                    else {
                        form.host.formatReport={}
                        form.host.call("test.formats")
                    }
                }
            }
        }
        Info {
            Layout.fillWidth:true
            visible:!!text
            text:form.summary()
        }
        Info {
            Layout.fillWidth: true
            readonly property var timing: form.host.status.startup
            text: timing?.rate ? (timing.reused ? "Warm start" : "Cold start") + " · " + timing.rate / 1000 +
                  " kHz" + (timing.preRollMs ? " · " + timing.preRollMs + " ms pre-roll" : "") +
                  "\nTime from start in ms · Dispatch " + timing.dispatch + " · Device list " + timing.discovery +
                  " · Open " + timing.opened + " · First audio " + timing.buffer + " · First write " + timing.saved :
                  "Test the microphone or dictate to see startup times."
        }
    }
    RowLayout {
        Layout.fillWidth:true
        visible:form.mics.length>0 && (!!form.host.config.onboarded || !form.host.selectedMic)
        Tap {
            id:expand; objectName:text; Layout.fillWidth:true
            text:"Names & priority"; glyph:checked?"down":"next"; alignLeft:true
            onPressed: if (checked) form.flush()
            onCheckedChanged:if (!checked) revealHidden.checked=false
            checkable:true; kind:"quiet"
        }
        Tap {
            id:revealHidden; objectName:"showHiddenMics"
            visible:expand.checked && form.hiddenCount>0
            glyph:checked?"eye-off":"eye"; compact:true; checkable:true
            text:form.hiddenCount+" hidden"; kind:checked?"active":"quiet"
            tip:checked?"Hide disabled microphones":"Show hidden microphones"
            onPressed:form.flush()
            onVisibleChanged:if (!visible) checked=false
        }
    }
    Info {
        visible:expand.checked; Layout.fillWidth:true
        text:form.host.config.micFallback ?
            "A selected mic is tried first. Automatic follows your priority list, then the system default. Turn a mic off to hide it and prevent use." :
            "Fallback is off. Automatic uses only the system default. Turn a mic off to hide it and prevent use."
    }
    Repeater {
        model:expand.checked?form.shown.length:0
        delegate:ColumnLayout {
            id:row
            required property int index
            readonly property int position:form.shown[index] ?? -1
            readonly property var modelData:form.mics[position] || ({})
            readonly property string savedName:modelData.name || ""
            property string editedId:""
            function flush() {
                if (position>=0 && modelData.id===editedId && nameField.text.trim()!==savedName)
                    form.change(position,{name:nameField.text.trim()})
                editedId=""
            }
            Connections {
                target:form
                function onFlush() { row.flush() }
            }
            readonly property var device:form.host.devices.find(d=>d.id===modelData.id)
            readonly property var details:device || (form.host.offlineMics || []).find(d=>d.id===modelData.id)
            readonly property string original:details?.name || "Unknown microphone"
            readonly property int uses:details?.uses || 0
            Layout.fillWidth:true; spacing:4
            RowLayout {
                Layout.fillWidth:true; spacing:4
                Type { text:row.index+1; color:Theme.muted; Layout.preferredWidth:22 }
                Field {
                    id:nameField
                    Layout.fillWidth:true; maximumLength:100; placeholderText:row.original
                    text:row.savedName
                    Accessible.name:"Name for "+row.original
                    onTextEdited:row.editedId=row.modelData.id
                    onEditingFinished:row.flush()
                }
                Tap { glyph:"up"; compact:true; kind:"quiet"; tip:"Move up"; enabled:row.index>0; onClicked:form.move(row.position,-1) }
                Tap { glyph:"down"; compact:true; kind:"quiet"; tip:"Move down"; enabled:row.index+1<form.shown.length; onClicked:form.move(row.position,1) }
                Toggle {
                    checked:!!row.modelData.enabled
                    Accessible.name:"Use "+row.original
                    onClicked:{ form.flush(); form.change(row.position,{enabled:checked}) }
                }
            }
            RowLayout {
                Layout.fillWidth:true; Layout.leftMargin:26
                Info {
                    Layout.fillWidth:true
                    text:(row.device?"":"Offline · ")+(row.savedName?row.original+" · ":"")+
                         (row.device?.default?"System default · ":"")+row.uses+(row.uses===1?" use":" uses")
                }
                Tap {
                    visible:!row.device && !!row.modelData.enabled; compact:true; kind:"quiet"; text:"Forget"
                    tip:"Remove this offline mic and its preferences. Usage counts are kept."
                    onClicked:form.forget(row.modelData.id)
                }
            }
        }
    }
    Tap {
        visible:expand.checked && !!form.host.config.microphones?.length
        text:"Reset names and priority"; kind:"quiet"
        onClicked:{ form.flush(); form.host.save({microphones:form.mics.filter(m=>!m.enabled).map(m=>({id:m.id,name:"",enabled:false})),device:""}) }
    }
    onVisibleChanged: if (!visible && testing) host.call("test.end")
    Component.onDestruction: if (host && testing) host.call("test.end")
}
