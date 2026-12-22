// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Window
import Strata

// WingOS-LSW: the Windows apps first, the machines they run on second. In a wide window the sidebar
// (Apps, then the machines) is beside what is open, Apps to begin with; on a phone the sidebar is the
// first page and Apps is open over it. The figures are asked for every few seconds while the window
// is in front.
Window {
    id: window

    width: 1180
    height: 760
    visible: true
    title: "WingOS-LSW"
    color: Theme.pageBackground

    WindowFrame { // the app's own title bar on another desktop: its icon, name and window buttons
    window: window
    iconSource: "qrc:/qt/qml/WingOS/Lsw/icon.svg"

    SplitPane {
        id: split

        property string chosen: ""

        function openMachine(name) {
            chosen = name
            const page = dashboard.createObject(null, { name: name })
            page.removed.connect(() => split.openApps())
            show(page)
        }
        function openApps() {
            chosen = "apps"
            const page = apps.createObject(null)
            page.showMachine.connect(name => split.openMachine(name))
            show(page)
        }
        // Settings, About, Updates or the licences (the app's menu): beside the sidebar, nothing in it chosen.
        function openPage(which) {
            chosen = which
            const page = pages[which].createObject(null)
            if (page.openUpdates) page.openUpdates.connect(() => split.openPage("updates"))
            if (page.openAbout) page.openAbout.connect(() => split.openPage("about"))
            if (page.openLicence) page.openLicence.connect(() => split.openPage("licence"))
            if (page.lookChosen) page.lookChosen.connect(look => window.applyLook(look))
            show(page)
        }
        readonly property var pages: ({ settings: settingsPage, about: aboutPage, updates: updatesPage, licence: licencePage })
        // Something is always open over the sidebar: Apps, until a machine is chosen (or after it is gone).
        function opening() {
            if (chosen === "" || chosen !== "apps" && !pages[chosen] && !Lsw.machines.some(m => m.name === chosen))
                openApps()
        }

        anchors.fill: parent
        sidebar: Component {
            MachinesPage {
                chosen: split.split ? split.chosen : ""
                onOpenMachine: (name) => split.openMachine(name)
                onOpenApps: split.openApps()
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

    Menu {
        settingsAction: SettingsActionItem { onTriggered: split.openPage("settings") }
        actions: [
            ActionItem { title: qsTr("About WingOS-LSW"); icon: "info"; onTriggered: split.openPage("about") },
            ActionItem { title: qsTr("Check for updates"); icon: "download"; onTriggered: split.openPage("updates") },
            ActionItem { title: qsTr("Licence"); icon: "file-text"; onTriggered: split.openPage("licence") }
        ]
    }

    Toast { id: toast; z: 950 }
    }

    Connections {
        target: Lsw
        function onHomeChanged() { split.opening() }
        function onFailed(message) { toast.show(message) }
    }
    Binding {
        target: Lsw
        property: "liveInterval"
        value: window.active ? 3000 : 15000
    }

    // The app's look (Settings): as the desktop, or always light or dark.
    function applyLook(look) {
        if (look === "light")
            Theme.style = Theme.Bright
        else if (look === "dark")
            Theme.style = Theme.Dark
        else
            Theme.followDesktop()
    }
    Component.onCompleted: {
        Lsw.reload()
        Lsw.call(["ui", "settings"], (code, out) => { if (code === 0) applyLook(JSON.parse(out).look) })
    }
}
