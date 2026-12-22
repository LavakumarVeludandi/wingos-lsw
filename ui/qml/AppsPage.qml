// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// The apps, what the app is for: the windows open now, the apps used last, then every app A–Z, of
// every machine or of one. Opening an app starts or wakes its machine. Right-click (long-press) an app
// to put it in the app grid or to see its machine.
Page {
    id: page

    property string query: ""
    property int machineIndex: 0 // 0: every machine; then Lsw.machines[i − 1]
    readonly property bool several: Lsw.machines.length > 1
    readonly property var found: query === "" ? [] : Lsw.find(query, 30)
    readonly property var open: {
        const out = []
        for (const m of Lsw.machines) {
            const live = Figures.of(m.name)
            for (const app of (live ? live.open : []))
                out.push(Object.assign({ machine: m.name }, app))
        }
        return out
    }
    readonly property var allApps: {
        const only = machineIndex > 0 && machineIndex <= Lsw.machines.length ? Lsw.machines[machineIndex - 1].name : ""
        return Lsw.apps.filter(a => only === "" || a.machine === only)
                       .sort((a, b) => a.name.localeCompare(b.name))
    }
    readonly property int columns: Math.max(3, Math.floor((width - Units.du(8)) / Units.du(24)))

    signal showMachine(string name)

    function machineLabel(name) {
        const m = Lsw.machines.find(m => m.name === name)
        return m ? m.label : name
    }
    function pin(app, on) {
        Lsw.call(["shortcut", on ? "add" : "remove", app.id, "-m", app.machine], () => Lsw.reload())
    }

    objectName: "appsPage"
    titleBar: TitleBar {
        title: qsTr("Apps")
        subtitle: page.several ? qsTr("%1 apps on %2 machines").arg(Lsw.apps.length).arg(Lsw.machines.length)
                               : qsTr("%1 apps").arg(Lsw.apps.length)
    }
    largeTitle: true
    actions: [
        SearchActionItem {
            objectName: "search"
            title: qsTr("Search")
            hintText: page.several ? qsTr("Search apps on every machine") : qsTr("Search apps")
            closeOnSubmit: false
            onTextChanged: page.query = text.trim()
            onSubmitted: if (page.found.length > 0) Lsw.openApp(page.found[0].machine, page.found[0].id)
            onClosed: page.query = ""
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

    QQ.Component {
        id: tile
        AppTile {
            required property var modelData
            app: modelData
            note: page.several && page.machineIndex === 0 ? page.machineLabel(modelData.machine) : ""
            onClicked: Lsw.openApp(modelData.machine, modelData.id)
            contextActions: [ActionSet {
                title: modelData.name
                ActionItem {
                    title: modelData.pinned ? qsTr("Take out of the app grid") : qsTr("Put in the app grid")
                    icon: "layout-grid"
                    onTriggered: page.pin(modelData, !modelData.pinned)
                }
                ActionItem {
                    title: qsTr("Show its machine")
                    icon: "server"
                    onTriggered: page.showMachine(modelData.machine)
                }
            }]
        }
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

            // While searching: the apps found, and nothing else.
            GroupedSection {
                objectName: "found"
                visible: page.query !== "" && page.found.length > 0
                title: qsTr("Apps")
                QQ.Repeater {
                    model: page.found
                    ListRow {
                        required property var modelData
                        imageSource: modelData.icon !== "" ? "file://" + modelData.icon : ""
                        iconName: modelData.icon !== "" ? "" : "layout-grid"
                        title: modelData.name
                        subtitle: page.several ? page.machineLabel(modelData.machine) : ""
                        onClicked: Lsw.openApp(modelData.machine, modelData.id)
                    }
                }
            }
            Label {
                objectName: "nothingFound"
                visible: page.query !== "" && page.found.length === 0
                text: qsTr("No app by that name.")
                color: Theme.textSecondary
                horizontalAlignment: Alignment.Center
                topMargin: Units.du(6)
            }

            // The windows open now: a tap brings one forward.
            GroupedSection {
                objectName: "openNow"
                visible: page.query === "" && page.open.length > 0
                title: qsTr("Open now")
                QQ.Repeater {
                    model: page.open
                    ListRow {
                        required property var modelData
                        imageSource: modelData.icon !== "" ? "file://" + modelData.icon : ""
                        iconName: modelData.icon !== "" ? "" : "layout-grid"
                        title: modelData.name
                        subtitle: page.several ? page.machineLabel(modelData.machine) : ""
                        value: qsTr("Show")
                        onClicked: Lsw.openApp(modelData.machine, modelData.id)
                    }
                }
            }

            GroupedSection {
                objectName: "recent"
                visible: page.query === "" && Lsw.recent.length > 0
                title: qsTr("Recent")
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(1); rightPadding: Units.du(1); topPadding: Units.du(1)
                    layout: GridLayout { columnCount: page.columns }
                    QQ.Repeater { model: Lsw.recent.slice(0, page.columns); delegate: tile }
                }
            }

            // Every app, A–Z; with several machines, of every one or of one.
            Header {
                visible: page.query === ""
                title: qsTr("All apps")
                topMargin: Units.du(2)
            }
            SegmentedControl {
                objectName: "machineFilter"
                visible: page.query === "" && page.several
                options: [qsTr("All")].concat(Lsw.machines.map(m => m.label))
                selectedIndex: page.machineIndex
                onSelectedIndexChanged: page.machineIndex = selectedIndex
                bottomMargin: Units.du(2)
                // A desktop's is as wide as its names need, at the start; a phone's fills the width.
                horizontalAlignment: page.desktopForm ? Alignment.Left : Alignment.Fill
                preferredWidth: page.desktopForm ? Units.du(32) * options.length : undefined
            }
            Container {
                objectName: "allApps"
                visible: page.query === ""
                horizontalAlignment: Alignment.Fill
                background: Theme.cardFill
                cornerRadius: Units.du(4)
                topPadding: Units.du(1); bottomPadding: Units.du(1); leftPadding: Units.du(1); rightPadding: Units.du(1)
                layout: GridLayout { columnCount: page.columns }
                QQ.Repeater { model: page.allApps; delegate: tile }
            }
        }
    }
}
