// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata
import "apps.js" as A

// The apps, what the app is for: the ones you pinned (in your order: drag them, or Shift+arrows), the
// ones used last, then every app A–Z, once each: an app on several machines is one tile, opening on
// the default machine; its menu (right-click, long-press) opens it on another. Windows' own tools wait
// in a folder. A dot marks what is open; a spinner what is starting. The All apps title chooses the
// machine; the bar has search (or just type) and the grid or a list.
Page {
    id: page

    property string query: ""
    property int machineIndex: 0 // 0: every machine; then Lsw.machines[i − 1]
    readonly property bool several: Lsw.machines.length > 1
    readonly property string onlyMachine: machineIndex > 0 && machineIndex <= Lsw.machines.length ? Lsw.machines[machineIndex - 1].name : ""
    readonly property var found: query === "" ? [] : A.group(Lsw.find(query, 30), Lsw.machines)
    readonly property var groups: A.group(Lsw.apps, Lsw.machines) // every app once, A–Z
    readonly property var shown: groups.filter(g => !g.tool && (onlyMachine === "" || g.entries.some(e => e.machine === onlyMachine)))
    readonly property var tools: groups.filter(g => g.tool && (onlyMachine === "" || g.entries.some(e => e.machine === onlyMachine)))
    readonly property var pinnedApps: A.pinned(Lsw.favourites, groups)
    readonly property var recentApps: {
        const seen = {}
        return Lsw.recent.map(r => groups.find(g => g.name.toLowerCase() === r.name.toLowerCase()))
                         .filter(g => g && !seen[g.name] && (seen[g.name] = true))
    }
    readonly property var openKeys: {
        const out = {}
        for (const m of Lsw.machines) {
            const live = Figures.of(m.name)
            for (const app of (live ? live.open : []))
                out[m.name + "/" + app.id] = true
        }
        return out
    }
    readonly property int columns: Math.max(3, Math.floor((width - Units.du(8)) / Units.du(24)))

    // The apps opened from here that have no window yet: { name: { machine, at } }.
    property var starting: ({})
    function opening(g) {
        const s = starting[g.name.toLowerCase()]
        return s !== undefined && !A.isOpen(g, openKeys)
    }
    function startingNote(g) {
        const s = starting[g.name.toLowerCase()]
        if (!s || A.isOpen(g, openKeys))
            return ""
        const live = Figures.of(s.machine)
        return live && live.style === "running" ? qsTr("Opening…") : qsTr("Starting %1…").arg(machineLabel(s.machine))
    }
    function openApp(g, machine) {
        const e = g.entries.find(e => e.machine === machine) || g.entries[0]
        Lsw.openApp(e.machine, e.id)
        const s = Object.assign({}, starting)
        s[g.name.toLowerCase()] = { machine: e.machine, at: Date.now() }
        starting = s
    }
    // How long to wait for its window: Windows starting takes a while, an app on one that runs a few seconds.
    function patience(machine) {
        const live = Figures.of(machine)
        return live && live.style === "running" ? 30000 : 120000
    }
    QQ.Timer { // a window that never came: no spinner for ever
        interval: 5000
        repeat: true
        running: Object.keys(page.starting).length > 0
        onTriggered: {
            const s = {}
            for (const k in page.starting)
                if (Date.now() - page.starting[k].at < page.patience(page.starting[k].machine) && !page.groups.some(g => g.name.toLowerCase() === k && A.isOpen(g, page.openKeys)))
                    s[k] = page.starting[k]
            page.starting = s
        }
    }

    function isPinned(g) { return Lsw.favourites.some(n => n.toLowerCase() === g.name.toLowerCase()) }
    function setPinned(names) { Lsw.call(["favourites", "--set"].concat(names), () => Lsw.reload()) }
    function togglePin(g) {
        setPinned(isPinned(g) ? Lsw.favourites.filter(n => n.toLowerCase() !== g.name.toLowerCase())
                              : Lsw.favourites.concat([g.name]))
    }
    function movePin(from, to) { setPinned(A.moved(pinnedApps.map(g => g.name), from, to)) }
    function inGrid(g, on) { // the desktop's app grid: the app of the machine it opens on
        Lsw.call(["shortcut", on ? "add" : "remove", g.id, "-m", g.machine], () => Lsw.reload())
    }

    signal showMachine(string name)
    signal addWindows()

    function machineLabel(name) {
        const m = Lsw.machines.find(m => m.name === name)
        return m ? m.label : name
    }
    // Which machine's apps, from a menu under the All apps title's button.
    function chooseMachine(button) {
        for (const a of machineSet.actions)
            a.destroy()
        const labels = [qsTr("All machines")].concat(Lsw.machines.map(m => m.label))
        machineSet.actions = labels.map((text, i) => machineChoice.createObject(machineSet, { title: text, index: i }))
        page.contextMenu.show(machineSet, undefined, button)
    }
    property ActionSet machineSet: ActionSet { title: qsTr("Show the apps of") }
    QQ.Component {
        id: machineChoice
        ActionItem {
            property int index
            icon: index === page.machineIndex ? "check" : index === 0 ? "layout-grid" : "server"
            onTriggered: page.machineIndex = index
        }
    }

    // (the page has the keyboard: typing on it searches)
    QQ.Component.onCompleted: forceActiveFocus()
    onVisibleChanged: if (visible) forceActiveFocus()

    objectName: "appsPage"
    minimumWidth: Units.du(150) // its bar: the title, search wide enough to read, the window's buttons
    titleBar: TitleBar {
        title: qsTr("Apps")
        subtitle: page.several ? qsTr("%1 apps on %2 machines").arg(page.groups.length).arg(Lsw.machines.length)
                               : qsTr("%1 apps").arg(page.groups.length)
    }
    largeTitle: true
    actions: [
        SearchActionItem {
            objectName: "search"
            title: qsTr("Search")
            hintText: page.several ? qsTr("Search apps on every machine") : qsTr("Search apps")
            closeOnSubmit: false
            onTextChanged: page.query = text.trim()
            onSubmitted: if (page.found.length > 0) page.openApp(page.found[0])
            onClosed: page.query = ""
        },
        ActionItem {
            id: listAction
            objectName: "asList"
            title: qsTr("As a list")
            icon: "list"
            checkable: true
            placement: ActionBarPlacement.Trailing
        }
    ]

    Popup { id: folder }
    QQ.Component {
        id: toolsPage
        Page {
            titleBar: TitleBar { title: qsTr("Windows Tools"); subtitle: qsTr("%1 tools").arg(page.tools.length) }
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    objectName: "toolsGrid"
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(4)
                    layout: GridLayout { columnCount: 5 }
                    QQ.Repeater { model: page.tools; delegate: tile }
                }
            }
        }
    }

    EmptyState {
        objectName: "noWindows"
        visible: Lsw.loaded && Lsw.machines.length === 0
        spaceQuota: 1
        iconName: Lsw.problem !== "" ? "triangle-alert" : "server"
        title: Lsw.problem !== "" ? qsTr("Can't read your machines") : qsTr("No Windows yet")
        text: Lsw.problem !== "" ? Lsw.problem
                                 : qsTr("Set up Windows on this computer, or connect to one you have: a container, a virtual machine, WinApps' or another PC.")
        buttonText: Lsw.problem !== "" ? "" : qsTr("Set up Windows")
        onButtonClicked: page.addWindows()
    }

    // An app's tile; modelData: a group of apps.js. Its menu: open it on each machine it is on, pin it,
    // put it in the desktop's app grid, show its machines.
    QQ.Component {
        id: tile
        AppTile {
            id: t
            required property var modelData
            property int pinIndex: -1 // in the Pinned row: where
            readonly property var others: modelData.entries.slice(1)
            app: modelData
            pinned: page.isPinned(modelData)
            open: A.isOpen(modelData, page.openKeys)
            starting: page.opening(modelData)
            note: page.startingNote(modelData)
            movable: pinIndex >= 0
            rowLength: page.columns
            onClicked: page.openApp(modelData)
            onPinToggled: page.togglePin(modelData)
            onMoved: steps => page.movePin(pinIndex, pinIndex + steps)
            property var openIn: []
            property var showIn: []
            QQ.Instantiator {
                model: t.modelData.entries.length > 1 ? t.others : []
                delegate: ActionItem {
                    required property var modelData
                    title: qsTr("Open in %1").arg(page.machineLabel(modelData.machine))
                    icon: "server"
                    onTriggered: page.openApp(t.modelData, modelData.machine)
                }
                onObjectAdded: (i, o) => t.openIn = t.openIn.concat([o])
                onObjectRemoved: (i, o) => t.openIn = t.openIn.filter(x => x !== o)
            }
            QQ.Instantiator {
                model: t.modelData.entries
                delegate: ActionItem {
                    required property var modelData
                    title: t.modelData.entries.length > 1 ? qsTr("Show %1").arg(page.machineLabel(modelData.machine)) : qsTr("Show its machine")
                    icon: "server"
                    onTriggered: page.showMachine(modelData.machine)
                }
                onObjectAdded: (i, o) => t.showIn = t.showIn.concat([o])
                onObjectRemoved: (i, o) => t.showIn = t.showIn.filter(x => x !== o)
            }
            ActionItem {
                id: openHere
                title: page.several && t.modelData.entries.length > 1 ? qsTr("Open in %1").arg(page.machineLabel(t.modelData.machine)) : qsTr("Open")
                icon: "play"
                onTriggered: page.openApp(t.modelData)
            }
            ActionItem {
                id: pinItem
                title: t.pinned ? qsTr("Unpin from the top") : qsTr("Pin to the top")
                icon: "pin"
                onTriggered: page.togglePin(t.modelData)
            }
            ActionItem {
                id: gridItem
                title: t.modelData.entries[0].pinned ? qsTr("Take out of the desktop's app grid") : qsTr("Put in the desktop's app grid")
                icon: "layout-grid"
                onTriggered: page.inGrid(t.modelData, !t.modelData.entries[0].pinned)
            }
            contextActions: [ActionSet {
                title: t.modelData.name
                subtitle: t.modelData.entries.length > 1 ? qsTr("On %1").arg(t.modelData.entries.map(e => page.machineLabel(e.machine)).join(", ")) : ""
                actions: [openHere].concat(t.openIn).concat([pinItem, gridItem]).concat(t.showIn)
            }]
        }
    }
    // The tools' folder: four of them small in a tile; opens them in a popup.
    QQ.Component {
        id: folderTile
        Container {
            objectName: "toolsFolder"
            horizontalAlignment: Alignment.Fill
            topPadding: Units.du(1.5); bottomPadding: Units.du(1.5); leftPadding: Units.du(1); rightPadding: Units.du(1)
            activeFocusOnTab: true
            QQ.Accessible.role: QQ.Accessible.Button
            QQ.Accessible.name: qsTr("Windows Tools, %1 tools").arg(page.tools.length)
            QQ.Accessible.onPressAction: folder.show(toolsPage)
            QQ.Keys.onReturnPressed: folder.show(toolsPage)
            QQ.Keys.onSpacePressed: folder.show(toolsPage)
            Container {
                horizontalAlignment: Alignment.Center
                preferredWidth: Units.du(11); preferredHeight: Units.du(11)
                background: Theme.controlFill
                cornerRadius: Units.du(3)
                QQ.Grid {
                    anchors.centerIn: parent
                    columns: 2
                    spacing: Units.du(1)
                    QQ.Repeater {
                        model: page.tools.slice(0, 4)
                        QQ.Image {
                            required property var modelData
                            source: modelData.icon !== "" ? "file://" + modelData.icon : ""
                            sourceSize: Qt.size(width * 2, height * 2)
                            width: Units.du(4); height: width
                        }
                    }
                }
            }
            Label {
                text: qsTr("Windows Tools")
                textStyle: TextStyle.Small
                elide: true
                centered: true
                horizontalAlignment: Alignment.Fill
                preferredWidth: 0
                topMargin: Units.du(2.5)
            }
            Label {
                text: qsTr("%1 tools").arg(page.tools.length)
                textStyle: TextStyle.Small
                color: Theme.textSecondary
                centered: true
                horizontalAlignment: Alignment.Fill
                preferredWidth: 0
            }
            QQ.TapHandler { onTapped: folder.show(toolsPage) }
        }
    }
    // A row of the list: icon, name, its machines when more than one, open, pinned.
    QQ.Component {
        id: row
        ListRow {
            required property var modelData
            imageSource: modelData.icon !== "" ? "file://" + modelData.icon : ""
            iconName: modelData.icon !== "" ? "" : "layout-grid"
            title: modelData.name
            subtitle: page.startingNote(modelData) !== "" ? page.startingNote(modelData)
                    : page.several && modelData.entries.length > 1 ? modelData.entries.map(e => page.machineLabel(e.machine)).join(" · ") : ""
            value: [A.isOpen(modelData, page.openKeys) ? qsTr("Open") : "", page.isPinned(modelData) ? qsTr("Pinned") : ""].filter(v => v !== "").join(" · ")
            onClicked: page.openApp(modelData)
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
                QQ.Repeater { model: page.found; delegate: row }
            }
            Label {
                objectName: "nothingFound"
                visible: page.query !== "" && page.found.length === 0
                text: qsTr("No app by that name.")
                color: Theme.textSecondary
                horizontalAlignment: Alignment.Center
                topMargin: Units.du(6)
            }

            // Yours, in your order: drag one onto another's place, or Shift+arrows.
            Header {
                objectName: "pinnedHeader"
                visible: page.query === "" && page.pinnedApps.length > 0
                title: qsTr("Pinned")
                Label {
                    visible: page.desktopForm
                    text: qsTr("Drag to reorder")
                    textStyle: TextStyle.Small
                    color: Theme.textSecondary
                    verticalAlignment: Alignment.Center
                }
            }
            Container {
                objectName: "pinned"
                visible: page.query === "" && page.pinnedApps.length > 0
                horizontalAlignment: Alignment.Fill
                cornerRadius: Units.du(4)
                CardFill { radius: Units.du(4) }
                topPadding: Units.du(1); bottomPadding: Units.du(1); leftPadding: Units.du(1); rightPadding: Units.du(1)
                layout: GridLayout { columnCount: page.columns }
                QQ.Repeater {
                    model: page.pinnedApps
                    DropZone {
                        id: zone
                        required property var modelData
                        required property int index
                        kinds: ["pinnedApp"]
                        horizontalAlignment: Alignment.Fill
                        preferredHeight: source.implicitHeight
                        onReceived: from => page.movePin(from, zone.index)
                        DragSource {
                            id: source
                            kind: "pinnedApp"
                            dragData: zone.index
                            accessibleName: zone.modelData.name
                            width: zone.width
                            property real tileHeight: 0
                            implicitWidth: zone.width
                            implicitHeight: tileHeight // (its own, from its children's rectangle, loops through the layout)
                            // (a tile with a required modelData: made here, in the part that moves)
                            QQ.Component.onCompleted: {
                                const t = tile.createObject(null, { modelData: zone.modelData })
                                t.width = Qt.binding(() => zone.width)
                                t.height = Qt.binding(() => t.implicitHeight) // (not the source's: that is the tile's)
                                t.pinIndex = Qt.binding(() => zone.index)
                                source.content.push(t)
                                source.tileHeight = Qt.binding(() => t.implicitHeight)
                            }
                        }
                    }
                }
            }

            Header {
                visible: page.query === "" && page.recentApps.length > 0
                title: qsTr("Recent")
            }
            Container {
                objectName: "recent"
                visible: page.query === "" && page.recentApps.length > 0
                horizontalAlignment: Alignment.Fill
                cornerRadius: Units.du(4)
                CardFill { radius: Units.du(4) }
                topPadding: Units.du(1); bottomPadding: Units.du(1); leftPadding: Units.du(1); rightPadding: Units.du(1)
                layout: GridLayout { columnCount: page.columns }
                QQ.Repeater { model: page.recentApps.slice(0, page.columns); delegate: tile }
            }

            // Every app once, A–Z; with several machines, of every one or of one.
            Header {
                objectName: "allAppsHeader"
                visible: page.query === ""
                title: qsTr("All apps")
                PanelButton { // (a flat, small button: the title row stays a title's height)
                    id: chooser
                    objectName: "machineChooser"
                    visible: page.several
                    iconName: "server"
                    text: page.onlyMachine !== "" ? page.machineLabel(page.onlyMachine) : qsTr("All machines")
                    onClicked: page.chooseMachine(chooser)
                }
            }
            Container {
                objectName: "allApps"
                visible: page.query === "" && !listAction.checked
                horizontalAlignment: Alignment.Fill
                cornerRadius: Units.du(4)
                CardFill { radius: Units.du(4) }
                topPadding: Units.du(1); bottomPadding: Units.du(1); leftPadding: Units.du(1); rightPadding: Units.du(1)
                layout: GridLayout { columnCount: page.columns }
                QQ.Repeater { model: page.tools.length > 0 ? 1 : 0; delegate: folderTile }
                QQ.Repeater { model: page.shown; delegate: tile }
            }
            // The same, as a list: under their letters.
            GroupedSection {
                objectName: "toolsRow"
                visible: page.query === "" && listAction.checked && page.tools.length > 0
                ListRow {
                    iconName: "folder"
                    title: qsTr("Windows Tools")
                    subtitle: qsTr("%1 tools: %2…").arg(page.tools.length).arg(page.tools.slice(0, 3).map(g => g.name).join(", "))
                    accessory: ListRow.Chevron
                    onClicked: folder.show(toolsPage)
                }
            }
            QQ.Repeater {
                model: page.query === "" && listAction.checked ? A.letters(page.shown) : []
                GroupedSection {
                    required property var modelData
                    title: modelData.letter
                    QQ.Repeater { model: modelData.apps; delegate: row }
                }
            }
        }
    }
}
