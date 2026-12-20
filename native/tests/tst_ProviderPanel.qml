import QtQuick
import QtTest
import "../window"

TestCase {
    id: fixture
    name: "ProviderPanel"
    property var models: [{provider:"groq", id:"whisper-large-v3-turbo"}]
    property var tested: null
    property var config: ({
        provider: "openai", model: "gpt-transcribe", openaiSource: "mods", groqSource: "mods",
        cleanup: false, cleanupProvider: "groq", cleanupModel: "unused"
    })
    function call(method, args, done) {
        if (method === "provider.test") {
            tested = args
            done("Hello")
            return
        }
        compare(method, "mods.status")
        done({
            defaults: {transcribe: {provider: "groq", model: "whisper-large-v3-turbo"}},
            providers: {
                openai: {granted: true, configured: true, models: {transcribe: ["gpt-transcribe"]}},
                groq: {granted: true, configured: true, models: {transcribe: ["whisper-large-v3-turbo", "whisper-large-v3"]}}
            }
        })
    }
    ProviderPanel { id: panel; host: fixture; width: 680 }
    VoiceSetup { id: voice; host: fixture; width: 680 }
    RewriteChoices { id: rewrite; provider:"groq"; useNative:true; width:680 }
    function test_imageModelOptions() {
        Theme.sources = {}
        verify(rewrite.ids.includes("qwen/qwen3.8-27b"))
        verify(rewrite.ids.includes("meta-models/muse-spark-open"))
        Theme.sources = config
        const available = ["openai/gpt-oss-20b"]
        Theme.discover({providers:{groq:{configured:true,granted:true,models:{text:available}}}})
        compare(rewrite.ids, available)
        Theme.sources = {}
        Theme.discover({providers:{}})
    }
    function test_missingGrant() {
        Theme.sources = config
        Theme.discover({providers:{}})
        const find = (item, match) => match(item) ? item : item.children.map(child=>find(child,match)).find(Boolean)
        const provider = find(voice, item=>item.label==="Provider").options[0]
        const model = find(voice, item=>item.label==="Model").options[0]
        compare(provider.contentItem.text, "OpenAI")
        compare(model.contentItem.text, "gpt-transcribe")
        verify(!provider.enabled && !model.enabled)
        const hint = find(voice, item=>item instanceof AccessHint)
        verify(hint.missing)
        Theme.discover({providers:{openai:{configured:true,granted:true,models:{transcribe:["gpt-transcribe"]}}}})
        verify(provider.enabled)
        compare(provider.currentIndex, 0)
        Theme.sources = {}
        Theme.discover({providers:{}})
    }
    function findCard(item, provider) {
        if (item instanceof KeySetup && item.provider === provider) return item
        for (const child of item.children) {
            const match = findCard(child, provider)
            if (match) return match
        }
        return null
    }
    function test_providerScope() {
        const groq = findCard(panel, "groq")
        const openai = findCard(panel, "openai")
        groq.checkGrant()
        verify(groq.modsHelp.includes("Access granted"))
        compare(groq.suggestion.model, "whisper-large-v3-turbo")
        compare(openai.suggestion, null)
        verify(openai.modsHelp.includes("Access granted"))
        const sample = groq.parent.children.find(item=>item.label==="Test transcription")
        sample.test()
        compare(tested, {provider:"groq", model:"whisper-large-v3-turbo", source:"mods"})
        verify(sample.result.includes("Hello"))
        compare(config.provider, "openai")
        config = Object.assign({}, config, {cleanup: true})
        verify(findCard(panel, "groq").modsHelp.includes("cleanup model"))
        panel.access = {providers: {openai: {granted: true, configured: true, models: {transcribe: ["other"]}}}}
        verify(findCard(panel, "openai").modsHelp.includes("not available"))
        compare(findCard(panel, "groq").suggestion, null)
    }
}
