// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// The sidebar (a phone's first page): Apps, with how many windows are open, then the machines, each
// with its state and a live processor line, then what Windows takes of this computer beside Linux.
Page {
    id: page

    property string chosen: "" // what is open beside it, in a wide window: "apps", a machine, or nothing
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

    objectName: "machinesPage"
    titleBar: TitleBar { title: qsTr("Machines") }
    largeTitle: true
    actions: [
        ActionItem {
            objectName: "addWindows"
            title: qsTr("Add Windows")
            icon: "plus"
            onTriggered: Lsw.addWindows()
        }
    ]

    EmptyState {
        objectName: "noWindows"
        visible: Lsw.loaded && Lsw.machines.length === 0
        spaceQuota: 1
        iconName: Lsw.problem !== "" ? "triangle-alert" : "server"
        title: Lsw.problem !== "" ? qsTr("Can't read your machines") : qsTr("No Windows yet")
        text: Lsw.problem !== "" ? Lsw.problem
                                 : qsTr("Set up Windows on this computer, or connect to one you have: a container, a virtual machine, WinApps' or another PC.")
        buttonText: Lsw.problem !== "" ? "" : qsTr("Set up Windows")
        onButtonClicked: Lsw.addWindows()
    }

    ScrollView {
        visible: Lsw.machines.length > 0
        horizontalAlignment: Alignment.Fill
        spaceQuota: 1

        Container {
            horizontalAlignment: Alignment.Fill
            leftPadding: Units.du(3)
            rightPadding: Units.du(3)
            bottomPadding: Units.du(20)

            MachineTile {
                objectName: "apps"
                icon: "layout-grid"
                tint: Figures.memory
                title: qsTr("Apps")
                detail: page.openCount > 0 ? qsTr("%1 open").arg(page.openCount) : qsTr("%1 apps").arg(Lsw.apps.length)
                chosen: page.chosen === "apps"
                onClicked: page.openApps()
            }
            Header { title: qsTr("Machines"); topMargin: Units.du(2) }
            QQ.Repeater {
                model: Lsw.machines
                MachineTile {
                    required property var modelData
                    readonly property var live: Figures.of(modelData.name)
                    objectName: "machine-" + modelData.name
                    title: modelData.label
                    detail: live ? (modelData.kind === "Another PC" ? modelData.kind + " · " + live.text : live.text) : qsTr("Checking…")
                    tint: Figures.stateColor(live ? live.style : "off")
                    values: Figures.series(modelData.name).cpu
                    chosen: page.chosen === modelData.name
                    onClicked: page.openMachine(modelData.name)
                }
            }

            // What Windows takes of this computer, beside Linux.
            Header {
                visible: Figures.host !== null
                title: qsTr("This computer")
                topMargin: Units.du(2)
            }
            Container {
                id: computer
                objectName: "thisComputer"
                readonly property var host: Figures.host
                visible: host !== null
                horizontalAlignment: Alignment.Fill
                background: Theme.cardFill
                cornerRadius: Units.du(4)
                topPadding: Units.du(2.5); bottomPadding: Units.du(2.5); leftPadding: Units.du(3); rightPadding: Units.du(3)

                Label { text: qsTr("Memory"); textStyle: TextStyle.Small; color: Theme.textSecondary }
                UsageBar {
                    topMargin: Units.du(1)
                    total: computer.host ? computer.host.memTotal : 0
                    parts: computer.host ? [{ name: qsTr("Windows"), bytes: computer.host.memWindows, color: Figures.processor },
                                          { name: qsTr("Linux"), bytes: computer.host.memLinux, color: Figures.linux }] : []
                }
                Label {
                    topMargin: Units.du(1)
                    textStyle: TextStyle.Small
                    multiline: true
                    horizontalAlignment: Alignment.Fill
                    text: computer.host ? qsTr("Windows %1 · Linux %2 · %3 free").arg(Region.formatSize(computer.host.memWindows))
                                        .arg(Region.formatSize(computer.host.memLinux)).arg(Region.formatSize(computer.host.memFree)) : ""
                }
                Label { text: qsTr("Processor"); textStyle: TextStyle.Small; color: Theme.textSecondary; topMargin: Units.du(2.5) }
                UsageBar {
                    topMargin: Units.du(1)
                    total: 100
                    parts: computer.host ? [{ name: qsTr("Windows"), bytes: computer.host.cpuWindows, color: Figures.processor },
                                          { name: qsTr("Linux"), bytes: computer.host.cpuLinux, color: Figures.linux }] : []
                    QQ.Accessible.name: computer.host ? qsTr("Processor: Windows %1 %, Linux %2 %").arg(Math.round(computer.host.cpuWindows)).arg(Math.round(computer.host.cpuLinux)) : ""
                }
                Label {
                    topMargin: Units.du(1)
                    textStyle: TextStyle.Small
                    multiline: true
                    horizontalAlignment: Alignment.Fill
                    text: computer.host ? qsTr("Windows %1 % · Linux %2 % of %3 cores").arg(Math.round(computer.host.cpuWindows))
                                        .arg(Math.round(computer.host.cpuLinux)).arg(computer.host.cores) : ""
                }
            }
        }
    }
}
