// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// What WingOS-LSW is, its version, where it lives, what it is built on, and its licence.
Page {
    id: page

    readonly property string website: "https://github.com/LavakumarVeludandi/wingos-lsw"
    property string version
    signal openUpdates()
    signal openLicence()

    QQ.Component.onCompleted: Lsw.call(["ui", "settings"], (code, out) => { if (code === 0) page.version = JSON.parse(out).version })

    titleBar: TitleBar { title: qsTr("About") }

    ScrollView {
        horizontalAlignment: Alignment.Fill
        spaceQuota: 1
        Container {
            horizontalAlignment: Alignment.Fill
            leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)

            Container {
                horizontalAlignment: Alignment.Center
                preferredWidth: Units.du(24); preferredHeight: Units.du(24)
                topMargin: Units.du(4)
                QQ.Image {
                    anchors.fill: parent
                    source: "qrc:/qt/qml/WingOS/Lsw/icon.svg"
                    sourceSize: Qt.size(width * 2, height * 2)
                }
            }
            Label {
                text: "WingOS-LSW"
                textStyle: TextStyle.Title
                bold: true
                horizontalAlignment: Alignment.Center
                topMargin: Units.du(4)
            }
            Label {
                text: page.version !== "" ? qsTr("Version %1").arg(page.version) : " "
                color: Theme.textSecondary
                horizontalAlignment: Alignment.Center
            }
            Label {
                text: qsTr("Windows apps as windows on Linux")
                horizontalAlignment: Alignment.Center
                topMargin: Units.du(3)
            }

            GroupedSection {
                ListRow {
                    iconName: "globe"
                    title: qsTr("Website")
                    accessory: ListRow.Chevron
                    onClicked: Qt.openUrlExternally(page.website)
                }
                ListRow {
                    iconName: "triangle-alert"
                    title: qsTr("Report a problem")
                    accessory: ListRow.Chevron
                    onClicked: Qt.openUrlExternally(page.website + "/issues")
                }
                ListRow {
                    iconName: "download"
                    title: qsTr("Check for updates")
                    accessory: ListRow.Chevron
                    onClicked: page.openUpdates()
                }
                ListRow {
                    iconName: "file-text"
                    title: qsTr("Licence")
                    value: qsTr("GPL 3.0 or later")
                    accessory: ListRow.Chevron
                    onClicked: page.openLicence()
                }
            }
            GroupedSection {
                title: qsTr("Built on")
                ListRow { title: qsTr("Wild OS RDP client"); subtitle: qsTr("The client this one grew from"); subtitleWraps: true }
                ListRow { title: "FreeRDP"; subtitle: qsTr("Remote Desktop, RemoteApp and the camera channel"); subtitleWraps: true }
                ListRow { title: "dockur/windows"; subtitle: qsTr("Windows in a container"); subtitleWraps: true }
                ListRow { title: qsTr("Strata SDK"); subtitle: qsTr("This app's look, with Adwaita Sans and Lucide icons"); subtitleWraps: true }
            }
        }
    }
}
