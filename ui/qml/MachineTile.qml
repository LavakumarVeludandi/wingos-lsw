// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// A machine in the sidebar: a server in its state's colour, its name, what it is doing, and its
// processor over the last minutes. The open one is outlined in the accent.
Container {
    id: tile

    property string title
    property string icon: "server"
    property string detail
    property color tint: Theme.textSecondary
    property alias values: graph.values
    property bool chosen: false

    signal clicked()

    horizontalAlignment: Alignment.Fill
    bottomMargin: Units.du(2)
    background: chosen ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.16) : press.pressed ? Theme.controlFill : Theme.cardFill
    borderColor: chosen ? Theme.accent : "transparent"
    borderWidth: chosen ? Math.max(1, Units.du(0.4)) : 0
    cornerRadius: Units.du(4)
    topPadding: Units.du(2); bottomPadding: Units.du(2); leftPadding: Units.du(2.5); rightPadding: Units.du(2.5)

    QQ.Accessible.role: QQ.Accessible.Button
    QQ.Accessible.name: title + ", " + detail
    QQ.Accessible.onPressAction: tile.clicked()
    QQ.Accessible.focusable: true
    activeFocusOnTab: true
    QQ.Keys.onReturnPressed: tile.clicked()
    QQ.Keys.onSpacePressed: tile.clicked()

    Container {
        horizontalAlignment: Alignment.Fill
        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
        IconSquircle { iconName: tile.icon; color: tile.tint; size: Units.du(9); verticalAlignment: Alignment.Center }
        Container {
            spaceQuota: 1
            leftMargin: Units.du(2)
            verticalAlignment: Alignment.Center
            Label { text: tile.title; elide: true; horizontalAlignment: Alignment.Fill }
            Label { text: tile.detail; textStyle: TextStyle.Small; color: Theme.textSecondary; elide: true; horizontalAlignment: Alignment.Fill }
        }
    }
    UsageGraph {
        id: graph
        visible: values.some(v => v > 0) // (a paused or stopped machine: no flat line)
        color: tile.tint
        lineWidth: Units.du(0.5)
        preferredHeight: Units.du(7)
        topMargin: Units.du(1.5)
    }
    QQ.TapHandler { id: press; onTapped: tile.clicked() }
}
