// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// A machine: while it runs, its live graphs (Processor, Memory, Disk, Network), then Open now and its
// apps beside Quick settings; shut down, a card saying so. Its bar: what it can do now (Desktop or
// Connect, Start or Resume, Pause, Shut down), Logs and Settings. Settings and Logs are popup pages.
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
    readonly property bool roomy: width > Units.du(170)
    readonly property var usage: live ? live.usage : ({})
    readonly property int cpus: machine && machine.limits.cpus ? machine.limits.cpus : 0
    readonly property real memoryTotal: usage.memoryTotal ? usage.memoryTotal * 1048576 : machine && machine.limits.memory ? machine.limits.memory * 1073741824 : 0
    readonly property var switches: machine ? machine.switches : ({})

    // What the switches are; the same words as `lsw set`'s.
    readonly property var pages: ({
        sharing: [["isolated", qsTr("Isolate from Linux"), qsTr("Shares nothing but sound; for programs you don't trust")],
                  ["same_folders", qsTr("Same folders as Linux"), qsTr("Windows' Documents, Pictures, Music and Videos become yours here; what is in them moves over")],
                  ["disks", qsTr("Windows' disks in Files"), qsTr("C: and the others while Windows is connected")],
                  ["links_in_linux", qsTr("Open links in Linux"), qsTr("Every link clicked in Windows opens in your browser here; Edge itself stays closed")],
                  ["linux_apps", qsTr("Linux apps in Windows"), qsTr("In its Start menu and its “Open with”")]],
        devices: [["sound", qsTr("Sound"), qsTr("Windows plays through this computer")],
                  ["microphone", qsTr("Microphone"), qsTr("Apps in Windows can record from it")],
                  ["camera", qsTr("Cameras"), qsTr("Apps in Windows can use this computer's cameras")],
                  ["printers", qsTr("Printers"), qsTr("Windows can print to this computer's printers")]],
        behaviour: [["start_at_login", qsTr("Start at login"), qsTr("Windows is ready by the time you open an app")],
                    ["pause_idle", qsTr("Pause when idle"), qsTr("When no Windows app has been open for a while")],
                    ["follow_theme", qsTr("Light or dark as Linux"), qsTr("Windows and its apps switch when your desktop does")],
                    ["tray_icons", qsTr("Windows' tray icons"), qsTr("In this desktop's tray; off, their messages still come")],
                    ["bridge", qsTr("Windows Helper"), qsTr("Needed for new apps in the app grid, drag and drop, links and disks")]]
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
    // Its apps for the grid: the ones used last, then those in the app grid.
    function favourites(most) {
        const out = [], seen = {}
        for (const app of Lsw.recent.filter(a => a.machine === name).concat(apps().filter(a => a.pinned)))
            if (!seen[app.id] && out.length < most) { seen[app.id] = true; out.push(app) }
        return out
    }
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
    function subtitleText() {
        const parts = []
        if (busy !== "")
            parts.push(busy)
        else if (live && live.counters.started && runtime === "running")
            parts.push(qsTr("Running for %1").arg(Figures.duration(live.time ? live.time - live.counters.started : Date.now() / 1000 - live.counters.started)))
        else if (live)
            parts.push(live.text)
        if (live && live.facts.edition)
            parts.push(qsTr("Windows %1").arg(live.facts.edition))
        if (machine)
            parts.push(machine.kind)
        return parts.join(" · ")
    }

    objectName: "dashboard-" + name
    minimumWidth: Units.du(110) // narrower, the machines and it take turns (a phone)
    titleBar: TitleBar { title: dash.machine ? dash.machine.label : dash.name; subtitle: dash.subtitleText() }
    largeTitle: true
    actions: !dash.local ? [desktopAction, logsAction, settingsAction]
             : dash.runtime === "running" ? [desktopAction, pauseAction, stopAction, restartAction, logsAction, settingsAction]
             : dash.runtime === "paused" ? [resumeAction, stopAction, logsAction, settingsAction]
             : [startAction, logsAction, settingsAction]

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
        title: qsTr("Logs"); icon: "file-text"; placement: ActionBarPlacement.Trailing
        onTriggered: popup.show(logsPage)
    }
    property ActionItem settingsAction: ActionItem {
        objectName: "machineSettings"
        title: qsTr("Settings"); icon: "settings"; placement: ActionBarPlacement.Trailing
        onTriggered: popup.show(settingsPage)
    }
    property ActionItem removeAction: DeleteActionItem {
        title: qsTr("Remove…")
        onTriggered: removeAlert.show()
    }

    QQ.Component.onCompleted: load()

    ScrollView {
        horizontalAlignment: Alignment.Fill
        spaceQuota: 1

        Container {
            horizontalAlignment: Alignment.Fill
            leftPadding: Units.du(2); rightPadding: Units.du(2); bottomPadding: Units.du(20)

            // Live: what it uses now, and over the last minutes.
            Container {
                objectName: "graphs"
                visible: dash.on && dash.local
                horizontalAlignment: Alignment.Fill
                topMargin: Units.du(2) // (the page's top line)
                layout: GridLayout { columnCount: dash.roomy ? 4 : 2 }
                Tile {
                    title: qsTr("Processor"); color: Figures.processor
                    value: dash.series.now && dash.cpus ? qsTr("%1 %").arg(Math.round(dash.series.now.cores / dash.cpus * 100)) : "–"
                    detail: dash.cpus ? qsTr("of %1 cores").arg(dash.cpus) : ""
                    values: dash.series.cpu; maximum: dash.cpus
                }
                Tile {
                    title: qsTr("Memory"); color: Figures.memory
                    value: dash.series.now && dash.series.now.memory !== undefined ? Region.formatSize(dash.series.now.memory) : "–"
                    detail: !dash.series.now ? "" : dash.series.now.ownMemory && dash.memoryTotal ? qsTr("of %1").arg(Region.formatSize(dash.memoryTotal))
                                                                       : qsTr("held for it by Linux")
                    values: dash.series.memory; maximum: dash.series.now && dash.series.now.ownMemory ? dash.memoryTotal : 0
                }
                Tile {
                    title: qsTr("Disk"); color: Figures.disk
                    value: dash.series.now ? Figures.rate(dash.series.now.read + dash.series.now.written) : "–"
                    detail: dash.usage.diskTotal ? qsTr("%1 of %2 used").arg(Region.formatSize(dash.usage.disk * 1048576)).arg(Region.formatSize(dash.usage.diskTotal * 1048576)) : ""
                    values: dash.series.disk
                }
                Tile {
                    title: qsTr("Network"); color: Figures.network
                    value: dash.series.now ? Figures.rate(dash.series.now.received) : "–"
                    detail: dash.series.now ? qsTr("down · %1 up").arg(Figures.rate(dash.series.now.sent)) : ""
                    values: dash.series.network
                }
            }

            // Shut down (or another PC that doesn't answer): what it takes, and how to start it.
            Container {
                objectName: "off"
                visible: !dash.on && dash.live !== null
                horizontalAlignment: Alignment.Fill
                leftMargin: Units.du(1); rightMargin: Units.du(1); topMargin: Units.du(2); bottomMargin: Units.du(2)
                background: Theme.cardFill
                cornerRadius: Units.du(4)
                topPadding: Units.du(5); bottomPadding: Units.du(5); leftPadding: Units.du(4); rightPadding: Units.du(4)
                IconSquircle { iconName: "power"; color: Figures.linux; size: Units.du(12); horizontalAlignment: Alignment.Center }
                Label { text: dash.live ? dash.live.text : ""; textStyle: TextStyle.Title; horizontalAlignment: Alignment.Center; topMargin: Units.du(2) }
                Label {
                    text: dash.local ? qsTr("It takes no memory or processor now. Start it, or open one of its apps.")
                                     : qsTr("This PC is started by whoever has it. lsw connects when it answers.")
                    multiline: true; centered: true; color: Theme.textSecondary
                    horizontalAlignment: Alignment.Fill; topMargin: Units.du(1)
                }
            }

            Container {
                horizontalAlignment: Alignment.Fill
                layout: StackLayout { orientation: dash.roomy ? LayoutOrientation.LeftToRight : LayoutOrientation.TopToBottom }

                // What is open, and what to open.
                Container {
                    horizontalAlignment: Alignment.Fill
                    spaceQuota: dash.roomy ? 3 : 0
                    preferredWidth: 0 // side by side: shared 3 to 2, whatever they hold
                    leftPadding: Units.du(1); rightPadding: Units.du(1)
                    GroupedSection {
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
                    GroupedSection {
                        objectName: "apps"
                        title: qsTr("Apps")
                        visible: dash.apps().length > 0
                        Container {
                            id: favourites
                            // As many as fit with their names whole (a name is two lines at most).
                            readonly property int columns: Math.max(3, Math.floor((width - Units.du(2)) / Units.du(26)))
                            horizontalAlignment: Alignment.Fill
                            leftPadding: Units.du(1); rightPadding: Units.du(1); topPadding: Units.du(1)
                            visible: dash.favourites(1).length > 0
                            layout: GridLayout { columnCount: favourites.columns }
                            QQ.Repeater {
                                model: dash.favourites(favourites.columns * (dash.roomy ? 1 : 2))
                                AppTile {
                                    required property var modelData
                                    app: modelData
                                    onClicked: Lsw.openApp(dash.name, modelData.id)
                                }
                            }
                        }
                        ListRow {
                            iconName: "layout-grid"; iconColor: Figures.memory
                            title: qsTr("All apps")
                            value: qsTr("%1, %2 in the app grid").arg(dash.apps().length).arg(dash.apps().filter(a => a.pinned).length)
                            accessory: ListRow.Chevron
                            onClicked: dash.navigationPane.push(appsPage.createObject(null))
                        }
                    }
                }

                // How it is set.
                Container {
                    horizontalAlignment: Alignment.Fill
                    spaceQuota: dash.roomy ? 2 : 0
                    preferredWidth: 0 // side by side: shared 3 to 2, whatever they hold
                    leftPadding: Units.du(1); rightPadding: Units.du(1)
                    GroupedSection {
                        objectName: "quickSettings"
                        visible: dash.machine !== null
                        title: qsTr("Quick settings")
                        QuickSwitch { key: "same_folders"; iconName: "folder"; iconColor: Figures.disk; title: qsTr("Same folders as Linux") }
                        QuickSwitch { key: "links_in_linux"; iconName: "link"; iconColor: "#06B6D4"; title: qsTr("Open links in Linux") }
                        QuickSwitch { key: "microphone"; iconName: "mic"; iconColor: "#E5484D"; title: qsTr("Microphone") }
                        QuickSwitch { key: "pause_idle"; iconName: "pause"; iconColor: Figures.linux; title: qsTr("Pause when idle") }
                    }
                }
            }
        }
    }

    component Tile: GraphTile {
        leftMargin: Units.du(1); rightMargin: Units.du(1); bottomMargin: Units.du(2)
    }
    component QuickSwitch: ListRow {
        property string key
        visible: dash.shown(key)
        accessory: ListRow.Toggle
        checked: dash.switches[key] === true && !dash.locked(key)
        enabled: !dash.locked(key)
        subtitle: dash.locked(key) ? qsTr("Off while isolated from Linux") : ""
        onToggled: (on) => dash.setSwitch(key, on)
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
            titleBar: TitleBar { title: qsTr("Settings"); subtitle: dash.machine ? dash.machine.label : "" }
            property ActionItem doneAction: ActionItem { title: qsTr("Done"); icon: "check"; placement: ActionBarPlacement.Signature; onTriggered: popup.close() }
            actions: [dash.removeAction, doneAction]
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
                    }
                    GroupedSection {
                        objectName: "displayAndInput"
                        title: qsTr("Display and input")
                        footer: qsTr("Windows follows this desktop: change them in its settings.")
                        ListRow { iconName: "monitor"; iconColor: Figures.network; title: qsTr("Scale"); value: qsTr("As each screen") }
                        ListRow { iconName: "keyboard"; iconColor: Figures.linux; title: qsTr("Keyboard layout"); value: qsTr("As this desktop's") }
                    }
                    GroupedSection {
                        title: qsTr("More")
                        objectName: "machineSettingsRows"
                        ListRow {
                            iconName: "chart-area"; iconColor: Figures.processor; title: qsTr("Resources"); value: dash.sizeText()
                            accessory: ListRow.Chevron; onClicked: msp.navigationPane.push(resourcesPage.createObject(null))
                        }
                        ListRow {
                            iconName: "folder-open"; iconColor: Figures.disk; title: qsTr("Sharing"); accessory: ListRow.Chevron
                            onClicked: msp.navigationPane.push(switchesPage.createObject(null, { page: "sharing", title: qsTr("Sharing") }))
                        }
                        ListRow {
                            iconName: "usb"; iconColor: Figures.network; title: qsTr("Devices"); accessory: ListRow.Chevron
                            onClicked: msp.navigationPane.push(switchesPage.createObject(null, { page: "devices", title: qsTr("Devices") }))
                        }
                        ListRow {
                            iconName: "sliders-horizontal"; iconColor: Figures.linux; title: qsTr("Behaviour"); accessory: ListRow.Chevron
                            onClicked: msp.navigationPane.push(switchesPage.createObject(null, { page: "behaviour", title: qsTr("Behaviour") }))
                        }
                        ListRow {
                            iconName: "info"; iconColor: Figures.linux; title: qsTr("About"); accessory: ListRow.Chevron
                            onClicked: msp.navigationPane.push(aboutPage.createObject(null))
                        }
                    }
                }
            }
        }
    }

    QQ.Component {
        id: switchesPage
        Page {
            id: sp
            property string page
            property string title
            titleBar: TitleBar { title: sp.title; subtitle: dash.machine ? dash.machine.label : "" }
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)
                    GroupedSection {
                        footer: sp.page === "sharing" ? qsTr("Changes take effect the next time Windows connects.") : ""
                        QQ.Repeater {
                            model: dash.pages[sp.page] || []
                            ListRow {
                                required property var modelData
                                visible: dash.shown(modelData[0])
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
                    GroupedSection {
                        visible: sp.page === "sharing"
                        title: qsTr("Folders")
                        ListRow {
                            iconName: "folder"; iconColor: Figures.disk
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
                }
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
        id: aboutPage
        Page {
            id: abp
            readonly property var facts: dash.live ? dash.live.facts : ({})
            titleBar: TitleBar { title: qsTr("About"); subtitle: dash.machine ? dash.machine.label : "" }
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)
                    GroupedSection {
                        title: qsTr("Windows")
                        footer: abp.facts.edition ? "" : qsTr("Windows says what it is once it has connected.")
                        ListRow { title: qsTr("Edition"); value: abp.facts.edition || "–" }
                        ListRow { title: qsTr("Version"); value: abp.facts.version ? abp.facts.version + (abp.facts.build ? " (" + abp.facts.build + ")" : "") : "–" }
                        ListRow { title: qsTr("Activated"); value: abp.facts.activated === true ? qsTr("Yes") : abp.facts.activated === false ? qsTr("No") : "–" }
                    }
                    GroupedSection {
                        title: qsTr("This machine")
                        ListRow { title: qsTr("Name"); value: dash.name }
                        ListRow { title: qsTr("Kind"); value: dash.machine ? dash.machine.kind : "" }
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
            actions: [
                ActionItem { title: qsTr("Again"); icon: "refresh-cw"; onTriggered: lp.read() }
            ]
            function read() {
                Lsw.call(["logs", dash.name], (code, out) => { lp.text = out.trim() !== "" ? out : qsTr("Nothing yet.") })
            }
            QQ.Component.onCompleted: read()
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)
                    Label { text: lp.text; textStyle: TextStyle.Small; multiline: true; horizontalAlignment: Alignment.Fill }
                }
            }
        }
    }
}
