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
        // Something is always open over the sidebar: Apps, until a machine is chosen (or after it is gone).
        function opening() {
            if (chosen === "" || chosen !== "apps" && !Lsw.machines.some(m => m.name === chosen))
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

    Menu {
        settingsAction: SettingsActionItem { onTriggered: Lsw.openSettings() }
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

    Component.onCompleted: Lsw.reload()
}
