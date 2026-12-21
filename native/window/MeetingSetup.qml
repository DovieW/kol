pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: form
    required property var host
    required property var entry
    property bool pending: false
    property bool retryOnly: false
    property string provider: host.config.provider || ""
    property string modelId: host.config.model || ""
    property string micId: host.config.device || ""
    readonly property var ids: Theme.forTask("transcribe").concat(Theme.custom.filter(c=>c.speech).map(c=>c.id))
    readonly property var choices: host.models.filter(m=>m.provider===provider)
    readonly property bool live: !!choices.find(m=>m.id===modelId)?.live
    readonly property bool valid: !captions.checked || choices.some(m=>m.id===modelId)
    readonly property int micIndex: host.enabledMics.findIndex(d=>d.id===micId)
    readonly property bool disconnected: !retryOnly && !!micId && micIndex < 0
    readonly property bool other: !!host.meeting?.transcription?.active && entry.id!==host.meeting.id
    signal start(var options)
    signal cancel()
    spacing:15
    function defaults() {
        provider=host.config.provider || ""
        modelId=host.config.model || ""
        micId=host.config.device || ""
        captions.checked=retryOnly || !entry.id || !!entry.captions
        computer.checked=false
    }
    Component.onCompleted:defaults()
    Type {
        Layout.fillWidth:true
        leadingIcon:form.retryOnly ? "captions" : "meeting"
        text:form.retryOnly ? "Transcribe missing audio" : form.entry.id ? "Resume meeting" : "New meeting"
        strong:true; size:21
    }
    Field {
        id:name
        visible:!form.entry.id
        Layout.fillWidth:true
        maximumLength:160; placeholderText:"Meeting name"; Accessible.name:placeholderText
        text:"Meeting · "+Qt.formatDateTime(new Date(),"MMM d, h:mm AP")
        onActiveFocusChanged:if (activeFocus) selectAll()
    }
    Setting {
        visible:!form.retryOnly
        label:"Microphone"; glyph:"mic"
        help:form.disconnected ? "Choose a connected mic or Automatic." :
             !form.host.devices.length ? "Connect a mic and check microphone access." :
             !form.host.enabledMics.length ? "Enable a mic in Settings → Dictation." : ""
        Choice {
            id:mic
            objectName:"meetingMicrophone"
            Layout.preferredWidth:Math.min(320, form.width-170)
            model:form.host.micOptions
            details:form.host.micCounts
            savedLabel:"Microphone disconnected"
            currentIndex:!form.micId ? 0 : form.micIndex<0 ? -1 : form.micIndex+1
            onActivated:i=>form.micId=i ? form.host.enabledMics[i-1].id : ""
        }
    }
    Setting {
        visible:!form.retryOnly
        label:"Include computer audio"
        glyph:"volume-2"
        help:"Mix sound from other apps with your microphone. Headphones help prevent echoes."
        Toggle { id:computer }
    }
    Setting {
        visible:!form.retryOnly
        label:"Live transcription"; glyph:"captions"
        help:!captions.checked ? "Save audio and notes on this device." :
            form.live ? "Stream audio to the selected provider as people speak." :
                        "Send short speech segments to the selected provider every few seconds."
        Toggle { id:captions; checked:true }
    }
    RowLayout {
        Layout.fillWidth:true; visible:captions.checked
        Choice {
            Layout.fillWidth:true
            Layout.preferredWidth:185
            Accessible.name:"Transcription provider"
            model:form.ids.map(id=>Theme.provider(id))
            icons:form.ids.map(id=>Theme.providerIcon(id))
            currentIndex:form.ids.indexOf(form.provider)
            savedLabel:Theme.provider(form.provider) || "Choose provider"
            fallbackIcon:Theme.providerIcon(form.provider)
            onActivated:i=>{
                form.provider=form.ids[i]
                form.modelId=form.choices[0]?.id || ""
            }
        }
        Choice {
            Layout.fillWidth:true
            Layout.preferredWidth:300
            Accessible.name:"Transcription model"
            currentIndex:form.choices.findIndex(m=>m.id===form.modelId)
            model:form.choices.map(m=>m.label || m.id)
            details:form.choices.map(m=>m.live?"Live":"")
            savedLabel:form.modelId || "Choose model"
            onActivated:i=>form.modelId=form.choices[i].id
        }
    }
    Rectangle { Layout.fillWidth:true; implicitHeight:1; color:Theme.line }
    Info {
        Layout.fillWidth:true
        text:form.other ? "Another meeting is still transcribing. Wait for it or open that meeting to stop transcription." :
             !form.valid ? "Choose an available model or turn off live transcription." :
             form.retryOnly ? "Send only the missing parts to this provider. Charges may apply." :
             "Get everyone’s permission. Kol keeps audio, notes and screenshots on this device until you delete the meeting."+
             (captions.checked ? " Transcription retries automatically"+(form.entry.pending?" and includes previous gaps":"")+". Charges may apply." : "")
        color:form.other || !form.valid ? Theme.warn : Theme.muted
    }
    RowLayout {
        Layout.fillWidth:true
        Tap {
            visible:form.other; glyph:"meeting"; text:"Open meeting"
            onClicked:form.host.switchTo("meeting:"+form.host.meeting.id)
        }
        Item { Layout.fillWidth:true }
        Tap { text:"Cancel"; kind:"quiet"; enabled:!form.pending; onClicked:form.cancel() }
        Tap {
            text:form.pending ? "Please wait…" : form.retryOnly ? "Transcribe" : form.entry.id ? "Resume recording" : "Start meeting"
            glyph:form.retryOnly ? "captions" : "mic"; kind:"primary"
            enabled:!form.pending && !form.other && !form.disconnected && form.valid && (!!form.entry.id || !!name.text.trim())
            onClicked:form.start({id:form.entry.id || "",title:name.text.trim(),captions:captions.checked,computer:computer.checked,
                                  device:form.micId,provider:form.provider,model:form.modelId,confirmed:true})
        }
    }
}
