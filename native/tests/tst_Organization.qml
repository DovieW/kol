import QtQuick
import QtTest
import "../window"

Item {
    width: 680
    height: 720
    ProviderPanel { id: panel; width: 608; host: fixture }
    TestCase {
        id: fixture
        name: "Organization"
        when: windowShown
        readonly property var work: ({
            id:"custom-work-one", source:"local", name:"Work", base:"https://gateway.example/v1",
            speech:"team-voice", text:"clean", work:{url:"https://config.example/v1/config",sync:true}
        })
        property var config: ({provider:"openai", model:"gpt-transcribe", featureCleanup:true, customProviders:[]})
        property var status: ({organization:{}})
        property var models: []
        property var request: null
        property var confirmation: null
        function save(patch) { config=Object.assign({},config,patch) }
        function call(action, args, done) {
            request = {action,args}
            if (action === "organization.connect") {
                save({customProviders:[work]})
                done()
            }
        }
        function ask(title, message, confirm) { confirmation={title,message,confirm} }
        function flash(message) {}
        function button(label, parent=panel) {
            if (parent instanceof Tap && parent.text===label && parent.visible) return parent
            for (const child of parent.children) {
                const result=button(label,child)
                if (result) return result
            }
            return null
        }
        function test_workProvider() {
            const address=findChild(panel, "organization-url")
            address.text="https://config.example"
            button("Connect organization").clicked()
            verify(confirmation.message.includes(address.text))
            compare(request, null)
            confirmation.confirm()
            compare(request,{action:"organization.connect",args:{url:"https://config.example"}})
            compare(config.provider,"openai")
            verify(!panel.dirty)
            compare(button("Connect organization"),null)
            button("Check now").clicked()
            compare(request.action,"organization.refresh")
            button("Use defaults").clicked()
            confirmation.confirm()
            compare(request,{action:"organization.defaults",args:{id:work.id}})
            findChild(findChild(panel,"provider-"+work.id),"organization-sync").click()
            compare(config.customProviders[0].work.sync,false)
            compare(config.customProviders[0].work.url,work.work.url)
            compare(button("Check now"),null)
            findChild(findChild(panel,"provider-"+work.id),"organization-sync").click()
            verify(config.customProviders[0].work.sync)
        }
    }
}
