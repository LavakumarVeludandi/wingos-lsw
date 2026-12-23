// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata
import "apps.js" as A

// The sidebar (a phone's first page): Apps first; then the machines, each with what it is doing (a bar
// while it gets ready, red when it can't, a small graph of its processor while it runs; right-click
// for Start, Pause, Shut down and its Settings); then this computer's memory and processor as two
// small graphs. Its bar: Add Windows, and the app's Settings (the gear, from the app's Menu).
Page {
    id: page

    // What is open beside it, in a wide window: "apps", a machine's name, "setup"; or nothing.
    property string chosen: ""
    readonly property int openCount: {
        let n = 0
        for (const m of Lsw.machines) {
            const live = Figures.of(m.name)
            n += live ? live.open.length : 0
        }
        return n
    }

    signal openMachine(string name)
    signal openApps()
    signal openPage(string which)
    signal machineAction(string name, string what) // "start", "pause", "stop", "settings"

    objectName: "machinesPage"
    titleBar: TitleBar { title: "WingOS-LSW" }
    largeTitle: true
    actions: [
        ActionItem {
            objectName: "addMachine"
            title: qsTr("Add Windows")
            icon: "plus"
            onTriggered: page.openPage("setup")
        }
    ]

    ScrollView {
        horizontalAlignment: Alignment.Fill
        spaceQuota: 1

        Container {
            horizontalAlignment: Alignment.Fill
            leftPadding: Units.du(3); rightPadding: Units.du(3); topPadding: Units.du(2); bottomPadding: Units.du(10)

            SidebarItem {
                objectName: "apps"
                iconName: "layout-grid"
                iconColor: Figures.memory
                title: qsTr("Apps")
                subtitle: page.openCount > 0 ? qsTr("%1 open").arg(page.openCount) : qsTr("%1 apps").arg(A.group(Lsw.apps, Lsw.machines).length)
                selected: page.chosen === "apps"
                onClicked: page.openApps()
            }

            Header { title: qsTr("Machines"); leftPadding: Units.du(3) }
            Label {
                objectName: "noWindows"
                visible: Lsw.loaded && Lsw.machines.length === 0
                text: Lsw.problem !== "" ? Lsw.problem : qsTr("No Windows yet.")
                textStyle: TextStyle.Small
                color: Theme.textSecondary
                multiline: true
                horizontalAlignment: Alignment.Fill
                leftMargin: Units.du(3); bottomMargin: Units.du(1)
            }
            QQ.Repeater {
                model: Lsw.machines
                SidebarItem {
                    id: row
                    required property var modelData
                    readonly property var live: Figures.of(modelData.name)
                    readonly property string runtime: live ? live.runtime : "unknown"
                    objectName: "machine-" + modelData.name
                    iconName: modelData.kind === "Another PC" ? "network" : "server"
                    iconColor: Figures.stateColor(live ? live.style : "off")
                    title: modelData.label
                    subtitle: live ? live.text : qsTr("Checking…")
                    value: live && live.open.length > 0 ? String(live.open.length) : ""
                    busy: live !== null && live.style === "busy"
                    alert: live !== null && live.style === "bad"
                    values: row.runtime === "running" ? Figures.series(modelData.name).cpu : [] // (only while it runs: always the same)
                    graphColor: Figures.processor
                    selected: page.chosen === modelData.name
                    onClicked: page.openMachine(modelData.name)
                    contextActions: [ActionSet {
                        title: row.modelData.label
                        ActionItem {
                            title: row.runtime === "running" ? qsTr("Pause") : row.runtime === "paused" ? qsTr("Resume") : qsTr("Start")
                            icon: row.runtime === "running" ? "pause" : "play"
                            enabled: row.modelData.local !== false
                            onTriggered: page.machineAction(row.modelData.name, row.runtime === "running" ? "pause" : "start")
                        }
                        ActionItem {
                            title: qsTr("Shut down")
                            icon: "power"
                            enabled: row.modelData.local !== false && (row.runtime === "running" || row.runtime === "paused")
                            onTriggered: page.machineAction(row.modelData.name, "stop")
                        }
                        ActionItem {
                            title: qsTr("Settings")
                            icon: "settings"
                            onTriggered: page.machineAction(row.modelData.name, "settings")
                        }
                    }]
                }
            }
        }
    }

    // This computer: memory and processor in use, under the list, over the bar.
    Container {
        objectName: "thisComputer"
        visible: Figures.host !== null
        horizontalAlignment: Alignment.Fill
        leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(3)
        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
        GraphTile {
            objectName: "memoryTile"
            compact: true
            spaceQuota: 1; preferredWidth: 0
            rightMargin: Units.du(1)
            title: qsTr("Memory")
            value: Figures.host ? qsTr("%1 %").arg(Math.round((Figures.host.memTotal - Figures.host.memFree) / Figures.host.memTotal * 100)) : ""
            detail: !Figures.host ? "" : Figures.host.memWindows > 0 ? qsTr("Windows %1").arg(Region.formatSize(Figures.host.memWindows)) : qsTr("None for Windows")
            values: Figures.host ? Figures.host.memory : []
            maximum: 100
            color: Figures.memory
        }
        GraphTile {
            objectName: "processorTile"
            compact: true
            spaceQuota: 1; preferredWidth: 0
            leftMargin: Units.du(1)
            title: qsTr("Processor")
            value: Figures.host ? qsTr("%1 %").arg(Math.round(Figures.host.cpuWindows + Figures.host.cpuLinux)) : ""
            detail: Figures.host ? qsTr("Windows %1 %").arg(Math.round(Figures.host.cpuWindows)) : ""
            values: Figures.host ? Figures.host.cpu : []
            maximum: 100
            color: Figures.processor
        }
    }
}
