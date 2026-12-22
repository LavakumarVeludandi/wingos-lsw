// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtTest
import Strata
import "../qml"

// AppTile: pointed at, its pin button; the dot while open; the arrow keys go to the next tile.
Item {
    width: 600; height: 300
    Row {
        AppTile { id: one; width: 150; app: ({ name: "Calculator" }); rowLength: 2 }
        AppTile { id: two; width: 150; app: ({ name: "Word" }); open: true; movable: true
                  property int movedBy: 0; onMoved: steps => movedBy = steps }
    }
    TestCase {
        name: "AppTile"
        when: windowShown
        function test_pinButtonWhenPointedAt() {
            const pin = findChild(one, "pinButton")
            verify(!pin.visible)
            mouseMove(one, 75, 40)
            tryVerify(() => pin.visible, 1000)
            mouseMove(two, 75, 40)
            tryVerify(() => !pin.visible, 1000)
        }
        function test_dotWhileOpen() {
            compare(String(findChild(one, "openDot").background), "#00000000")
            verify(String(findChild(two, "openDot").background) !== "#00000000")
        }
        function test_arrowsAndShiftArrows() {
            one.forceActiveFocus()
            keyClick(Qt.Key_Right)
            verify(two.activeFocus)
            keyClick(Qt.Key_Left, Qt.ShiftModifier)
            compare(two.movedBy, -1)
            verify(two.activeFocus, "moving keeps the focus on it")
        }
    }
}
