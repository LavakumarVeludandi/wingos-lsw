// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// A machine: one card saying how it is (running for how long, or shut down) with its controls in it
// (the main one filled: Desktop or Connect, Start or Resume; round ones: Pause, Shut down, Settings,
// and … for Restart and Logs); while it runs its live graphs and Open now; About, a fact a row; and
// its apps as a launcher, searched in place. The title bar has the title alone. Settings and Logs
// are popup pages. Narrower, the card opens Details (the graphs, Open now, About).
// Settings: its size (memory and cores; lsw-made machines only, from its next start), what display and
// input follow, then Resources, Sharing, Devices, Behaviour and About over it inside, and Remove….
Page {
    id: dash

    property string name
    property var machine: null // `lsw ui machine`: its switches, size, folders and apps
    property string busy: "" // what is being done to it, while it is
    readonly property var live: Figures.of(name)
    readonly property var series: Figures.series(name)
    readonly property string runtime: live ? live.runtime : "unknown"
    readonly property bool local: machine ? machine.local : true
    readonly property bool on: local ? runtime === "running" || runtime === "paused" : live !== null && live.style === "running"
    // wide: the machine and its launcher side by side; narrower and a phone, one column
    readonly property bool roomy: width > Units.du(170)
    readonly property bool twoPanes: desktopForm && width >= Units.du(196)
    property string query // its launcher's search
    readonly property var usage: live ? live.usage : ({})
    readonly property int cpus: machine && machine.limits.cpus ? machine.limits.cpus : 0
    readonly property real memoryTotal: usage.memoryTotal ? usage.memoryTotal * 1048576 : machine && machine.limits.memory ? machine.limits.memory * 1073741824 : 0
    readonly property var switches: machine ? machine.switches : ({})

    // What the switches are (key, name, what it does, icon, its colour); the keys are `lsw set`'s.
    readonly property var pages: ({
        sharing: [["isolated", qsTr("Isolate from Linux"), qsTr("Shares nothing but sound; for programs you don't trust"), "shield", Figures.linux],
                  ["same_folders", qsTr("Same folders as Linux"), qsTr("Windows' Documents, Pictures, Music and Videos become yours here; what is in them moves over"), "folder", Figures.disk],
                  ["disks", qsTr("Windows' disks in Files"), qsTr("C: and the others while Windows is connected"), "hard-drive", Figures.disk],
                  ["links_in_linux", qsTr("Open links in Linux"), qsTr("Every link clicked in Windows opens in your browser here; Edge itself stays closed"), "link", "#06B6D4"],
                  ["linux_apps", qsTr("Linux apps in Windows"), qsTr("In its Start menu and its “Open with”"), "layout-grid", Figures.memory]],
        devices: [["sound", qsTr("Sound"), qsTr("Windows plays through this computer"), "volume-2", Figures.network],
                  ["microphone", qsTr("Microphone"), qsTr("Apps in Windows can record from it"), "mic", "#E5484D"],
                  ["camera", qsTr("Cameras"), qsTr("Apps in Windows can use this computer's cameras"), "camera", Figures.linux],
                  ["printers", qsTr("Printers"), qsTr("Windows can print to this computer's printers"), "printer", Figures.linux]],
        behaviour: [["start_at_login", qsTr("Start at login"), qsTr("Windows is ready by the time you open an app"), "power", Figures.linux],
                    ["pause_idle", qsTr("Pause when idle"), qsTr("When no Windows app has been open for a while"), "pause", Figures.linux],
                    ["follow_theme", qsTr("Light or dark as Linux"), qsTr("Windows and its apps switch when your desktop does"), "sun-moon", Figures.linux],
                    ["tray_icons", qsTr("Windows' tray icons"), qsTr("In this desktop's tray; off, their messages still come"), "bell", Figures.linux],
                    ["bridge", qsTr("Windows Helper"), qsTr("Needed for new apps in the app grid, drag and drop, links and disks"), "wrench", Figures.linux]]
    })
    readonly property var overruled: ["same_folders", "disks", "links_in_linux", "linux_apps", "microphone", "camera", "printers", "follow_theme"]
    readonly property var localOnly: ["start_at_login", "pause_idle"]

    signal removed()

    // What the sidebar's right-click asked for: "start", "pause", "stop" (asked first), "settings".
    function ask(what) {
        if (what === "stop")
            stopAlert.show()
        else if (what === "settings")
            popup.show(settingsPage)
        else if (what === "pause")
            act(["pause", name], qsTr("Pausing…"))
        else
            act(runtime === "paused" ? ["start", name] : ["start", name, "--notify"], runtime === "paused" ? qsTr("Waking…") : qsTr("Starting…"))
    }

    function load() {
        Lsw.call(["ui", "machine", "-m", name], (code, out) => { if (code === 0) dash.machine = JSON.parse(out) })
    }
    // lsw with these arguments, saying `doing` meanwhile; the machine is read again after.
    function act(args, doing, then) {
        busy = doing
        Lsw.call(args, (code, out) => {
            dash.busy = ""
            Lsw.refreshLive()
            dash.load()
            if (code === 0 && then)
                then(out)
        })
    }
    function setSwitch(key, on) {
        act(["set", name, "--" + key.replace(/_/g, "-"), on ? "on" : "off"], "", out => {
            if (out.indexOf("next time it connects") >= 0)
                note.show(qsTr("This takes effect the next time Windows connects."))
        })
    }
    function shown(key) { return local || localOnly.indexOf(key) < 0 }
    function locked(key) { return switches.isolated === true && overruled.indexOf(key) >= 0 }
    function apps() { return machine ? machine.apps : [] }
    // Memory (GB) or cores Windows may be given here: the usual steps up to what this computer has.
    function sizeOptions(what) {
        const most = machine ? (what === "memory" ? machine.hostMemory : machine.hostCores) : 0
        const now = machine && machine.limits[what] ? machine.limits[what] : 0
        const steps = what === "memory" ? [4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128] : [1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64]
        const list = steps.filter(n => n <= most)
        if (now && list.indexOf(now) < 0)
            list.push(now)
        return list.sort((a, b) => a - b).map(n => ({ text: what === "memory" ? qsTr("%1 GB").arg(n) : (n === 1 ? qsTr("1 core") : qsTr("%1 cores").arg(n)), value: n }))
    }
    function setSize(what, value) {
        act(["limits", name, "--" + what, String(value)], "") // (the section's footer says: from its next start)
    }
    function sizeText() {
        if (!machine || !machine.limits.cpus)
            return ""
        const parts = [qsTr("%1 cores").arg(machine.limits.cpus), qsTr("%1 GB").arg(machine.limits.memory)]
        if (usage.diskTotal)
            parts.push(Region.formatSize(usage.diskTotal * 1048576))
        return parts.join(" · ")
    }
    readonly property var appsShown: shownApps() // (worked out once for every grid)
    function shownApps() {
        const q = query.trim().toLowerCase()
        return apps().filter(a => (!onlyPinned || a.pinned) && (q === "" || a.name.toLowerCase().indexOf(q) >= 0))
                     .sort((a, b) => a.name.localeCompare(b.name)) // (A–Z, as the Apps page)
    }
    // The card's line: how long it has run and what is open, or what shut down means; while something is
    // being done (the title says what), how it was.
    function stateLine() {
        if (busy !== "")
            return live ? live.text : ""
        if (!live)
            return ""
        if (on) {
            const parts = []
            if (live.counters.started && runtime === "running")
                parts.push(qsTr("For %1").arg(Figures.duration(live.time ? live.time - live.counters.started : Date.now() / 1000 - live.counters.started)))
            const n = live.open.length
            parts.push(n === 0 ? qsTr("No apps open") : n === 1 ? qsTr("1 app open") : qsTr("%1 apps open").arg(n))
            return parts.join(" · ")
        }
        return local ? qsTr("Starts when you open an app")
                     : qsTr("Started by whoever has it; lsw connects when it answers")
    }
    objectName: "dashboard-" + name
    // its bar (title, actions, Desktop, the window's buttons) and four tiles; narrower, the sidebar
    // slides in over it (a phone's window: they take turns)
    minimumWidth: Units.du(150)
    titleBar: TitleBar { title: dash.machine ? dash.machine.label : dash.name } // (how it is: in its card)
    largeTitle: true
    // What it can do now: the first is its card's filled button, the others its round ones.
    readonly property var mainActions: !local ? [desktopAction]
             : runtime === "running" ? [desktopAction, pauseAction, stopAction]
             : runtime === "paused" ? [resumeAction, stopAction]
             : [startAction]
    // … in its card: what is done less often.
    property ActionSet moreSet: ActionSet {
        title: qsTr("More")
        ActionItem { title: qsTr("Restart"); icon: "rotate-ccw"; enabled: dash.local && dash.runtime === "running" && dash.busy === ""; onTriggered: dash.restartAction.triggered() }
        ActionItem { title: qsTr("Logs"); icon: "file-text"; onTriggered: dash.logsAction.triggered() }
    }

    property ActionItem desktopAction: ActionItem {
        title: dash.local ? qsTr("Desktop") : qsTr("Connect"); icon: "monitor-play"; placement: ActionBarPlacement.Signature; enabled: dash.busy === "" && dash.on
        onTriggered: dash.act(["desktop", dash.name], "")
    }
    property ActionItem pauseAction: ActionItem {
        title: qsTr("Pause"); icon: "pause"; enabled: dash.busy === ""
        onTriggered: dash.act(["pause", dash.name], qsTr("Pausing…"))
    }
    property ActionItem resumeAction: ActionItem {
        title: qsTr("Resume"); icon: "play"; placement: ActionBarPlacement.Signature; enabled: dash.busy === ""
        onTriggered: dash.act(["start", dash.name], qsTr("Waking…"))
    }
    property ActionItem startAction: ActionItem {
        title: qsTr("Start"); icon: "play"; placement: ActionBarPlacement.Signature; enabled: dash.busy === ""
        onTriggered: dash.act(["start", dash.name, "--notify"], qsTr("Starting…")) // (a notification once it is ready: it takes a while)
    }
    property ActionItem stopAction: ActionItem {
        title: qsTr("Shut down"); icon: "power"; enabled: dash.busy === ""
        onTriggered: stopAlert.show()
    }
    property ActionItem restartAction: ActionItem {
        title: qsTr("Restart"); icon: "rotate-ccw"; placement: ActionBarPlacement.Overflow; enabled: dash.busy === ""
        onTriggered: dash.act(["stop", dash.name], qsTr("Restarting…"), () => dash.act(["start", dash.name, "--notify"], qsTr("Restarting…")))
    }
    property ActionItem logsAction: ActionItem {
        title: qsTr("Logs"); icon: "file-text"; placement: ActionBarPlacement.Overflow
        onTriggered: popup.show(logsPage)
    }
    property ActionItem settingsAction: ActionItem {
        objectName: "machineSettings"
        title: qsTr("Settings"); icon: "settings"; placement: ActionBarPlacement.Trailing
        onTriggered: popup.show(settingsPage)
    }

    QQ.Component.onCompleted: load()

    // wide: the machine on a rail of its own, its launcher beside it, each scrolling on its own
    Container {
        objectName: "twoPanes"
        visible: dash.twoPanes
        horizontalAlignment: Alignment.Fill
        verticalAlignment: Alignment.Fill
        spaceQuota: 1
        leftPadding: Units.du(3); rightPadding: Units.du(3); topPadding: Units.du(2); bottomPadding: Units.du(3)
        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
        ScrollView {
            spaceQuota: 0 // (a fixed rail: the launcher has what is left)
            preferredWidth: Units.du(88)
            verticalAlignment: Alignment.Fill
            Container {
                horizontalAlignment: Alignment.Fill
                MachineCard {}
                Graphs { topMargin: Units.du(3) }
                OpenNow {}
                About {}
            }
        }
        Launcher {
            scrolls: true
            spaceQuota: 1
            verticalAlignment: Alignment.Fill
            leftMargin: Units.du(3)
        }
    }

    // narrower, a phone: the machine's card (its top row: Details), then the launcher
    ScrollView {
        visible: !dash.twoPanes
        horizontalAlignment: Alignment.Fill
        spaceQuota: 1
        Container {
            horizontalAlignment: Alignment.Fill
            leftPadding: Units.du(3); rightPadding: Units.du(3); topPadding: Units.du(2); bottomPadding: Units.du(6)
            MachineCard { opensDetails: true }
            Launcher { topMargin: Units.du(3) }
        }
    }

    // All, or only those in the app grid; and the grid itself chosen app by app.
    property bool onlyPinned: false
    property ActionSet filterSet: ActionSet {
        title: qsTr("Show")
        ActionItem { title: qsTr("All apps"); icon: dash.onlyPinned ? "layout-grid" : "check"; onTriggered: dash.onlyPinned = false }
        ActionItem { title: qsTr("In the app grid"); icon: dash.onlyPinned ? "check" : "pin"; onTriggered: dash.onlyPinned = true }
        ActionItem { title: qsTr("Choose for the app grid…"); icon: "settings"; onTriggered: dash.navigationPane.push(appsPage.createObject(null)) }
    }

    // The machine, one card: how it is, then its controls, all one height (10 du). Narrower, its top
    // row opens Details (›).
    component MachineCard: Container {
        id: mc
        property bool opensDetails: false
        objectName: "state"
        visible: dash.live !== null
        horizontalAlignment: Alignment.Fill
        cornerRadius: Units.du(5)
        CardFill { radius: Units.du(5) }
        topPadding: Units.du(4); bottomPadding: Units.du(4); leftPadding: Units.du(4); rightPadding: Units.du(4)
        Container {
            objectName: "stateRow"
            horizontalAlignment: Alignment.Fill
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            IconSquircle {
                iconName: dash.on ? "monitor-play" : "power"
                color: Figures.stateColor(dash.live ? dash.live.style : "off")
                size: Units.du(12)
                verticalAlignment: Alignment.Center
            }
            Container {
                spaceQuota: 1; preferredWidth: 0
                leftMargin: Units.du(4)
                verticalAlignment: Alignment.Center
                Label { objectName: "stateTitle"; text: dash.busy !== "" ? dash.busy : dash.live ? dash.live.text : ""; textStyle: TextStyle.Title; elide: true; horizontalAlignment: Alignment.Fill } // (what is being done, while it is)
                Label {
                    objectName: "stateLine"
                    text: dash.stateLine()
                    color: Theme.textSecondary
                    elide: true
                    horizontalAlignment: Alignment.Fill
                }
            }
            Icon { visible: mc.opensDetails; name: "chevron-right"; size: Units.du(6); color: Theme.textSecondary; verticalAlignment: Alignment.Center }
            QQ.TapHandler { enabled: mc.opensDetails; onTapped: popup.show(detailsPage) }
            QQ.HoverHandler { enabled: mc.opensDetails; cursorShape: Qt.PointingHandCursor }
        }
        Container {
            objectName: "machineControls"
            horizontalAlignment: Alignment.Fill
            topMargin: Units.du(4)
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            QQ.Repeater {
                model: dash.mainActions
                Button {
                    required property var modelData
                    required property int index
                    objectName: "machineAction_" + modelData.icon
                    text: index === 0 ? modelData.title : ""
                    iconName: modelData.icon
                    accessibleName: modelData.title
                    appearance: index === 0 ? ControlAppearance.Primary : ControlAppearance.Default
                    enabled: modelData.enabled
                    spaceQuota: index === 0 ? 1 : 0
                    preferredWidth: index === 0 ? 0 : Units.du(10)
                    diameter: index === 0 ? 0 : Units.du(10)
                    leftMargin: index === 0 ? 0 : Units.du(2)
                    verticalAlignment: Alignment.Center
                    onClicked: modelData.triggered()
                }
            }
            Round { objectName: "machineSettings"; iconName: "settings"; accessibleName: qsTr("Settings"); onClicked: dash.settingsAction.triggered() }
            Round { id: moreButton; objectName: "machineMore"; iconName: "ellipsis"; accessibleName: qsTr("More"); onClicked: dash.contextMenu.show(dash.moreSet, undefined, moreButton) }
        }
    }
    component Round: Button { diameter: Units.du(10); leftMargin: Units.du(2); verticalAlignment: Alignment.Center }
    // What it is, as rows: a fact a row.
    component About: GroupedSection {
        objectName: "about"
        visible: dash.machine !== null
        title: qsTr("About")
        ListRow { visible: value !== ""; title: qsTr("Windows"); value: dash.live && dash.live.facts.edition ? dash.live.facts.edition : "" }
        ListRow { visible: value !== ""; title: qsTr("Processor"); value: dash.cpus ? (dash.cpus === 1 ? qsTr("1 core") : qsTr("%1 cores").arg(dash.cpus)) : "" }
        ListRow { visible: value !== ""; title: qsTr("Memory"); value: dash.machine && dash.machine.limits.memory ? qsTr("%1 GB").arg(dash.machine.limits.memory) : "" }
        ListRow {
            visible: value !== ""; title: qsTr("Disk")
            value: dash.usage.diskTotal ? qsTr("%1 of %2 used").arg(Region.formatSize(dash.usage.disk * 1048576)).arg(Region.formatSize(dash.usage.diskTotal * 1048576)) : ""
        }
        ListRow { visible: value !== ""; title: qsTr("Runs in"); value: dash.machine ? dash.machine.kind : "" }
    }
    // Live: what it uses now, and over the last minutes; two by two.
    component Graphs: Container {
        objectName: "graphs"
        visible: dash.on && dash.local
        horizontalAlignment: Alignment.Fill
        layout: GridLayout { columnCount: 2 }
        Tile {
            idx: 0; title: qsTr("Processor"); color: Figures.processor
            value: dash.series.now && dash.cpus ? qsTr("%1 %").arg(Math.round(dash.series.now.cores / dash.cpus * 100)) : "–"
            detail: dash.cpus ? qsTr("of %1 cores").arg(dash.cpus) : ""
            values: dash.series.cpu; maximum: dash.cpus
        }
        Tile {
            idx: 1; title: qsTr("Memory"); color: Figures.memory
            value: dash.series.now && dash.series.now.memory !== undefined ? Region.formatSize(dash.series.now.memory) : "–"
            detail: !dash.series.now ? "" : dash.series.now.ownMemory && dash.memoryTotal ? qsTr("of %1").arg(Region.formatSize(dash.memoryTotal))
                                                               : qsTr("held for it by Linux")
            values: dash.series.memory; maximum: dash.series.now && dash.series.now.ownMemory ? dash.memoryTotal : 0
        }
        Tile {
            idx: 2; title: qsTr("Disk"); color: Figures.disk
            value: dash.series.now ? Figures.rate(dash.series.now.read + dash.series.now.written) : "–"
            detail: dash.usage.diskTotal ? qsTr("%1 of %2 used").arg(Region.formatSize(dash.usage.disk * 1048576)).arg(Region.formatSize(dash.usage.diskTotal * 1048576)) : ""
            values: dash.series.disk
        }
        Tile {
            idx: 3; title: qsTr("Network"); color: Figures.network
            value: dash.series.now ? Figures.rate(dash.series.now.received) : "–"
            detail: dash.series.now ? qsTr("down · %1 up").arg(Figures.rate(dash.series.now.sent)) : ""
            values: dash.series.network
        }
    }
    component Tile: GraphTile { // (3 du between two, none at the edges)
        property int idx
        readonly property int col: idx % 2
        leftMargin: Units.du(1.5) * col; rightMargin: Units.du(1.5) * (1 - col)
        bottomMargin: Units.du(3)
    }
    component OpenNow: GroupedSection {
        objectName: "openNow"
        visible: dash.live !== null && dash.live.open.length > 0
        title: qsTr("Open now")
        QQ.Repeater {
            model: dash.live ? dash.live.open : []
            ListRow {
                required property var modelData
                imageSource: modelData.icon !== "" ? "file://" + modelData.icon : ""
                iconName: modelData.icon !== "" ? "" : "layout-grid"
                title: modelData.name
                onClicked: Lsw.openApp(dash.name, modelData.id)
            }
        }
    }
    // Its apps, as a phone's launcher: its search bar, Recent, then all of them A–Z.
    component Launcher: Container {
        id: la
        objectName: "launcher"
        property bool scrolls: false // (wide: the apps scroll inside, under the search bar)
        readonly property bool current: scrolls === dash.twoPanes // (this form's launcher, not the other's)
        visible: dash.apps().length > 0
        horizontalAlignment: Alignment.Fill
        cornerRadius: Units.du(5)
        CardFill { radius: Units.du(5) }
        topPadding: Units.du(2); leftPadding: Units.du(2); rightPadding: Units.du(2); bottomPadding: Units.du(2)
        SearchBar {
            id: bar
            objectName: "machineAppSearch"
            hintText: qsTr("Search %1's apps").arg(dash.machine ? dash.machine.label : dash.name)
            text: dash.query // (one search for both forms: it stays across a resize)
            onTextChanged: dash.query = text
            BarButton {
                id: filterButton
                objectName: "machineAppFilter"
                iconName: "list-filter"
                accessibleName: qsTr("Show")
                verticalAlignment: Alignment.Center
                onClicked: dash.contextMenu.show(dash.filterSet, undefined, filterButton)
            }
        }
        ScrollView {
            visible: la.scrolls
            horizontalAlignment: Alignment.Fill
            spaceQuota: 1
            LauncherApps { inUse: la.current && la.scrolls }
        }
        LauncherApps { visible: !la.scrolls; inUse: la.current && !la.scrolls }
    }
    component LauncherApps: Container {
        id: lap
        // Its tiles are made for the form in use only (hundreds each), and kept while the page is
        // hidden: made again at each showing, a machine's page took a tenth of a second to open.
        property bool inUse: false
        // As many as fit with their names whole (a name is two lines at most).
        readonly property int columns: Math.max(3, Math.floor(width / Units.du(24)))
        readonly property var recent: !inUse || dash.query.trim() !== "" || dash.onlyPinned ? []
            : dash.apps().filter(a => a.used > 0).sort((a, b) => b.used - a.used).slice(0, columns)
        horizontalAlignment: Alignment.Fill
        topPadding: Units.du(1); leftPadding: Units.du(2); rightPadding: Units.du(2)
        Header { visible: lap.recent.length > 0; title: qsTr("Recent"); leftPadding: 0; rightPadding: 0 }
        Container {
            visible: lap.recent.length > 0
            horizontalAlignment: Alignment.Fill
            layout: GridLayout { columnCount: lap.columns }
            QQ.Repeater {
                model: lap.recent
                AppTile { required property var modelData; app: modelData; onClicked: Lsw.openApp(dash.name, modelData.id) }
            }
        }
        Divider { visible: lap.recent.length > 0; topMargin: Units.du(2) }
        Header {
            leftPadding: 0; rightPadding: 0
            title: dash.query.trim() !== "" ? qsTr("Found") : dash.onlyPinned ? qsTr("In the app grid") : qsTr("All apps")
            Label { text: String(dash.appsShown.length); textStyle: TextStyle.Small; color: Theme.textSecondary; verticalAlignment: Alignment.Center }
        }
        Container {
            objectName: "machineApps"
            horizontalAlignment: Alignment.Fill
            layout: GridLayout { columnCount: lap.columns }
            QQ.Repeater {
                model: lap.inUse ? dash.appsShown : []
                AppTile { required property var modelData; app: modelData; onClicked: Lsw.openApp(dash.name, modelData.id) }
            }
        }
        Label {
            objectName: "noMachineApps"
            visible: dash.appsShown.length === 0
            text: dash.query.trim() !== "" ? qsTr("No app called “%1”").arg(dash.query.trim()) : qsTr("None in the app grid yet")
            color: Theme.textSecondary
            horizontalAlignment: Alignment.Center
            topMargin: Units.du(4); bottomMargin: Units.du(4)
        }
    }

    // Details: what it uses and what it is, from its card (a popup page; a sheet on a phone).
    QQ.Component {
        id: detailsPage
        Page {
            objectName: "machineDetails"
            titleBar: TitleBar { title: dash.machine ? dash.machine.label : dash.name }
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(3); rightPadding: Units.du(3); topPadding: Units.du(2); bottomPadding: Units.du(6)
                    Graphs {}
                    OpenNow {}
                    About {}
                }
            }
        }
    }
    Alert {
        id: stopAlert
        title: qsTr("Shut down %1?").arg(dash.machine ? dash.machine.label : dash.name)
        message: qsTr("Windows shuts down as it would on its own. Unsaved work in its apps may be lost.")
        confirmTitle: qsTr("Shut down")
        destructive: true
        onConfirmed: dash.act(["stop", dash.name], qsTr("Shutting down…"))
    }
    Alert {
        id: removeAlert
        title: qsTr("Remove %1?").arg(dash.machine ? dash.machine.label : dash.name)
        message: qsTr("lsw forgets it and takes its apps out of the app grid. Windows itself, and what is in it, is not touched.")
        confirmTitle: qsTr("Remove")
        destructive: true
        onConfirmed: { popup.close(); dash.act(["remove", dash.name], qsTr("Removing…"), () => { Lsw.reload(); dash.removed() }) }
    }
    Toast { id: note; z: 950 }

    // ---- the popups, and the pages pushed over them
    Popup { id: popup }

    QQ.Component {
        id: settingsPage
        Page {
            id: msp
            objectName: "machineSettingsPage"
            readonly property var facts: dash.live ? dash.live.facts : ({})
            titleBar: TitleBar { title: qsTr("Settings"); subtitle: dash.machine ? dash.machine.label : "" }
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(6)
                    GroupedSection {
                        objectName: "size"
                        visible: dash.machine !== null && dash.machine.limits.cpus !== undefined
                        title: qsTr("Size")
                        footer: dash.machine && dash.machine.sizeEditable ? qsTr("What Windows may take of this computer, from its next start.")
                                                                         : qsTr("Set where this Windows was made.")
                        ChoiceRow {
                            visible: dash.machine !== null && dash.machine.sizeEditable === true
                            iconName: "memory-stick"; iconColor: Figures.memory
                            title: qsTr("Memory")
                            options: dash.sizeOptions("memory")
                            value: dash.machine ? dash.machine.limits.memory : 0
                            onChosen: (value) => dash.setSize("memory", value)
                        }
                        ChoiceRow {
                            visible: dash.machine !== null && dash.machine.sizeEditable === true
                            iconName: "zap"; iconColor: Figures.processor
                            title: qsTr("Processor cores")
                            options: dash.sizeOptions("cpus")
                            value: dash.machine ? dash.machine.limits.cpus : 0
                            onChosen: (value) => dash.setSize("cpus", value)
                        }
                        ListRow {
                            visible: dash.machine !== null && dash.machine.sizeEditable !== true
                            iconName: "memory-stick"; iconColor: Figures.memory
                            title: qsTr("Memory"); value: dash.machine ? qsTr("%1 GB").arg(dash.machine.limits.memory) : ""
                        }
                        ListRow {
                            visible: dash.machine !== null && dash.machine.sizeEditable !== true
                            iconName: "zap"; iconColor: Figures.processor
                            title: qsTr("Processor cores"); value: dash.machine ? String(dash.machine.limits.cpus) : ""
                        }
                        ListRow {
                            visible: dash.usage.diskTotal !== undefined
                            iconName: "hard-drive"; iconColor: Figures.disk
                            title: qsTr("Disk")
                            value: dash.usage.diskTotal ? qsTr("%1 of %2 used").arg(Region.formatSize(dash.usage.disk * 1048576)).arg(Region.formatSize(dash.usage.diskTotal * 1048576)) : ""
                        }
                    }
                    SwitchSection {
                        objectName: "sharing"
                        page: "sharing"; title: qsTr("Sharing")
                        footer: qsTr("Changes take effect the next time Windows connects.")
                        ListRow {
                            iconName: "folder-open"; iconColor: Figures.disk
                            title: qsTr("Home folder"); subtitle: qsTr("All of it, as a drive in Windows")
                            accessory: ListRow.Toggle
                            checked: dash.switches.share_home === true && !dash.switches.isolated
                            enabled: !dash.switches.isolated
                            onToggled: (on) => dash.setSwitch("share_home", on)
                        }
                        QQ.Repeater {
                            model: dash.machine ? dash.machine.folders : []
                            ListRow {
                                required property var modelData
                                iconName: "folder"; iconColor: Figures.disk
                                title: modelData.name
                                subtitle: modelData.path + (modelData.readOnly ? " · " + qsTr("read-only") : "")
                            }
                        }
                    }
                    SwitchSection { objectName: "devices"; page: "devices"; title: qsTr("Devices") }
                    SwitchSection { objectName: "behaviour"; page: "behaviour"; title: qsTr("Behaviour") }
                    GroupedSection {
                        objectName: "displayAndInput"
                        title: qsTr("Display and input")
                        footer: qsTr("Windows follows this desktop: change them in its settings.")
                        ListRow { iconName: "monitor"; iconColor: Figures.network; title: qsTr("Scale"); value: qsTr("As each screen") }
                        ListRow { iconName: "keyboard"; iconColor: Figures.linux; title: qsTr("Keyboard layout"); value: qsTr("As this desktop's") }
                    }
                    GroupedSection {
                        objectName: "about"
                        title: qsTr("About")
                        footer: msp.facts.edition ? "" : qsTr("Windows says what it is once it has connected.")
                        ListRow { title: qsTr("Windows"); value: msp.facts.edition || "–" }
                        ListRow { title: qsTr("Version"); value: msp.facts.version ? msp.facts.version + (msp.facts.build ? " (" + msp.facts.build + ")" : "") : "–" }
                        ListRow { title: qsTr("Activated"); value: msp.facts.activated === true ? qsTr("Yes") : msp.facts.activated === false ? qsTr("No") : "–" }
                        ListRow { title: qsTr("Name"); value: dash.name }
                        ListRow { title: qsTr("Kind"); value: dash.machine ? dash.machine.kind : "" }
                        ListRow {
                            iconName: "chart-area"; iconColor: Figures.processor; title: qsTr("Resources"); value: dash.sizeText()
                            accessory: ListRow.Chevron; onClicked: msp.navigationPane.push(resourcesPage.createObject(null))
                        }
                    }
                    Button { // the end of its settings: what can't be undone, apart
                        objectName: "removeMachine"
                        text: qsTr("Remove %1…").arg(dash.machine ? dash.machine.label : dash.name)
                        iconName: "trash-2"
                        appearance: ControlAppearance.Destructive
                        horizontalAlignment: Alignment.Center
                        topMargin: Units.du(4)
                        onClicked: removeAlert.show()
                    }
                }
            }
        }
    }

    // A section of switches: those of `page` that apply here, then what else it holds.
    component SwitchSection: GroupedSection {
        id: section
        property string page
        QQ.Repeater {
            model: dash.pages[section.page] || []
            ListRow {
                required property var modelData
                visible: dash.shown(modelData[0])
                iconName: modelData[3]; iconColor: modelData[4]
                title: modelData[1]
                subtitle: dash.locked(modelData[0]) ? qsTr("Off while isolated from Linux") : modelData[2]
                subtitleWraps: true
                accessory: ListRow.Toggle
                checked: dash.switches[modelData[0]] === true && !dash.locked(modelData[0])
                enabled: !dash.locked(modelData[0])
                onToggled: (on) => dash.setSwitch(modelData[0], on)
            }
        }
    }

    QQ.Component {
        id: resourcesPage
        Page {
            titleBar: TitleBar { title: qsTr("Resources"); subtitle: dash.machine ? dash.machine.label : "" }
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(2); rightPadding: Units.du(2); bottomPadding: Units.du(20)
                    Container {
                        visible: dash.on && dash.local
                        horizontalAlignment: Alignment.Fill
                        topMargin: Units.du(2) // (the page's top line)
                        layout: GridLayout { columnCount: dash.roomy ? 2 : 1 }
                        Tile { title: qsTr("Processor"); color: Figures.processor; values: dash.series.cpu; maximum: dash.cpus
                               value: dash.series.now && dash.cpus ? qsTr("%1 %").arg(Math.round(dash.series.now.cores / dash.cpus * 100)) : "–" }
                        Tile { title: qsTr("Memory"); color: Figures.memory; values: dash.series.memory; maximum: dash.series.now && dash.series.now.ownMemory ? dash.memoryTotal : 0
                               value: dash.series.now && dash.series.now.memory !== undefined ? Region.formatSize(dash.series.now.memory) : "–" }
                        Tile { title: qsTr("Disk"); color: Figures.disk; values: dash.series.disk
                               value: dash.series.now ? qsTr("%1 read · %2 written").arg(Figures.rate(dash.series.now.read)).arg(Figures.rate(dash.series.now.written)) : "–" }
                        Tile { title: qsTr("Network"); color: Figures.network; values: dash.series.network
                               value: dash.series.now ? qsTr("%1 down · %2 up").arg(Figures.rate(dash.series.now.received)).arg(Figures.rate(dash.series.now.sent)) : "–" }
                    }
                    GroupedSection {
                        leftMargin: Units.du(1); rightMargin: Units.du(1) // (in line with the tiles, whose margins make the gutters)
                        visible: dash.sizeText() !== ""
                        title: qsTr("Size")
                        footer: qsTr("What Windows may take of this computer.")
                        ListRow { iconName: "zap"; iconColor: Figures.processor; title: qsTr("Processor cores"); value: dash.machine ? String(dash.machine.limits.cpus) : "" }
                        ListRow { iconName: "memory-stick"; iconColor: Figures.memory; title: qsTr("Memory"); value: dash.machine ? qsTr("%1 GB").arg(dash.machine.limits.memory) : "" }
                        ListRow { visible: dash.usage.diskTotal !== undefined; iconName: "hard-drive"; iconColor: Figures.disk; title: qsTr("Disk")
                                  value: dash.usage.diskTotal ? Region.formatSize(dash.usage.diskTotal * 1048576) : "" }
                    }
                    GroupedSection {
                        leftMargin: Units.du(1); rightMargin: Units.du(1) // (in line with the tiles, whose margins make the gutters)
                        visible: (dash.usage.programs || []).length > 0
                        title: qsTr("Using the most memory")
                        QQ.Repeater {
                            model: dash.usage.programs || []
                            ListRow {
                                required property var modelData
                                title: modelData[0]
                                value: Region.formatSize(modelData[1] * 1048576)
                            }
                        }
                    }
                }
            }
        }
    }

    QQ.Component {
        id: appsPage
        Page {
            id: ap
            property string query: ""
            readonly property var shown: dash.apps().filter(a => query === "" || a.name.toLowerCase().indexOf(query.toLowerCase()) >= 0)
            titleBar: TitleBar {
                title: qsTr("Apps")
                subtitle: qsTr("%1 in %2 · %3 in the app grid").arg(dash.apps().length).arg(dash.machine ? dash.machine.label : dash.name).arg(dash.apps().filter(a => a.pinned).length)
            }
            actions: [
                SearchActionItem {
                    title: qsTr("Search"); hintText: qsTr("Search apps"); closeOnSubmit: false
                    onTextChanged: ap.query = text.trim()
                    onClosed: ap.query = ""
                }
            ]
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)
                    GroupedSection {
                        title: qsTr("In the app grid")
                        visible: ap.shown.some(a => a.pinned)
                        QQ.Repeater { model: ap.shown.filter(a => a.pinned); delegate: appRow }
                    }
                    GroupedSection {
                        title: qsTr("Others")
                        visible: ap.shown.some(a => !a.pinned)
                        footer: qsTr("An app in the grid opens from your launcher like any Linux app.")
                        QQ.Repeater { model: ap.shown.filter(a => !a.pinned); delegate: appRow }
                    }
                }
            }
            QQ.Component {
                id: appRow
                ListRow {
                    required property var modelData
                    imageSource: modelData.icon !== "" ? "file://" + modelData.icon : ""
                    iconName: modelData.icon !== "" ? "" : "layout-grid"
                    title: modelData.name
                    accessory: ListRow.Toggle
                    checked: modelData.pinned
                    onToggled: (on) => dash.act(["shortcut", on ? "add" : "remove", modelData.id, "-m", dash.name], "")
                }
            }
        }
    }

    QQ.Component {
        id: logsPage
        Page {
            id: lp
            property string text: qsTr("Reading…")
            titleBar: TitleBar { title: qsTr("Logs"); subtitle: dash.machine ? dash.machine.label : "" }
            property bool loaded: false
            actions: [
                ActionItem { title: qsTr("Again"); icon: "refresh-cw"; onTriggered: lp.read() },
                ActionItem { title: qsTr("Copy"); icon: "copy"; enabled: lp.loaded; onTriggered: Clipboard.text = lp.text }
            ]
            function read() {
                Lsw.call(["logs", dash.name], (code, out) => { lp.loaded = out.trim() !== ""; lp.text = lp.loaded ? out.trim() : qsTr("Nothing yet.") })
            }
            QQ.Component.onCompleted: read()
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container { // a line a row, in a card (as the other facts), the newest last
                    horizontalAlignment: Alignment.Fill
                    leftMargin: Units.du(3); rightMargin: Units.du(3); bottomMargin: Units.du(20)
                    topPadding: Units.du(3); bottomPadding: Units.du(3); leftPadding: Units.du(4); rightPadding: Units.du(4)
                    CardFill { radius: Units.du(5) }
                    QQ.Repeater {
                        model: lp.text.split("\n")
                        Label {
                            required property string modelData
                            objectName: "logLine"
                            text: modelData
                            textStyle: TextStyle.Small
                            color: lp.loaded ? Theme.textPrimary : Theme.textSecondary
                            multiline: true
                            horizontalAlignment: Alignment.Fill
                            bottomMargin: Units.du(1)
                        }
                    }
                }
            }
        }
    }
}
