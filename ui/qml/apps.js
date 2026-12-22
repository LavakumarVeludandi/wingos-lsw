// SPDX-License-Identifier: GPL-3.0-or-later
.pragma library

// The Apps page's tiles. `lsw ui home` lists every machine's apps; the page shows each app once
// (Calculator on two machines is one tile), opening on the default machine when it has it.

// apps: [{ machine, id, name, icon, pinned, tool }]; machines: [{ name, default }].
// Returns [{ name, icon, tool, machine, id, entries }] A–Z; entries: the app on each machine, the default's first.
function group(apps, machines) {
    var order = {}
    machines.forEach(function (m, i) { order[m.name] = m.default ? -1 : i })
    var byName = {}
    apps.forEach(function (app) {
        var key = app.name.toLowerCase()
        if (!byName[key])
            byName[key] = { name: app.name, icon: app.icon || "", tool: app.tool === true, entries: [] }
        byName[key].entries.push(app)
    })
    return Object.keys(byName).map(function (key) {
        var g = byName[key]
        g.entries.sort(function (x, y) { return (order[x.machine] || 0) - (order[y.machine] || 0) })
        var first = g.entries[0]
        g.machine = first.machine
        g.id = first.id
        g.icon = first.icon || g.icon
        return g
    }).sort(function (x, y) { return x.name.toLowerCase().localeCompare(y.name.toLowerCase()) })
}

// [{ letter, apps }] for the list: A–Z under their first letter (accents folded), the rest under #.
function letters(groups) {
    var out = []
    groups.forEach(function (g) {
        var c = g.name.normalize("NFD").charAt(0).toUpperCase()
        var letter = c >= "A" && c <= "Z" ? c : "#"
        if (out.length === 0 || out[out.length - 1].letter !== letter)
            out.push({ letter: letter, apps: [] })
        out[out.length - 1].apps.push(g)
    })
    return out
}

// The pinned apps (names, in the user's order) that some machine still has.
function pinned(names, groups) {
    var byName = {}
    groups.forEach(function (g) { byName[g.name.toLowerCase()] = g })
    return names.map(function (n) { return byName[n.toLowerCase()] }).filter(function (g) { return g !== undefined })
}

// The list with the item at `from` moved to `to`.
function moved(list, from, to) {
    if (from < 0 || from >= list.length || to < 0 || to >= list.length)
        return list.slice()
    var out = list.slice()
    var item = out.splice(from, 1)[0]
    out.splice(to, 0, item)
    return out
}

// openKeys: { "machine/id": true } of the windows open now.
function isOpen(g, openKeys) {
    return g.entries.some(function (e) { return openKeys[e.machine + "/" + e.id] === true })
}
