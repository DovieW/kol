import QtTest
import "../window/LibraryPage.mjs" as Library

TestCase {
    name: "DictationDelete"
    function test_duration() {
        for (const status of ["completed", "failed", "interrupted"]) {
            verify(!Library.confirmDictationDelete({status, bytes: 30 * 32000 - 2}))
            verify(Library.confirmDictationDelete({status, bytes: 30 * 32000}))
            verify(Library.confirmDictationDelete({status, bytes: 31 * 32000}))
        }
        verify(Library.confirmDictationDelete({bytes: 0, importedSeconds: 45}))
    }
}
