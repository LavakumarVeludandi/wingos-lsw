// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// An app in a grid: its own icon and name, and a note under it (its machine); a tap opens it.
// `pinned`: a pin on its icon (it is in the desktop's app grid).
Container {
    id: tile

    property var app: ({}) // { id, name, icon }
    property string note
    property bool pinned: false

    signal clicked()

    horizontalAlignment: Alignment.Fill
    topPadding: Units.du(1.5); bottomPadding: Units.du(1.5); leftPadding: Units.du(1); rightPadding: Units.du(1) // (names never touch their neighbours')

    QQ.Accessible.role: QQ.Accessible.Button
    QQ.Accessible.name: note !== "" ? (app.name || "") + ", " + note : app.name || ""
    QQ.Accessible.onPressAction: tile.clicked()
    QQ.Accessible.focusable: true
    activeFocusOnTab: true
    QQ.Keys.onReturnPressed: tile.clicked()
    QQ.Keys.onSpacePressed: tile.clicked()

    Container {
        horizontalAlignment: Alignment.Center
        preferredWidth: Units.du(11); preferredHeight: Units.du(11)
        AppIcon {
            anchors.fill: parent
            app: ({ iconFile: tile.app.icon || "", icon: "layout-grid" })
            size: Units.du(11)
            pressed: press.pressed
            QQ.Rectangle { // (in the icon: the tile's Container would stack it under)
                objectName: "pinMark"
                visible: tile.pinned
                width: Units.du(4.5); height: width; radius: width / 2
                x: parent.width - width * 0.7; y: -height * 0.3
                color: Theme.cardFill
                Icon { anchors.centerIn: parent; name: "pin"; size: Units.du(3); width: size; height: size; color: Theme.accent }
            }
        }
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
        topMargin: Units.du(1)
    }
    Label {
        visible: tile.note !== ""
        text: tile.note
        textStyle: TextStyle.Small
        color: Theme.textSecondary
        elide: true
        centered: true
        horizontalAlignment: Alignment.Fill
        preferredWidth: 0
    }
    QQ.TapHandler { id: press; onTapped: tile.clicked() }
}
