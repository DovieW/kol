import QtQuick
import QtTest
import "../window"

Item {
    width: 760
    height: 540
    ProviderPanel { id: panel; width: 610; host: fixture }
    TestCase {
        id: fixture
        name: "LiteLLM"
        when: windowShown
        readonly property var direct: ({
            id:"custom-one", name:"Lab", source:"local", base:"https://lab.example/v1",
            speech:"voice", text:"clean", imageInput:true
        })
        readonly property var shared: ({
            id:"custom-two", name:"Shared", source:"mods", base:"https://other.example/v1",
            speech:"", text:"clean"
        })
        property var config: ({provider:"openai", model:"gpt-transcribe", featureCleanup:true, customProviders:[direct, shared]})
        property var models: []
        property string username: "test-user"
        property var added: null
        function call(method, args, done) {
            if (method==="provider.add") {
                added = args
                done()
                return
            }
            compare(method,"provider.username")
            done(username)
        }
        function save(patch, done) {
            config = Object.assign({}, config, patch)
            done()
        }
        function setSnapshot() {}
        function flash() {}
        function field(name) {
            const item = findChild(panel, name)
            verify(!!item, name)
            return item
        }
        function launch(id) {
            const row = field("litellm-"+id)
            verify(row.visible)
            row.options[0].clicked()
            const popup = field("saveBudget").parent.parent
            tryVerify(()=>popup.visible)
            return popup
        }
        function test_0_unavailableUsername() {
            username = ""
            launch("")
            const submit = field("saveBudget")
            verify(!submit.enabled)
            field("budgetIdentity").currentIndex = 1
            field("budgetId").text = "manual-ID"
            verify(submit.enabled)
            submit.parent.children.find(b=>b.text==="Cancel").clicked()
            compare(panel.draftBudget,null)
            username = "test-user"
        }
        function test_1_savedProvider() {
            verify(!field("litellm-openai").visible)
            verify(!field("litellm-groq").visible)
            verify(!field("litellm-custom-two").visible)
            const popup = launch(direct.id)
            const submit = field("saveBudget")
            verify(popup.children.some(child=>child.text?.includes(username)))
            verify(submit.enabled)
            submit.clicked()
            compare(config.customProviders[0], Object.assign({},direct,{litellm:{identity:"username"}}))
            compare(config.customProviders[1],shared)
            launch(direct.id)
            field("budgetAccount").currentIndex = 1
            verify(!submit.enabled)
            field("budgetOrg").text = "  Lab  "
            verify(submit.enabled)
            field("budgetIdentity").currentIndex = 1
            verify(!submit.enabled)
            field("budgetId").text = "a".repeat(257)
            verify(!submit.enabled)
            field("budgetId").text = "employee-1"
            verify(submit.enabled)
            tryVerify(()=>popup.height < 540)
            submit.clicked()
            compare(config.customProviders[0].litellm, {identity:"custom",id:"employee-1",organization:"Lab"})
            launch(direct.id)
            compare(field("budgetOrg").text,"Lab")
            compare(field("budgetId").text,"employee-1")
            field("budgetId").text = "other"
            submit.parent.children.find(b=>b.text==="Cancel").clicked()
            compare(config.customProviders[0].litellm.id,"employee-1")
            launch(direct.id)
            submit.parent.children.find(b=>b.text==="Disable").clicked()
            compare(config.customProviders,[direct,shared])
        }
        function test_2_newProvider() {
            launch("")
            field("saveBudget").clicked()
            compare(panel.draftBudget,{identity:"username"})
            verify(panel.dirty)
            const card = field("Add OpenAI-compatible provider").children[0]
            const inputs = card.children.filter(child=>child instanceof Field)
            inputs[0].text = "New"
            inputs[1].text = "https://new.example/v1/"
            inputs[2].text = "speech"
            card.children.find(child=>child.text==="Add provider").clicked()
            compare(added.litellm, {identity:"username"})
            compare(added.base, "https://new.example/v1")
            compare(panel.draftBudget,null)
            verify(!panel.dirty)
        }
    }
}
