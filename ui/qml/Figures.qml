// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick
import Strata
import "figures.js" as F

// What the machines are doing, as `lsw ui live` says every few seconds (Lsw.liveInterval): each
// machine's state and graphs, and this computer's memory and processor. One for every page.
QtObject {
    id: figures

    property var state: null
    readonly property var host: state ? state.host : null

    // The colours of what is measured, the same on every page.
    readonly property color processor: "#34C759"
    readonly property color memory: "#3B82F6"
    readonly property color disk: "#F5A524"
    readonly property color network: "#A855F7"
    readonly property color linux: "#8E8E93"

    // The machine as `lsw ui live` last saw it, or null.
    function of(name) {
        return state && state.live.machines[name] ? state.live.machines[name] : null
    }
    function series(name) {
        return state && state.machines[name] ? state.machines[name] : { cpu: [], memory: [], disk: [], network: [], now: null }
    }
    // A state's colour: running, busy (setting up, starting), bad, or off.
    function stateColor(style) {
        return style === "running" ? processor : style === "busy" ? disk : style === "bad" ? Theme.destructive : linux
    }
    function rate(bytes) {
        return qsTr("%1/s").arg(Region.formatSize(Math.round(bytes || 0)))
    }
    // "2 h 14 min", "47 min", "less than a minute"
    function duration(seconds) {
        const minutes = Math.floor(seconds / 60), hours = Math.floor(minutes / 60)
        if (hours > 0)
            return qsTr("%1 h %2 min").arg(hours).arg(minutes % 60)
        return minutes > 0 ? qsTr("%1 min").arg(minutes) : qsTr("less than a minute")
    }

    property Connections watch: Connections {
        target: Lsw
        function onLiveChanged() { figures.state = F.advance(figures.state, Lsw.live) }
    }
}
