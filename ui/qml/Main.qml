// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Window
import QtCore
import Strata

// WingOS-LSW: the Windows apps first, the machines they run on second. In a wide window the sidebar
// (Apps, the machines, this computer's graphs; Add Windows and the gear in its bar) is beside what is
// open, Apps to begin with; in a narrow one the sidebar is the first page and Apps is open over it.
// Settings (Ctrl+,) is a popup page with About, updates and the licences inside; the gear has a dot
// when a newer release is out. The figures are asked for every few seconds while the window is in front.
Window {
    id: window

    width: 1180
    height: 760
    visible: true
    title: "WingOS-LSW"
    color: Theme.pageBackground

    property string newerRelease: "" // a newer WingOS-LSW, when one is out

    WindowFrame { // the app's own title bar on another desktop: its icon, name and window buttons
    window: window
    iconSource: "qrc:/qt/qml/WingOS/Lsw/icon.svg"
    wallpaper: window.wallpapers[Theme.style === Theme.Dark ? 1 : 0]

    SplitPane {
        id: split

        property string chosen: ""

        // Apps and each machine's page are built once and kept: going back to one shows it at once, as it
        // was (a machine's is read again behind it). A machine removed, its page goes.
        property var built: ({})
        keptPages: Object.values(built)
        function keep(key, page) {
            const b = Object.assign({}, built)
            b[key] = page
            built = b
            return page
        }
        function forget(key) {
            const b = Object.assign({}, built)
            delete b[key]
            built = b
        }
        function wire(name, page) {
            page.removed.connect(() => { split.forget("m:" + name); split.openApps() })
            return keep("m:" + name, page)
        }
        function machinePage(name) {
            return built["m:" + name] || wire(name, dashboard.createObject(null, { name: name }))
        }
        function openMachine(name) {
            chosen = name
            const page = machinePage(name)
            show(page)
            page.load()
            return page
        }
        function openApps() {
            chosen = "apps"
            let page = built.apps
            if (!page) {
                page = keep("apps", apps.createObject(null))
                page.showMachine.connect(name => split.openMachine(name))
                page.addWindows.connect(() => split.openPage("setup"))
            }
            show(page)
        }
        // After the first page shows: the machines' pages, one at a time in the background, so opening
        // one never waits for it to be built.
        property bool building: false
        function buildAhead() {
            if (building)
                return
            for (const m of Lsw.machines) {
                if (built["m:" + m.name])
                    continue
                building = true
                const inc = dashboard.incubateObject(null, { name: m.name }, Qt.Asynchronous)
                const done = () => { split.building = false; if (!built["m:" + m.name]) wire(m.name, inc.object); else inc.object.destroy(); Qt.callLater(split.buildAhead) }
                if (inc.status === Component.Ready) done()
                else inc.onStatusChanged = (status) => { if (status === Component.Ready) done(); else if (status === Component.Error) split.building = false }
                return
            }
        }
        // A page of the sidebar's own: Add Windows.
        function openPage(which) {
            chosen = which
            const page = pages[which].createObject(null)
            page.added.connect(name => { Lsw.reload(); split.openMachine(name) })
            show(page)
        }
        readonly property var pages: ({ setup: setupPage })
        // Something is always open over the sidebar: Apps, until a machine is chosen (or after it is gone).
        property string asked: "" // a machine asked for before the machines were read (the tray's menu)
        function opening() {
            if (asked !== "" && Lsw.machines.some(m => m.name === asked)) {
                const name = asked
                asked = ""
                openMachine(name)
                return
            }
            if (chosen === "" || chosen !== "apps" && !pages[chosen] && !Lsw.machines.some(m => m.name === chosen))
                openApps()
        }

        anchors.fill: parent
        // Narrower than the sidebar's names and a page need side by side: one column (a phone's way).
        // (its bar's "WingOS-LSW", + and the gear whole: never "WingO…")
        sidebarMinWidth: Units.du(76)
        sidebarMaxWidth: Units.du(120)
        // How wide its edge was dragged, kept for the next time.
        sidebarPreferredWidth: layout.sidebarWidth
        onSidebarPreferredWidthChanged: layout.sidebarWidth = sidebarPreferredWidth
        Settings {
            id: layout
            location: StandardPaths.writableLocation(StandardPaths.GenericConfigLocation) + "/lsw/ui.ini"
            category: "window"
            property real sidebarWidth: -1
        }
        sidebar: Component {
            MachinesPage {
                chosen: split.folded ? "" : split.chosen // (a phone's list chooses nothing: it opens)
                onOpenMachine: (name) => split.openMachine(name)
                onOpenApps: split.openApps()
                onOpenPage: (which) => split.openPage(which)
                onMachineAction: (name, what) => split.openMachine(name).ask(what)
            }
        }

        Connections {
            target: split.pane
            function onPopTransitionEnded(page) { if (page !== split.sidebarPage) page.destroy() }
        }
    }

    Component {
        id: dashboard
        DashboardPage {}
    }
    Component {
        id: apps
        AppsPage {}
    }
    Component { id: settingsPage; SettingsPage {} }
    Component { id: aboutPage; AboutPage {} }
    Component { id: updatesPage; UpdatesPage {} }
    Component { id: licencePage; LicencePage {} }
    Component { id: setupPage; SetupPage {} }
    Component { id: programPage; ProgramPage {} }
    Popup { id: programPopup }

    // The app's Settings: a popup page; About, updates and the licences go over it inside.
    Popup { id: settingsPopup }
    // The app's menu: its Settings is the gear in the sidebar's bar (a phone's menu has it too).
    Menu {
        settingsAction: SettingsActionItem {
            objectName: "appSettings"
            badge: window.newerRelease !== ""
            onTriggered: window.openSettings()
        }
    }
    Shortcut { sequences: ["Ctrl+,"]; onActivated: window.openSettings() }

    Toast { id: toast; z: 950; x: (parent.width - width) / 2; y: parent.height - height - Units.du(10) } // (the frame lays nothing out: placed by hand, low in the middle)
    }

    // Opened with a machine's name (the tray's menu) or a Windows program (the file manager), now
    // or again while it runs.
    function handleLaunch(args) {
        if (args.length === 0)
            return
        const a = args[0]
        if (/\.(exe|msi)$/i.test(a) || a.indexOf("/") >= 0) {
            const page = programPopup.show(programPage, { path: a.startsWith("file://") ? decodeURIComponent(a.slice(7)) : a })
            page.done.connect(() => programPopup.close())
        } else {
            split.asked = a
            if (Lsw.loaded)
                split.opening()
        }
    }
    Connections {
        target: Launch
        function onAsked(args) {
            window.show()
            window.raise()
            window.requestActivate()
            window.handleLaunch(args)
        }
    }

    Connections {
        target: Lsw
        function onHomeChanged() { split.opening(); Qt.callLater(split.buildAhead) }
        function onFailed(message) { toast.show(message) }
    }
    Binding {
        target: Lsw
        property: "liveInterval"
        value: window.active ? 3000 : 15000
    }

    // (the app's Settings popup)
    function openSettings() {
        const page = settingsPopup.show(settingsPage, { newerRelease: window.newerRelease })
        page.openUpdates.connect(() => settingsPopup.pane.push(updatesPage.createObject(null)))
        page.openAbout.connect(() => settingsPopup.pane.push(aboutPage.createObject(null)))
        page.openLicence.connect(() => settingsPopup.pane.push(licencePage.createObject(null)))
        page.done.connect(() => settingsPopup.close())
    }
    // The app's style (Settings › Style, which changes it at once): dark or light as the desktop or
    // always one, legibility; and the desktop's pictures, for the window to be layered over.
    function applyStyle(saved) {
        if (saved.look === "light")
            Theme.style = Theme.Bright
        else if (saved.look === "dark")
            Theme.style = Theme.Dark
        else
            Theme.followDesktop()
        Theme.reduceTransparency = saved.reduce_transparency === true
        Theme.increaseContrast = saved.increase_contrast === true
        window.wallpapers = saved.wallpapers || ["", ""]
    }
    property var wallpapers: ["", ""] // light, dark
    Component.onCompleted: {
        Lsw.reload()
        handleLaunch(Launch.arguments)
        Lsw.call(["ui", "settings"], (code, out) => { if (code === 0) applyStyle(JSON.parse(out)) })
        // (once a start: whether a newer release is out, for the gear's dot)
        Lsw.call(["ui", "update"], (code, out) => {
            const found = code === 0 ? JSON.parse(out) : null
            window.newerRelease = found && found.newer ? found.newer : ""
        })
    }
}
