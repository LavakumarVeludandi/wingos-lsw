// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// An app in a grid: its own icon and name; a tap opens it. Under the icon a dot while it is open; round
// it a spinner while its machine starts for it (`note` then says so). Pointed at, a pin button on its
// corner pins it to the top or unpins it. The arrow keys go from tile to tile (`rowLength` a row);
// Shift with an arrow moves a pinned tile (`moved(steps)`).
Container {
    id: tile

    property var app: ({}) // { name, icon }
    property string note
    property bool pinned: false   // pinned to the top of the Apps page
    property bool open: false
    property bool starting: false
    property bool movable: false  // in the Pinned row: Shift+arrows move it
    property int rowLength: 1

    signal clicked()
    signal pinToggled()
    signal moved(int steps)

    horizontalAlignment: Alignment.Fill
    topPadding: Units.du(1.5); bottomPadding: Units.du(1.5); leftPadding: Units.du(1); rightPadding: Units.du(1) // (names never touch their neighbours')

    QQ.Accessible.role: QQ.Accessible.Button
    QQ.Accessible.name: [app.name || "", open ? qsTr("open") : "", note].filter(t => t !== "").join(", ")
    QQ.Accessible.onPressAction: tile.clicked()
    QQ.Accessible.focusable: true
    activeFocusOnTab: true
    QQ.Keys.onReturnPressed: tile.clicked()
    QQ.Keys.onSpacePressed: tile.clicked()
    QQ.Keys.onPressed: event => {
        const across = event.key === Qt.Key_Left ? -1 : event.key === Qt.Key_Right ? 1 : 0
        const down = event.key === Qt.Key_Up ? -1 : event.key === Qt.Key_Down ? 1 : 0
        if (across === 0 && down === 0)
            return
        event.accepted = true
        if (event.modifiers & Qt.ShiftModifier) {
            if (tile.movable && across !== 0)
                tile.moved(across)
            return
        }
        let next = tile
        for (let i = 0; i < (down !== 0 ? tile.rowLength : 1); i++)
            next = next.nextItemInFocusChain(across > 0 || down > 0) || next
        next.forceActiveFocus(Qt.TabFocusReason)
    }

    Container {
        horizontalAlignment: Alignment.Center
        preferredWidth: Units.du(11); preferredHeight: Units.du(11)
        AppIcon {
            anchors.fill: parent
            app: ({ iconFile: tile.app.icon || "", icon: "layout-grid" })
            size: Units.du(11)
            pressed: press.pressed
            opacity: tile.starting ? 0.5 : 1
            ActivityIndicator { // (in the icon: the tile's Container would stack it under)
                objectName: "startingSpinner"
                anchors.centerIn: parent
                width: parent.width * 0.6; height: width
                running: tile.starting
                visible: tile.starting
            }
            QQ.Rectangle {
                objectName: "pinButton"
                visible: hover.hovered && !tile.starting
                width: Units.du(6); height: width; radius: width / 2
                x: parent.width - width * 0.6; y: -height * 0.35
                color: Theme.cardFill
                border.color: Theme.divider
                Icon { anchors.centerIn: parent; name: "pin"; size: Units.du(3.5); width: size; height: size
                       color: tile.pinned ? Theme.accent : Theme.textSecondary }
                QQ.TapHandler { onTapped: tile.pinToggled() }
                QQ.Accessible.role: QQ.Accessible.Button
                QQ.Accessible.name: tile.pinned ? qsTr("Unpin %1").arg(tile.app.name || "") : qsTr("Pin %1 to the top").arg(tile.app.name || "")
            }
        }
    }
    Container {
        objectName: "openDot"
        horizontalAlignment: Alignment.Center
        topMargin: Units.du(0.75)
        preferredWidth: Units.du(1.25); preferredHeight: Units.du(1.25)
        background: tile.open ? Theme.accent : "transparent"
        cornerRadius: Units.du(0.625)
    }
    Label {
        text: tile.app.name || ""
        textStyle: TextStyle.Small
        multiline: true
        maxLines: 2 // ("Microsoft PowerPoint" whole; longer ones end in …)
        elide: true
        centered: true
        horizontalAlignment: Alignment.Fill
        preferredWidth: 0 // the name takes the tile's width, never widens it
        topMargin: Units.du(0.5)
    }
    Label {
        visible: tile.note !== ""
        text: tile.note
        textStyle: TextStyle.Small
        color: tile.starting ? Theme.accentText : Theme.textSecondary
        elide: true
        centered: true
        horizontalAlignment: Alignment.Fill
        preferredWidth: 0
    }
    QQ.HoverHandler { id: hover }
    QQ.TapHandler { id: press; onTapped: tile.clicked() }
}
