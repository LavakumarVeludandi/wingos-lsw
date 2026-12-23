// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// A Windows program or installer opened from Linux (the file manager's "Open With"): which Windows
// to open it in (the default first, chosen unless it can't), whether to copy the files beside it,
// then Open. While it opens: a spinner (Windows starts first if it was shut down). A popup page.
Page {
    id: pp

    property string path
    property var info: null      // `lsw ui program`: the file's name, the guess for its folder, the machines
    property string chosen: ""
    property bool folder: false
    property bool opening: false
    property string problem: ""
    signal done()

    objectName: "programPage"
    titleBar: TitleBar { title: qsTr("Open in Windows") }

    function chosenLabel() {
        const m = info ? info.machines.find(m => m.name === chosen) : null
        return m ? m.label : chosen
    }
    function open() {
        opening = true
        problem = ""
        Lsw.call(["open", path, "-m", chosen].concat(folder ? ["--with-folder"] : []), (code, out, err) => {
            pp.opening = false
            if (code === 0)
                pp.done()
            else
                pp.problem = err !== "" ? err : qsTr("It could not be opened.")
        })
    }

    QQ.Component.onCompleted: Lsw.call(["ui", "program", "--file", path], (code, out) => {
        if (code !== 0) {
            pp.problem = qsTr("Your machines could not be read.")
            return
        }
        pp.info = JSON.parse(out)
        pp.folder = pp.info.several
        const can = pp.info.machines.find(m => m.why === "")
        pp.chosen = can ? can.name : ""
    })

    ScrollView {
        horizontalAlignment: Alignment.Fill
        spaceQuota: 1
        Container {
            horizontalAlignment: Alignment.Fill
            leftPadding: Units.du(3); rightPadding: Units.du(3); topPadding: Units.du(2); bottomPadding: Units.du(6)
            IconSquircle { iconName: "package"; color: Figures.linux; size: Units.du(16); horizontalAlignment: Alignment.Center }
            Label {
                objectName: "programName"
                text: pp.info ? pp.info.file : ""
                textStyle: TextStyle.Title
                multiline: true
                horizontalAlignment: Alignment.Center
                topMargin: Units.du(3)
            }
            Label { // where it is: the whole path, so it is plain which file opens
                objectName: "programFolder"
                text: pp.path.substring(0, pp.path.lastIndexOf("/") + 1)
                textStyle: TextStyle.Small
                color: Theme.textSecondary
                multiline: true
                horizontalAlignment: Alignment.Center
            }
            Label {
                text: qsTr("It can do in Windows what any app there can, also with the folders you share. Open only what you trust.")
                color: Theme.textSecondary
                multiline: true
                horizontalAlignment: Alignment.Fill
                leftMargin: Units.du(4); rightMargin: Units.du(4) // (in line with the rows' text)
                topMargin: Units.du(1)
            }
            GroupedSection {
                objectName: "programMachines"
                visible: pp.info !== null && !pp.opening
                title: qsTr("Open in")
                topMargin: Units.du(3)
                QQ.Repeater {
                    model: pp.info ? pp.info.machines : []
                    ListRow {
                        required property var modelData
                        title: modelData.label
                        subtitle: modelData.why !== "" ? modelData.why : modelData.kind
                        enabled: modelData.why === ""
                        accessory: ListRow.Check
                        checked: pp.chosen === modelData.name
                        onClicked: pp.chosen = modelData.name
                    }
                }
            }
            GroupedSection {
                visible: pp.info !== null && !pp.opening
                ListRow {
                    objectName: "programCopyFolder"
                    title: qsTr("Copy the files beside it too")
                    subtitle: qsTr("For programs that come as several files")
                    accessory: ListRow.Toggle
                    checked: pp.folder
                    onToggled: (on) => pp.folder = on
                }
            }
            Container {
                visible: pp.opening
                horizontalAlignment: Alignment.Fill
                topMargin: Units.du(6)
                ActivityIndicator { running: pp.opening; horizontalAlignment: Alignment.Center }
                Label { text: qsTr("Opening in %1…").arg(pp.chosenLabel()); textStyle: TextStyle.Title; horizontalAlignment: Alignment.Center; topMargin: Units.du(3) }
                Label { text: qsTr("If Windows was shut down, it starts first."); color: Theme.textSecondary; horizontalAlignment: Alignment.Center }
            }
            Label {
                objectName: "programProblem"
                visible: text !== ""
                text: pp.problem
                color: Theme.destructiveText
                multiline: true
                horizontalAlignment: Alignment.Fill
                topMargin: Units.du(3)
            }
            Button {
                objectName: "programOpen"
                visible: !pp.opening
                text: qsTr("Open")
                appearance: ControlAppearance.Primary
                enabled: pp.chosen !== ""
                horizontalAlignment: Alignment.Center
                topMargin: Units.du(4)
                onClicked: pp.open()
            }
        }
    }
}
