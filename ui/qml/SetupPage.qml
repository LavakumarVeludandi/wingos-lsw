// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// Add Windows: on this computer (lsw downloads and installs it), on another PC, or one that is here
// already (a container or virtual machine lsw found, the user's WinApps). `lsw ui setup` says what this
// computer has; `lsw install`, `lsw add` and `lsw adopt-winapps` do it. A password goes to lsw on its
// stdin, never on its command line.
Page {
    id: page

    property var setup: null
    property string failed
    signal added(string name)

    function load() {
        Lsw.call(["ui", "setup"], (code, out, problem) => {
            if (code === 0)
                page.setup = JSON.parse(out)
            else
                page.failed = problem !== "" ? problem : qsTr("lsw didn't answer.")
        })
    }
    QQ.Component.onCompleted: load()

    titleBar: TitleBar { title: qsTr("Add Windows") }

    ScrollView {
        horizontalAlignment: Alignment.Fill
        spaceQuota: 1
        Container {
            horizontalAlignment: Alignment.Fill
            leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)

            GroupedSection {
                title: qsTr("Where should Windows run?")
                footer: qsTr("Word, Photoshop and the rest then open as normal windows here.")
                ListRow {
                    objectName: "onThisComputer"
                    iconName: "server"; iconColor: Figures.memory
                    title: qsTr("On this computer")
                    subtitle: qsTr("Downloaded from Microsoft, installed and set up for you")
                    subtitleWraps: true
                    accessory: ListRow.Chevron
                    onClicked: page.navigationPane.push(installPage.createObject(null))
                }
                ListRow {
                    objectName: "onAnotherPc"
                    iconName: "network"; iconColor: Figures.network
                    title: qsTr("On another PC")
                    subtitle: qsTr("An office PC, a server or a PC at home, over the network")
                    subtitleWraps: true
                    accessory: ListRow.Chevron
                    onClicked: page.navigationPane.push(connectPage.createObject(null, { kind: "remote" }))
                }
            }
            GroupedSection {
                title: qsTr("Windows you already have here")
                footer: page.failed !== "" ? qsTr("lsw can't look at this computer: %1").arg(page.failed) : ""
                ListRow {
                    visible: page.setup === null && page.failed === ""
                    title: qsTr("Looking for containers and virtual machines…")
                }
                ListRow {
                    visible: page.setup !== null && page.setup.winapps
                    iconName: "layout-grid"; iconColor: Figures.processor
                    title: qsTr("My WinApps setup")
                    subtitle: qsTr("Uses its Windows, account and apps as they are")
                    accessory: ListRow.Chevron
                    onClicked: Lsw.call(["adopt-winapps"], (code) => { if (code === 0) page.added("windows") })
                }
                QQ.Repeater {
                    model: page.setup ? page.setup.found : []
                    ListRow {
                        required property var modelData
                        iconName: "server"; iconColor: Figures.linux
                        title: modelData.container || modelData.vm
                        subtitle: ({ docker: qsTr("Docker container"), podman: qsTr("Podman container"), libvirt: qsTr("Virtual machine") })[modelData.kind]
                        accessory: ListRow.Chevron
                        onClicked: page.navigationPane.push(connectPage.createObject(null, { kind: modelData.kind, known: modelData }))
                    }
                }
                ListRow {
                    iconName: "plus"; iconColor: Figures.linux
                    title: qsTr("Another container or virtual machine")
                    subtitle: qsTr("Enter its details yourself")
                    accessory: ListRow.Chevron
                    onClicked: page.navigationPane.push(connectPage.createObject(null, { kind: "docker" }))
                }
            }
        }
    }

    // What a step says as it works, or went wrong.
    component Said: Label {
        property bool bad: false
        visible: text !== ""
        multiline: true
        horizontalAlignment: Alignment.Fill
        color: bad ? Theme.destructive : Theme.textSecondary
        leftMargin: Units.du(4); rightMargin: Units.du(4); topMargin: Units.du(3)
    }

    // ---- on this computer: how it runs, how much it may use, its name and account
    QQ.Component {
        id: installPage
        Page {
            id: ip
            readonly property var ways: [
                { kind: "podman", title: qsTr("Podman container"), text: qsTr("Light, and needs no administrator") },
                { kind: "docker", title: qsTr("Docker container"), text: qsTr("The same, for computers that use Docker already") },
                { kind: "libvirt", title: qsTr("Virtual machine"), text: qsTr("A full PC of its own, with Secure Boot and TPM") }
            ]
            property var reasons: page.setup ? page.setup.ways : ({})
            property string kind: ways.map(w => w.kind).find(k => reasons[k] === "") || ""
            property bool working: false
            property string said
            property bool bad: false
            readonly property var d: page.setup ? page.setup.defaults : ({ memory: 8, cpus: 4, disk: 128 })
            property int memory: Math.min(d.memory, page.setup ? page.setup.memoryTotal : 8)
            property int cpus: Math.min(d.cpus, page.setup ? page.setup.cores : 4)
            property int disk: d.disk
            property string version: "11"

            function look() {
                Lsw.call(["ui", "setup"], (code, out) => { if (code === 0) ip.reasons = JSON.parse(out).ways })
            }
            function install() {
                const args = ["install", name.text.trim(), "--using", kind, "--version", kind === "libvirt" ? "11" : version,
                              "--user", user.text.trim() || "lsw", "--memory", String(memory), "--cpus", String(cpus), "--disk", String(disk), "--no-wait"]
                if (password.text !== "")
                    args.push("--password-stdin")
                working = true; bad = false
                said = qsTr("Getting ready… The download takes a while; it goes on if you close this.")
                Lsw.call(args, (code, out, problem) => {
                    working = false
                    if (code === 0)
                        page.added(name.text.trim())
                    else { bad = true; said = problem.split("\n").pop().replace(/^lsw: /, "") }
                }, password.text !== "" ? password.text + "\n" : "")
            }

            titleBar: TitleBar { title: qsTr("On this computer") }
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    enabled: !ip.working
                    leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)

                    GroupedSection {
                        title: qsTr("How should it run?")
                        footer: qsTr("All of them give you the same apps.")
                        QQ.Repeater {
                            model: ip.ways
                            ListRow {
                                required property var modelData
                                readonly property string reason: ip.reasons[modelData.kind] === undefined ? qsTr("Checking…") : ip.reasons[modelData.kind]
                                objectName: "way-" + modelData.kind
                                iconName: modelData.kind === "libvirt" ? "monitor-play" : "server"
                                iconColor: reason === "" ? Figures.processor : Figures.linux
                                title: modelData.title
                                subtitle: reason === "" ? modelData.text : reason
                                subtitleWraps: true
                                accessory: ListRow.Check
                                checked: ip.kind === modelData.kind
                                enabled: reason === ""
                                onClicked: ip.kind = modelData.kind
                            }
                        }
                    }
                    // What a way lacks can be installed (Docker is the user's own: it runs as administrator).
                    QQ.Repeater {
                        model: ip.ways.filter(w => w.kind !== "docker" && (ip.reasons[w.kind] || "").indexOf("not installed") >= 0)
                        Button {
                            required property var modelData
                            text: qsTr("Install what %1 needs").arg(modelData.title)
                            topMargin: Units.du(2); leftMargin: Units.du(1)
                            onClicked: {
                                enabled = false
                                Lsw.call(["install-tools", modelData.kind], () => ip.look())
                            }
                        }
                    }

                    GroupedSection {
                        title: qsTr("How much may it use?")
                        footer: qsTr("Chosen for this computer. The disk takes only the space Windows fills.")
                        ChoiceRow {
                            title: qsTr("Memory"); iconName: "memory-stick"
                            options: [4, 6, 8, 12, 16, 24, 32, 48, 64].filter(n => n <= Math.max(4, page.setup ? page.setup.memoryTotal : 8))
                                         .map(n => ({ text: qsTr("%1 GB").arg(n), value: n }))
                            value: ip.memory
                            onChosen: (value) => ip.memory = value
                        }
                        ChoiceRow {
                            title: qsTr("Processor cores"); iconName: "zap"
                            options: [1, 2, 4, 6, 8, 12, 16, 24, 32].filter(n => n <= (page.setup ? page.setup.cores : 4))
                                         .map(n => ({ text: String(n), value: n }))
                            value: ip.cpus
                            onChosen: (value) => ip.cpus = value
                        }
                        ChoiceRow {
                            title: qsTr("Disk at most"); iconName: "hard-drive"
                            options: [64, 128, 256, 512, 1024].map(n => ({ text: qsTr("%1 GB").arg(n), value: n }))
                            value: ip.disk
                            onChosen: (value) => ip.disk = value
                        }
                    }
                    Said {
                        visible: page.setup !== null && ip.memory + 2 > page.setup.memoryFree
                        bad: true
                        text: page.setup ? qsTr("Only %1 GB are free right now. Close some programs first, or give Windows less: when memory runs out, Linux ends programs.").arg(Math.round(page.setup.memoryFree)) : ""
                    }

                    GroupedSection {
                        title: qsTr("Windows")
                        footer: qsTr("It runs without a licence at first. Enter yours in Windows once it is ready. An empty password: a random one, kept in the keyring.")
                        ChoiceRow {
                            title: qsTr("Version"); iconName: "monitor-play"
                            enabled: ip.kind !== "libvirt"
                            options: page.setup ? Object.keys(page.setup.versions).map(k => ({ text: page.setup.versions[k], value: k })) : []
                            value: ip.kind === "libvirt" ? "11" : ip.version
                            onChosen: (value) => ip.version = value
                        }
                        TextField { id: name; objectName: "installName"; title: qsTr("Name here"); hintText: "windows2"; text: page.setup ? page.setup.name : "windows" }
                        TextField { id: user; title: qsTr("User in Windows"); hintText: "lsw"; text: "lsw" }
                        TextField { id: password; title: qsTr("Password"); hintText: qsTr("A random one"); purpose: TextPurpose.Password }
                    }
                    Said { text: ip.said; bad: ip.bad }
                    Button {
                        objectName: "installButton"
                        appearance: ControlAppearance.Primary
                        text: ip.working ? qsTr("Installing…") : qsTr("Install Windows")
                        enabled: ip.kind !== "" && name.text.trim() !== "" && !ip.working
                        horizontalAlignment: Alignment.Center
                        topMargin: Units.du(4)
                        onClicked: ip.install()
                    }
                }
            }
        }
    }

    // ---- one that exists: on another PC, or a container or virtual machine here
    QQ.Component {
        id: connectPage
        Page {
            id: cp
            property string kind: "docker"
            property var known: ({})
            readonly property bool remote: kind === "remote"
            property bool unanswered: false
            property bool working: false
            property string said
            property bool bad: false
            property bool share: false

            function add() {
                const args = ["add", name.text.trim(), "--kind", kind, "--host", host.text.trim() || "127.0.0.1", "--port", port.text.trim() || "3389",
                              "--user", user.text.trim(), "--password-stdin"]
                if (domain.text.trim() !== "") args.push("--domain", domain.text.trim())
                if (kind === "docker" || kind === "podman") args.push("--container", container.text.trim())
                if (kind === "libvirt") args.push("--vm", vm.text.trim(), "--uri", known.uri || "qemu:///system")
                if (share) args.push("--share-home")
                working = true; bad = false; said = ""
                Lsw.call(args, (code, out, problem) => {
                    working = false
                    if (code === 0)
                        page.added(name.text.trim())
                    else { bad = true; said = problem.split("\n").pop().replace(/^lsw: /, "") }
                }, password.text + "\n")
            }
            // Another PC is asked first: it may be off, or its setup file not run yet. Said once, then it's theirs.
            function go() {
                if (!remote || unanswered)
                    return add()
                working = true; said = qsTr("Asking %1…").arg(host.text.trim())
                Lsw.call(["ui", "answers", "--host", host.text.trim(), "--port", port.text.trim() || "3389"], (code, out) => {
                    working = false
                    if (code === 0 && JSON.parse(out).open)
                        return add()
                    unanswered = true; bad = true
                    said = qsTr("No Remote Desktop answers at %1:%2. Is the PC on, and has the setup file run there?").arg(host.text.trim()).arg(port.text.trim() || "3389")
                })
            }

            titleBar: TitleBar { title: cp.remote ? qsTr("Another PC") : qsTr("A Windows you have") }
            ScrollView {
                horizontalAlignment: Alignment.Fill
                spaceQuota: 1
                Container {
                    horizontalAlignment: Alignment.Fill
                    enabled: !cp.working
                    leftPadding: Units.du(3); rightPadding: Units.du(3); bottomPadding: Units.du(20)

                    GroupedSection {
                        visible: cp.remote
                        title: qsTr("Prepare that PC")
                        footer: qsTr("It needs Windows Pro, Enterprise, Education or Server.")
                        ListRow {
                            iconName: "download"; iconColor: Figures.memory
                            title: qsTr("Save the setup file")
                            subtitle: qsTr("Copy it to that PC and run it there once, as administrator. It turns on what is needed and shows the PC's address.")
                            subtitleWraps: true
                            onClicked: Lsw.call(["setup-script", "--save"], (code, out) => {
                                if (code === 0) { cp.bad = false; cp.said = qsTr("Saved as %1.").arg(out.trim()) }
                            })
                        }
                    }
                    GroupedSection {
                        title: cp.remote ? qsTr("Its address") : qsTr("Where it runs")
                        footer: cp.remote ? "" : qsTr("Containers and virtual machines start when an app opens.")
                        ChoiceRow {
                            visible: !cp.remote
                            title: qsTr("Kind"); iconName: "server"
                            options: [{ text: qsTr("Docker container"), value: "docker" }, { text: qsTr("Podman container"), value: "podman" },
                                      { text: qsTr("Virtual machine"), value: "libvirt" }]
                            value: cp.kind
                            onChosen: (value) => cp.kind = value
                        }
                        TextField { id: container; visible: cp.kind === "docker" || cp.kind === "podman"; title: qsTr("Container"); hintText: "WinApps"; text: cp.known.container || "" }
                        TextField { id: vm; visible: cp.kind === "libvirt"; title: qsTr("Virtual machine"); hintText: "win11"; text: cp.known.vm || "" }
                        TextField { id: host; objectName: "connectHost"; title: qsTr("Address"); hintText: "192.168.1.20"; text: cp.remote ? "" : cp.known.host || "127.0.0.1" }
                        TextField { id: port; title: qsTr("Port"); hintText: "3389"; purpose: TextPurpose.Number; text: String(cp.known.port || 3389) }
                        TextField {
                            id: name
                            objectName: "connectName"
                            title: qsTr("Name here"); hintText: qsTr("office, work-pc")
                            text: (cp.known.container || cp.known.vm || "").toLowerCase().replace(/[^a-z0-9-]+/g, "-").slice(0, 32)
                        }
                    }
                    GroupedSection {
                        title: qsTr("Your account there")
                        footer: qsTr("The password is kept in the keyring.")
                        TextField { id: user; title: qsTr("User name"); hintText: "Docker"; text: cp.known.user || "" }
                        TextField { id: password; title: qsTr("Password"); purpose: TextPurpose.Password }
                        TextField { id: domain; title: qsTr("Domain"); hintText: qsTr("If it has one") }
                        ListRow {
                            iconName: "folder"; iconColor: Figures.disk
                            title: qsTr("Share my home folder")
                            subtitle: qsTr("Windows can read and change everything in it, keys included. Only for machines you trust.")
                            subtitleWraps: true
                            accessory: ListRow.Toggle
                            checked: cp.share
                            onToggled: (on) => cp.share = on
                        }
                    }
                    Said { text: cp.said; bad: cp.bad }
                    Button {
                        objectName: "connectButton"
                        appearance: ControlAppearance.Primary
                        text: cp.unanswered ? qsTr("Add anyway") : cp.remote ? qsTr("Connect") : qsTr("Add")
                        enabled: !cp.working && name.text.trim() !== "" && user.text.trim() !== "" && (!cp.remote || host.text.trim() !== "")
                        horizontalAlignment: Alignment.Center
                        topMargin: Units.du(4)
                        onClicked: cp.go()
                    }
                }
            }
        }
    }
}
