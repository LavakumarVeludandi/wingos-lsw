// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// Whether a newer WingOS-LSW is out (`lsw ui update` asks GitHub), and installing it (`lsw update`:
// checked against its release's checksums; the desktop asks for the administrator's password).
Page {
    id: page

    property var found: null   // { release, newer }
    property string failed
    property string installing: ""  // "", "now", "done"

    function check() {
        found = null
        failed = ""
        Lsw.call(["ui", "update"], (code, out, problem) => {
            if (code === 0)
                page.found = JSON.parse(out)
            else
                page.failed = problem !== "" ? problem : qsTr("lsw didn't answer.")
        })
    }
    function install() {
        installing = "now"
        Lsw.call(["update"], (code, out, problem) => {
            page.installing = code === 0 ? "done" : ""
            if (code !== 0)
                page.failed = problem !== "" ? problem : qsTr("The update wasn't installed.")
        })
    }
    QQ.Component.onCompleted: check()

    titleBar: TitleBar { title: qsTr("Updates") }

    Container {
        horizontalAlignment: Alignment.Fill
        leftPadding: Units.du(3); rightPadding: Units.du(3)
        topPadding: Units.du(10)

        ActivityIndicator {
            visible: (page.found === null && page.failed === "") || page.installing === "now"
            running: visible
            horizontalAlignment: Alignment.Center
        }
        EmptyState {
            visible: page.installing === "" && (page.failed !== "" || page.found !== null)
            iconName: page.failed !== "" ? "triangle-alert" : page.found && page.found.newer ? "download" : "circle-check"
            title: page.failed !== "" ? qsTr("Couldn't check")
                 : page.found && page.found.newer ? qsTr("Release %1 is out").arg(page.found.newer)
                 : qsTr("Up to date")
            text: page.failed !== "" ? page.failed
                : page.found ? qsTr("This is release %1.").arg(page.found.release) : ""
            buttonText: page.failed !== "" ? qsTr("Try again") : page.found && page.found.newer ? qsTr("Install") : ""
            onButtonClicked: page.failed !== "" ? page.check() : page.install()
        }
        EmptyState {
            visible: page.installing === "done"
            iconName: "circle-check"
            title: qsTr("Installed")
            text: qsTr("Close WingOS-LSW and open it again to use the new release.")
        }
    }
}
