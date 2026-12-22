// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick as QQ
import Strata

// A popup page (the app's Settings, a machine's, its logs): on a desktop a page in the middle of the
// dimmed window, on a phone a sheet. show(component, properties) opens it with a new page of that
// component (and returns it); what the page pushes (About, a section) goes over it inside, and Close shuts it all.
Sheet {
    id: popup

    readonly property alias pane: nav

    function show(component, properties) {
        const page = component.createObject(null, properties || {})
        page.showClose = true
        page.closeRequested.connect(() => popup.close())
        const before = nav.stack.slice()
        nav.replaceAll(page)
        before.forEach(p => p.destroy())
        open()
        return page
    }

    NavigationPane {
        id: nav
        columns: false // one page at a time: a popup is too narrow for two
        horizontalAlignment: Alignment.Fill
        verticalAlignment: Alignment.Fill
        onPopTransitionEnded: (page) => page.destroy()
    }
}
