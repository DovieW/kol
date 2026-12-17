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
