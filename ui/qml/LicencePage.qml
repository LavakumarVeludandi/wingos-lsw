// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// The licences, as `lsw ui licence` reads them from where the package put them: WingOS-LSW's own (GPL),
// its notices and the Strata linking exception, then those of the parts it ships. A list of their
// names; one opens its whole text.
Page {
    id: page

    property var licences: null
    property string failed

    QQ.Component.onCompleted: Lsw.call(["ui", "licence"], (code, out, problem) => {
        if (code === 0)
            page.licences = JSON.parse(out)
        else
            page.failed = problem !== "" ? problem : qsTr("lsw didn't answer.")
    })

    titleBar: TitleBar { title: qsTr("Licence") }

    EmptyState {
        visible: page.failed !== ""
        iconName: "triangle-alert"
        title: qsTr("No licence files")
        text: page.failed
    }
    ScrollView {
        horizontalAlignment: Alignment.Fill
        spaceQuota: 1
        Container {
            horizontalAlignment: Alignment.Fill
            leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)
            Label {
                text: qsTr("WingOS-LSW is free software: you can share it and change it under the GNU General Public License, version 3 or later. It comes with no warranty.")
                multiline: true
                color: Theme.textSecondary
                horizontalAlignment: Alignment.Fill
                leftMargin: Units.du(4); rightMargin: Units.du(4); topMargin: Units.du(2)
            }
            GroupedSection {
                QQ.Repeater {
                    model: page.licences || []
                    ListRow {
                        required property var modelData
                        iconName: "file-text"
                        title: modelData.title
                        accessory: ListRow.Chevron
                        onClicked: page.navigationPane.push(text.createObject(null, { title: modelData.title, body: modelData.text }))
                    }
                }
            }
        }
    }

    QQ.Component {
        id: text
        Page {
            id: tp
            property string title
            property string body
            titleBar: TitleBar { title: tp.title }
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(7); rightPadding: Units.du(7); topPadding: Units.du(3); bottomPadding: Units.du(20)
                    Label {
                        objectName: "licenceText"
                        text: tp.body
                        multiline: true
                        textStyle: TextStyle.Small
                        horizontalAlignment: Alignment.Fill
                    }
                }
            }
        }
    }
}
