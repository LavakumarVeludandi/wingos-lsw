# SPDX-License-Identifier: GPL-3.0-or-later
"""The start page: apps used lately, a search over every machine, the machines."""

from gi.repository import Adw, Gtk, Pango

from .core import KIND_LABELS, app_tile, background, escape, heading, icon_image, lsw, machine_status, pc_picture, scrolled, set_state, state_text, tiles

FOUND_AT_MOST = 30


class HomePage(Adw.NavigationPage):
    def __init__(self, window):
        super().__init__(title="Windows Apps", tag="home")
        self.window = window
        self.states = {}
        view = Adw.ToolbarView()
        header = Adw.HeaderBar()
        header.pack_start(Gtk.Button(icon_name="list-add-symbolic", action_name="win.setup", tooltip_text="Add Windows"))
        view.add_top_bar(header)
        self.box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        view.set_content(scrolled(self.box))
        self.set_child(view)
        self.fill()

    def fill(self):
        data = self.window.data
        while (child := self.box.get_first_child()) is not None:
            self.box.remove(child)
        self.states = {}
        if not data["machines"]:
            status = Adw.StatusPage(title="Windows Apps, Right Here on Linux", vexpand=True,
                                    description="Word, Photoshop and the rest open as normal windows. "
                                                "Windows can run on this computer or on another PC.")
            status.set_child(Gtk.Button(label="Set Up Windows", action_name="win.setup", css_classes=["pill", "suggested-action"], halign=Gtk.Align.CENTER))
            picture = pc_picture(220)
            picture.set_margin_top(24)
            self.box.append(picture)
            self.box.append(status)
            return

        self.search = Gtk.SearchEntry(placeholder_text="Search apps" + (" on every machine" if len(data["machines"]) > 1 else ""))
        self.search.connect("search-changed", lambda *_: self.find())
        self.search.connect("activate", lambda *_: self.open_first())
        self.box.append(self.search)
        self.found = Gtk.ListBox(css_classes=["boxed-list"], selection_mode=Gtk.SelectionMode.NONE, visible=False)
        self.nothing = Gtk.Label(label="No app by that name.", css_classes=["dim-label"], visible=False, margin_top=24)
        self.box.append(self.found)
        self.box.append(self.nothing)
        self.rest = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        self.box.append(self.rest)

        several = len(data["machines"]) > 1
        recent = lsw.recent_apps(data)
        if recent:
            self.rest.append(heading("Recently Used"))
            flow = tiles()
            for name, app in recent:
                flow.append(app_tile(self.window, name, app, lsw.label(name, data["machines"][name]) if several else None))
            self.rest.append(flow)
        self.rest.append(heading("Machines"))
        cards = Gtk.FlowBox(selection_mode=Gtk.SelectionMode.NONE, homogeneous=True, min_children_per_line=1, max_children_per_line=2,
                            column_spacing=12, row_spacing=12)
        for name, m in data["machines"].items():
            cards.append(self.card(name, m))
        self.rest.append(cards)
        self.refresh()

    def card(self, name, m):
        row = Gtk.Box(spacing=16)
        picture = pc_picture(96)
        row.append(picture)
        text = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2, valign=Gtk.Align.CENTER, hexpand=True)
        title = Gtk.Label(label=lsw.label(name, m), xalign=0, css_classes=["title-4"], ellipsize=Pango.EllipsizeMode.END)
        kind = Gtk.Label(label=KIND_LABELS[m["kind"]], xalign=0, css_classes=["dim-label"], ellipsize=Pango.EllipsizeMode.END)
        state = Gtk.Label(label="Checking…", xalign=0, css_classes=["state-off"], ellipsize=Pango.EllipsizeMode.END)
        for label in (title, kind, state):
            text.append(label)
        row.append(text)
        card = Gtk.Button(child=row, css_classes=["card", "machine-card"])
        card.connect("clicked", lambda *_: self.window.show_machine(name))
        self.states[name] = (state, picture)
        return card

    def refresh(self):
        for name, m in self.window.data["machines"].items():
            def done(status, error, name=name, m=m):
                if name not in self.states:
                    return
                label, picture = self.states[name]
                text, style = (error, "state-bad") if error else state_text(m, status)
                set_state(label, text, style)
                picture.set_css_classes([] if style == "state-running" else ["pc-off"])
                if status and status["setup"] and status["setup"]["done"]:
                    self.window.reload()  # Just installed.
            background(lambda name=name, m=m: machine_status(name, m), done)

    # ---- search

    def matches(self):
        text = self.search.get_text().strip().lower()
        out = [(name, app) for name, m in self.window.data["machines"].items() for app in m.get("apps", []) if text in app["name"].lower()]
        return sorted(out, key=lambda x: (not x[1]["name"].lower().startswith(text), x[1]["name"].lower()))[:FOUND_AT_MOST]

    def find(self):
        on = bool(self.search.get_text().strip())
        self.rest.set_visible(not on)
        self.found.remove_all()
        found = self.matches() if on else []
        self.found.set_visible(bool(found))
        self.nothing.set_visible(on and not found)
        for name, app in found:
            row = Adw.ActionRow(title=escape(app["name"]), subtitle=escape(lsw.label(name, self.window.data["machines"][name])), activatable=True)
            row.add_prefix(icon_image(app.get("icon")))
            row.connect("activated", lambda *_, name=name, app=app: self.window.open_app(name, app))
            self.found.append(row)

    def open_first(self):
        if self.search.get_text().strip() and (found := self.matches()):
            self.window.open_app(*found[0])
