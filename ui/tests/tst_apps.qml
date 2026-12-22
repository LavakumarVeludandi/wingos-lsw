// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtTest
import "../qml/apps.js" as A

// apps.js: the Apps page's tiles from `lsw ui home`'s apps.
TestCase {
    name: "Apps"

    readonly property var machines: [{ name: "a", default: false }, { name: "b", default: true }]
    readonly property var apps: [
        { machine: "a", id: "calc", name: "Calculator", tool: false },
        { machine: "b", id: "calc2", name: "calculator", tool: false },
        { machine: "a", id: "word", name: "Word", tool: false },
        { machine: "a", id: "reg", name: "Registry Editor", tool: true },
        { machine: "b", id: "edge", name: "Edge", tool: false }]

    function test_oneTilePerAppTheDefaultMachineFirst() {
        const g = A.group(apps, machines)
        compare(g.map(x => x.name), ["Calculator", "Edge", "Registry Editor", "Word"])
        compare(g[0].entries.map(e => e.machine), ["b", "a"], "opens on the default machine")
        compare(g[0].machine, "b")
        compare(g[0].id, "calc2")
        verify(g[2].tool)
    }
    function test_lettersForTheList() {
        const g = A.group(apps, machines).filter(x => !x.tool)
        compare(A.letters(g).map(s => s.letter), ["C", "E", "W"])
        compare(A.letters([{ name: "7-Zip" }, { name: "Éditeur" }]).map(s => s.letter), ["#", "E"])
    }
    function test_pinnedInTheirOrder() {
        const g = A.group(apps, machines)
        compare(A.pinned(["word", "Gone", "Calculator"], g).map(x => x.name), ["Word", "Calculator"], "names gone from every machine are skipped")
    }
    function test_moving() {
        compare(A.moved(["a", "b", "c", "d"], 0, 2), ["b", "c", "a", "d"])
        compare(A.moved(["a", "b", "c"], 2, 0), ["c", "a", "b"])
        compare(A.moved(["a", "b"], 1, 5), ["a", "b"], "nowhere to go: as it was")
    }
    function test_openAndStarting() {
        const g = A.group(apps, machines)
        verify(A.isOpen(g[0], { "a/calc": true }), "open on either machine")
        verify(!A.isOpen(g[1], { "a/calc": true }))
    }
}
