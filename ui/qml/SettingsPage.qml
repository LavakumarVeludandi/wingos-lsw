// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// Settings for all of WingOS-LSW (a machine's own are on its page): the default Windows, .exe files,
// the app grid, pausing and how the app looks; what this desktop and each Windows lack; updates,
// About and the licences, a newer release first when one is out. A popup page (Main's): Done closes it.
// `lsw ui settings` reads them, `lsw setting` changes one.
Page {
    id: page

    property var settings: null
    property string newerRelease: ""
    signal done()
    signal openUpdates()
    signal openAbout()
    signal openLicence()

    // (each one, whichever changed: the others are as they were)
    function saveStyle(look) {
        const style = { look: look, material: ["solid", "frosted", "glass"][Theme.material],
                        reduce_transparency: Theme.reduceTransparency ? "on" : "off",
                        increase_contrast: Theme.increaseContrast ? "on" : "off" }
        Object.keys(style).forEach(key => {
            if (!page.settings || String(page.settings[key] === true ? "on" : page.settings[key] === false ? "off" : page.settings[key]) !== style[key])
                page.set(key, style[key])
        })
    }
    function load() {
        Lsw.call(["ui", "settings"], (code, out) => { if (code === 0) page.settings = JSON.parse(out) })
    }
    function set(key, value) {
        Lsw.call(["setting", key, String(value)], () => {
            page.load()
            if (key === "default")
                Lsw.reload()
        })
    }
    QQ.Component.onCompleted: load()

    titleBar: TitleBar { title: qsTr("Settings"); subtitle: qsTr("WingOS-LSW") }
    actions: [
        ActionItem { title: qsTr("Done"); icon: "check"; placement: ActionBarPlacement.Signature; onTriggered: page.done() }
    ]

    ScrollView {
        horizontalAlignment: Alignment.Fill
        spaceQuota: 1
        Container {
            horizontalAlignment: Alignment.Fill
            leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(6)

            GroupedSection {
                objectName: "updateCard"
                visible: page.newerRelease !== ""
                ListRow {
                    iconName: "download"
                    iconColor: Theme.accent
                    title: qsTr("Release %1 is out").arg(page.newerRelease)
                    subtitle: qsTr("See what is new and install it")
                    accessory: ListRow.Chevron
                    onClicked: page.openUpdates()
                }
            }
            GroupedSection {
                title: qsTr("Windows")
                footer: qsTr("Pausing is only for machines with Pause when idle on.")
                ChoiceRow {
                    visible: page.settings !== null && page.settings.machines.length > 1
                    title: qsTr("Default Windows")
                    iconName: "server"
                    options: page.settings ? page.settings.machines.map(m => ({ text: m.label, value: m.name })) : []
                    value: page.settings ? page.settings.default : ""
                    onChosen: (value) => page.set("default", value)
                }
                ListRow {
                    iconName: "file-code"
                    title: qsTr("Open .exe and .msi files")
                    subtitle: qsTr("Instead of Wine or Bottles; off, what opened them before does again")
                    subtitleWraps: true
                    accessory: ListRow.Toggle
                    checked: page.settings !== null && page.settings.programs === true
                    enabled: page.settings !== null && page.settings.programs !== null
                    onToggled: (on) => page.set("programs", on ? "on" : "off")
                }
                ListRow {
                    iconName: "layout-grid"
                    title: qsTr("New apps go to the app grid")
                    subtitle: qsTr("As soon as they are installed in Windows")
                    subtitleWraps: true
                    accessory: ListRow.Toggle
                    checked: page.settings !== null && page.settings.new_apps === true
                    onToggled: (on) => page.set("new_apps", on ? "on" : "off")
                }
                ChoiceRow {
                    title: qsTr("Pause after")
                    iconName: "pause"
                    options: [5, 10, 15, 30, 60, 120, 240].map(n => ({ text: qsTr("%1 minutes with no app open").arg(n), value: n }))
                    value: page.settings ? page.settings.idle_minutes : 10
                    onChosen: (value) => page.set("idle_minutes", value)
                }
            }

            // Style, as in Wing OS Settings (Strata's own section): shown at once, kept by lsw.
            StyleSection {
                objectName: "style"
                followsDesktop: true
                look: page.settings ? page.settings.look : "system"
                onEdited: page.saveStyle(look)
            }

            GroupedSection {
                title: qsTr("This app")
                ListRow {
                    iconName: "shield"
                    title: qsTr("Check for problems")
                    subtitle: qsTr("What this desktop and each Windows lack, and what to do about it")
                    subtitleWraps: true
                    accessory: ListRow.Chevron
                    onClicked: page.navigationPane.push(problems.createObject(null))
                }
                ListRow {
                    iconName: "download"
                    title: qsTr("Check for updates")
                    accessory: ListRow.Chevron
                    onClicked: page.openUpdates()
                }
                ListRow {
                    iconName: "info"
                    title: qsTr("About WingOS-LSW")
                    value: page.settings ? page.settings.version : ""
                    accessory: ListRow.Chevron
                    onClicked: page.openAbout()
                }
                ListRow {
                    iconName: "file-text"
                    title: qsTr("Licence")
                    accessory: ListRow.Chevron
                    onClicked: page.openLicence()
                }
            }
        }
    }

    // ---- what is missing: `lsw ui doctor`, as `lsw doctor` says it
    QQ.Component {
        id: problems
        Page {
            id: pp
            property var parts: null
            property string failed
            QQ.Component.onCompleted: Lsw.call(["ui", "doctor"], (code, out, problem) => {
                if (code === 0)
                    pp.parts = JSON.parse(out)
                else
                    pp.failed = problem !== "" ? problem : qsTr("lsw didn't answer.")
            })
            titleBar: TitleBar { title: qsTr("Check for problems") }
            ActivityIndicator {
                visible: pp.parts === null && pp.failed === ""
                running: visible
                horizontalAlignment: Alignment.Center
                topMargin: Units.du(12)
            }
            EmptyState {
                visible: pp.failed !== ""
                iconName: "triangle-alert"
                title: qsTr("The check failed")
                text: pp.failed
            }
            ScrollView {
                visible: pp.parts !== null
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)
                    QQ.Repeater {
                        model: pp.parts || []
                        GroupedSection {
                            required property var modelData
                            title: modelData.title
                            QQ.Repeater {
                                model: modelData.checks
                                ListRow {
                                    required property var modelData
                                    iconName: modelData.good ? "circle-check" : "triangle-alert"
                                    iconColor: modelData.good ? Figures.processor : modelData.needed ? Theme.destructive : Figures.disk
                                    title: modelData.what
                                    subtitle: modelData.todo
                                    subtitleWraps: true
                                    value: modelData.good ? qsTr("Fine") : modelData.needed ? qsTr("Needed") : qsTr("Missing")
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
