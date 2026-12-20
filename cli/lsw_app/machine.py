# SPDX-License-Identifier: GPL-3.0-or-later
"""One machine: a sidebar of pages, as in Windows' Settings."""

import collections
import os
import shlex
import time

from gi.repository import Adw, Gio, GLib, GObject, Gtk, Pango

from .core import (Graph, KIND_LABELS, LOCAL_ONLY, OVERRULED, SWITCH_PAGES, app_menu, app_tile, ask, background, escape, heading, icon_image,
                   lsw, machine_status, pc_picture, scrolled, set_state, size_text, state_text, tiles, when)

PAGES = (("overview", "Overview", "go-home-symbolic"), ("apps", "Apps", "view-app-grid-symbolic"),
         ("resources", "Resources", "power-profile-performance-symbolic"),
         ("sharing", "Sharing", "folder-publicshare-symbolic"), ("devices", "Devices", "audio-speakers-symbolic"),
         ("behaviour", "Behaviour", "preferences-system-symbolic"), ("about", "About", "help-about-symbolic"))
PINNED_AT_MOST = 24
GRAPH_POINTS = 60


class MachineView(Adw.NavigationPage):
    def __init__(self, window, name, page="overview"):
        self.window, self.name = window, name
        self.m = window.data["machines"][name]
        super().__init__(title=lsw.label(name, self.m), tag="machine")
        self.status = None
        self.busy = False
        self.found_apps = False
        self.download = None
        self.cpu = collections.deque(maxlen=GRAPH_POINTS)
        self.cpu_time = 0

        self.split = Adw.NavigationSplitView(min_sidebar_width=210, max_sidebar_width=260)
        sidebar = Adw.ToolbarView()
        sidebar.add_top_bar(Adw.HeaderBar(show_title=False))  # Its back button leads to the start page.
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        who = Gtk.Box(spacing=10, margin_start=14, margin_end=12, margin_bottom=10)
        self.small_picture = pc_picture(56)
        who.append(self.small_picture)
        names = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, valign=Gtk.Align.CENTER, hexpand=True)
        self.side_name = Gtk.Label(label=self.get_title(), xalign=0, css_classes=["heading"], ellipsize=Pango.EllipsizeMode.END)
        self.side_state = Gtk.Label(label="Checking…", xalign=0, css_classes=["caption", "state-off"], ellipsize=Pango.EllipsizeMode.END)
        names.append(self.side_name)
        names.append(self.side_state)
        who.append(names)
        box.append(who)
        self.list = Gtk.ListBox(css_classes=["navigation-sidebar"])
        for key, title, icon in PAGES:
            line = Gtk.Box(spacing=12, margin_top=6, margin_bottom=6)
            line.append(Gtk.Image(icon_name=icon))
            line.append(Gtk.Label(label=title, xalign=0))
            row = Gtk.ListBoxRow(child=line)
            row.key = key
            self.list.append(row)
        box.append(self.list)
        sidebar.set_content(Gtk.ScrolledWindow(child=box, vexpand=True, hscrollbar_policy=Gtk.PolicyType.NEVER))
        self.split.set_sidebar(Adw.NavigationPage(title=self.get_title(), child=sidebar))
        self.set_child(self.split)
        window.follow_width(self.split)

        self.page = None
        self.list.connect("row-selected", lambda _, row: row and self.show(row.key))
        # On a narrow window a chosen page comes forward; tapping it again does too.
        self.list.connect("row-activated", lambda *_: self.content_in_front())
        self.split.connect("notify::collapsed", lambda *_: self.content_in_front())
        keys = [k for k, _, _ in PAGES]
        self.list.select_row(self.list.get_row_at_index(keys.index(page) if page in keys else 0))
        self.content_in_front()
        self.refresh()

    def content_in_front(self):
        """Only where there is no room for both: beside the list it would take a press of Back to undo, with nothing to see."""
        self.split.set_show_content(self.split.get_collapsed())

    # ---- pages

    def show(self, key):
        self.page = key
        self.state_label = self.progress = self.care = None
        self.meters = {}
        content = getattr(self, f"{key}_page")()
        view = Adw.ToolbarView(content=content)
        header = Adw.HeaderBar()
        # Back to the sidebar, where there is no room for both; otherwise the sidebar has the one button.
        self.split.bind_property("collapsed", header, "show-back-button", GObject.BindingFlags.SYNC_CREATE)
        view.add_top_bar(header)
        title = next(t for k, t, _ in PAGES if k == key)
        self.split.set_content(Adw.NavigationPage(title=title, child=view))
        if self.status:
            self.show_status(self.status)

    def again(self):
        """The machine as saved now, on the same page."""
        self.m = self.window.data["machines"][self.name]
        self.side_name.set_label(lsw.label(self.name, self.m))
        self.show(self.page)

    def overview_page(self):
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        hero = Adw.WrapBox(child_spacing=24, line_spacing=12)
        self.picture = pc_picture(220)
        hero.append(self.picture)
        text = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4, valign=Gtk.Align.CENTER)
        text.append(Gtk.Label(label=lsw.label(self.name, self.m), xalign=0, css_classes=["title-1"], wrap=True, max_width_chars=24))
        version = lsw.windows_name(self.known()["facts"]) or lsw.VERSIONS.get(self.m.get("version"), "")
        text.append(Gtk.Label(label=" · ".join(p for p in (version, KIND_LABELS[self.m["kind"]]) if p), xalign=0, css_classes=["dim-label"],
                              ellipsize=Pango.EllipsizeMode.END))
        self.state_label = Gtk.Label(label="Checking…", xalign=0, css_classes=["heading", "state-off"], wrap=True, max_width_chars=40)
        text.append(self.state_label)
        self.progress = Gtk.ProgressBar(visible=False, margin_top=6)
        text.append(self.progress)
        buttons = Adw.WrapBox(child_spacing=8, line_spacing=8, margin_top=10)
        self.buttons = {}
        for key, label, callback, style in (("desktop", "Open Desktop", self.on_desktop, ["suggested-action"]), ("start", "Start", self.on_start, []),
                                            ("stop", "Shut Down", self.on_stop, []), ("disconnect", "Disconnect", self.on_disconnect, [])):
            button = Gtk.Button(label=label, css_classes=["pill", *style], visible=False)
            button.connect("clicked", callback)
            buttons.append(button)
            self.buttons[key] = button
        self.buttons["desktop"].set_tooltip_text("The whole Windows desktop in one window, like Remote Desktop")
        self.buttons["disconnect"].set_tooltip_text("Close the connection; apps keep running in Windows")
        text.append(buttons)
        hero.append(text)
        box.append(hero)

        self.steps = []
        if self.m.get("installing"):
            box.append(self.install_steps())
            return scrolled(box)
        box.append(self.meter_cards())
        self.care = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.cared = None
        box.append(self.care)
        pinned = [a for a in self.m.get("apps", []) if a.get("pinned")][:PINNED_AT_MOST]
        recent = [a for n, a in lsw.recent_apps({"machines": {self.name: self.m}})]
        if not self.m.get("apps"):
            box.append(self.no_apps())
        elif pinned or recent:
            box.append(heading("Pinned Apps" if pinned else "Recently Used"))
            flow = tiles()
            for app in pinned or recent:
                flow.append(app_tile(self.window, self.name, app))
            box.append(flow)
        shared = Adw.PreferencesGroup(margin_top=16)
        for title, subtitle, key in (("Apps", f"{len(self.m.get('apps', []))} in this Windows", "apps"), ("Shared With Linux", self.shared(), "sharing")):
            row = Adw.ActionRow(title=title, subtitle=escape(subtitle), activatable=True)
            row.add_suffix(Gtk.Image(icon_name="go-next-symbolic"))
            row.connect("activated", lambda *_, key=key: self.go(key))
            shared.add(row)
        box.append(shared)
        return scrolled(box)

    def known(self):
        return self.status["details"] if self.status else lsw.details(self.name)

    def meter_cards(self):
        """Processor, memory and disk; shown once Windows has said them."""
        self.meter_box = Gtk.FlowBox(selection_mode=Gtk.SelectionMode.NONE, homogeneous=True, min_children_per_line=1, max_children_per_line=3,
                                     column_spacing=12, row_spacing=12, margin_top=12, visible=False, valign=Gtk.Align.START)
        for key, title in (("cpu", "Processor"), ("memory", "Memory"), ("disk", "Disk C:")):
            box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=2, css_classes=["card", "machine-card"])
            value, under, bar = Gtk.Label(xalign=0, css_classes=["title-2", "numeric"]), Gtk.Label(xalign=0, css_classes=["caption", "dim-label"]), Gtk.ProgressBar(margin_top=6)
            for w in (Gtk.Label(label=title, xalign=0, css_classes=["dim-label"]), value, under, bar):
                box.append(w)
            self.meter_box.append(box)
            box.get_parent().set_focusable(False)
            self.meters[key] = (value, under, bar)
        self.meter_age = Gtk.Label(xalign=0, css_classes=["caption", "dim-label"], margin_top=6, visible=False)
        around = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        around.append(self.meter_box)
        around.append(self.meter_age)
        return around

    def show_usage(self, usage):
        age = when(usage.get("time"))
        if usage.get("time", 0) != self.cpu_time and "cpu" in usage and not age:
            self.cpu_time = usage["time"]
            self.cpu.append(usage["cpu"])
        if not self.meters:
            return
        self.meter_box.set_visible("memoryTotal" in usage and "diskTotal" in usage)
        self.meter_age.set_visible(bool(age) and self.meter_box.get_visible())
        self.meter_age.set_label(age)
        if not self.meter_box.get_visible():
            return
        value, under, bar = self.meters["cpu"]
        now = usage.get("cpu") if not age else None  # How busy it was once says nothing.
        value.set_label(f"{now}%" if now is not None else "–")
        under.set_label("right now" if now is not None else "while connected")
        bar.set_fraction((now or 0) / 100)
        for key in ("memory", "disk"):
            value, under, bar = self.meters[key]
            value.set_label(size_text(usage.get(key, 0)))
            under.set_label(f"of {size_text(usage[key + 'Total'])}")
            bar.set_fraction(min(1, usage.get(key, 0) / max(1, usage[key + "Total"])))

    def show_care(self):
        """The list of what needs attention, made again only when it changes."""
        on = bool(self.status and (self.status["connected"] or self.status["state"] == "running"))
        # Off, it has nothing to restart any more.
        found = [f for f in lsw.attention(self.m, self.known()) if f[0] != "restart" or on]
        if found == self.cared:
            return
        self.cared = found
        while (child := self.care.get_first_child()) is not None:
            self.care.remove(child)
        if not found:
            return
        group = Adw.PreferencesGroup(title="Needs Attention", margin_top=16)
        does = {"activate": ("Activate", self.on_activate), "restart": ("Shut Down", self.on_stop),
                "bridge": ("Turn On", lambda *_: self.change(lambda: lsw.set_switches(self.name, {"bridge": True}), "Windows Helper on")),
                "disk": ("Clean Up", lambda *_: self.act(lambda: lsw.run(self.name, self.m, "explorer.exe", ["ms-settings:storagesense"]), "Opening Windows' storage settings…"))}
        for key, title, subtitle in found:
            row = Adw.ActionRow(title=title, subtitle=escape(subtitle))
            row.add_prefix(Gtk.Image(icon_name="dialog-warning-symbolic", css_classes=["warning"]))
            label, callback = does[key]
            if key != "restart" or self.m["kind"] != "remote":
                button = Gtk.Button(label=label, valign=Gtk.Align.CENTER)
                button.connect("clicked", callback)
                row.add_suffix(button)
            group.add(row)
        self.care.append(group)

    def on_activate(self, *_):
        self.act(lambda: lsw.run(self.name, self.m, "explorer.exe", ["ms-settings:activation"]), "Opening Windows' activation settings…")

    def resources_page(self):
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        box.append(self.meter_cards())
        self.no_usage = Adw.StatusPage(icon_name="power-profile-performance-symbolic", title="Nothing to Show Yet",
                                       description="Windows tells what it uses while an app is open.", visible=False)
        box.append(self.no_usage)
        self.usage_more = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8, visible=False)
        self.usage_more.append(heading("Processor"))
        card = Gtk.Box(css_classes=["card"], overflow=Gtk.Overflow.HIDDEN)
        self.graph = Graph(self.cpu)
        card.append(self.graph)
        self.usage_more.append(card)
        self.usage_more.append(heading("Using the Most Memory"))
        self.programs = Gtk.ListBox(css_classes=["boxed-list"], selection_mode=Gtk.SelectionMode.NONE)
        self.programs_shown = None
        self.usage_more.append(self.programs)
        box.append(self.usage_more)
        self.limits_group = Adw.PreferencesGroup(title="What It May Use", margin_top=16, visible=False)
        self.limits_shown = False
        box.append(self.limits_group)
        if size := self.m.get("resources"):
            self.show_limits(size)
        return scrolled(box)

    def show_limits(self, size):
        self.limits_shown = True
        self.limits_group.set_visible(True)
        if self.m.get("resources") and self.m.get("created"):
            self.limits_group.set_description("A change counts from the next time Windows starts.")
            self.spins = {}
            for key, title, low, high in (("memory", "Memory, GB", 4, max(4, round(os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") / 2**30))),
                                          ("cpus", "Processor Cores", 1, os.cpu_count() or 1)):
                spin = Adw.SpinRow.new_with_range(low, high, 1)
                spin.set_title(title)
                spin.set_subtitle(f"This computer has {high}")
                spin.set_value(size[key])
                spin.set_sensitive(not self.m.get("installing"))
                spin.connect("notify::value", self.on_limits)
                self.spins[key] = spin
                self.limits_group.add(spin)
        else:
            self.limits_group.set_description("Set where this machine was made; lsw only shows it.")
            for title, value in (("Memory", f"{size['memory']} GB"), ("Processor Cores", str(size["cpus"]))):
                self.limits_group.add(Adw.ActionRow(title=title, subtitle=value, css_classes=["property"]))
        if size.get("disk"):
            self.limits_group.add(Adw.ActionRow(title="Disk, at Most", subtitle=f"{size['disk']} GB", css_classes=["property"]))

    def on_limits(self, *_):
        try:
            self.m = lsw.set_limits(self.name, *(int(self.spins[k].get_value()) for k in ("memory", "cpus")))
            self.window.load()
        except lsw.Failure as e:
            self.window.toast(str(e))

    def show_resources(self, usage):
        there = self.meter_box.get_visible()
        self.no_usage.set_visible(not there)
        live = there and not when(usage.get("time"))
        self.usage_more.set_visible(live)
        self.graph.queue_draw()
        if not live or usage["programs"] == self.programs_shown:
            return
        self.programs_shown = usage["programs"]
        names = {a["program"].split("\\")[-1].lower(): a for a in self.m.get("apps", [])}
        self.programs.remove_all()
        for file, mb in usage["programs"]:
            app = names.get(file, {})
            row = Adw.ActionRow(title=escape(app.get("name") or file.removesuffix(".exe")), title_lines=1)
            row.add_prefix(icon_image(app.get("icon"), 24))
            row.add_suffix(Gtk.Label(label=size_text(mb), css_classes=["numeric", "dim-label"]))
            self.programs.append(row)

    def install_steps(self):
        group = Adw.PreferencesGroup(title="What Is Being Done", margin_top=16,
                                     description="You can close this window; you are told when Windows is ready.")
        for title in lsw.INSTALL_STEPS:
            row = Adw.ActionRow(title=title)
            mark = Gtk.Image(icon_name="content-loading-symbolic", css_classes=["dim-label"])
            row.add_prefix(mark)
            group.add(row)
            self.steps.append((row, mark))
        cancel = Gtk.Button(label="Cancel Installation…", halign=Gtk.Align.CENTER, css_classes=["pill"], margin_top=16)
        cancel.connect("clicked", self.on_cancel)
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        box.append(group)
        box.append(cancel)
        return box

    def show_steps(self, setup):
        if setup["error"]:
            return
        now = lsw.install_step(setup["step"])
        for i, (row, mark) in enumerate(self.steps):
            mark.set_from_icon_name("object-select-symbolic" if i < now else "media-playback-start-symbolic" if i == now else "content-loading-symbolic")
            mark.set_css_classes(["success"] if i < now else ["accent"] if i == now else ["dim-label"])
            row.set_subtitle("" if i != now else self.time_left(setup["percent"]) if setup["percent"] is not None
                             else "Usually about 15 minutes" if now == 2 else "")

    def time_left(self, percent):
        """Only for the download, from how fast it has gone while this was open."""
        at = time.monotonic()
        if self.download is None or percent < self.download[1]:
            self.download = (at, percent)
        seconds, done = at - self.download[0], percent - self.download[1]
        if done < 3 or seconds < 10:
            return f"{percent}%"
        minutes = round(seconds / done * (100 - percent) / 60)
        return f"{percent}%, " + (f"about {minutes} minute{'' if minutes == 1 else 's'} left" if minutes else "less than a minute left")

    def go(self, key):
        self.list.select_row(self.list.get_row_at_index([k for k, _, _ in PAGES].index(key)))

    def shared(self):
        m = self.m
        if lsw.setting(m, "isolated"):
            return "Isolated: nothing but sound"
        folders = len(lsw.shared_folders(m))
        parts = [f"{folders} folder{'' if folders == 1 else 's'}" if folders else "", "clipboard",
                 *(text for key, text in (("links_in_linux", "links"), ("disks", "disks"), ("printers", "printers"), ("camera", "cameras"),
                                          ("microphone", "microphone")) if lsw.setting(m, key))]
        return ", ".join(p for p in parts if p).capitalize()

    def no_apps(self):
        group = Adw.PreferencesGroup(title="Apps", description="This machine's apps aren't listed yet.", margin_top=16)
        find = Gtk.Button(label="Sync Apps", halign=Gtk.Align.START, css_classes=["pill", "suggested-action"],
                          sensitive=not self.m.get("installing"))
        find.connect("clicked", self.on_find_apps)
        group.add(find)
        return group

    def apps_page(self):
        page = Adw.PreferencesPage()
        apps = sorted(self.m.get("apps", []), key=lambda a: a["name"].lower())
        top = Adw.PreferencesGroup()
        self.search = Gtk.SearchEntry(placeholder_text="Search, or type a program: notepad, C:\\path\\app.exe")
        self.search.connect("search-changed", lambda *_: self.filter_apps())
        self.search.connect("activate", lambda *_: self.open_typed())
        top.add(self.search)
        self.typed = Adw.ActionRow(activatable=True, visible=False)
        self.typed.add_prefix(icon_image(None))
        self.typed.connect("activated", lambda *_: self.run_typed())
        page.add(top)
        self.typed_group = Adw.PreferencesGroup(visible=False)
        self.typed_group.add(self.typed)
        page.add(self.typed_group)
        self.app_rows = []
        if not apps:
            page.add(self.no_apps())
            return page
        for title, description, chosen in (
                ("Pinned", None, [a for a in apps if a.get("pinned")]),
                ("All Apps", "Apps you install or remove in Windows show here by themselves while it is connected, and when it next connects.", [a for a in apps if a.get("source") != "found"]),
                ("Other Programs", "Found on Windows' disk by WinApps.", [a for a in apps if a.get("source") == "found"])):
            if not chosen:
                continue
            group = Adw.PreferencesGroup(title=title, description=description)
            if title == "All Apps":
                sync = Gtk.Button(icon_name="view-refresh-symbolic", valign=Gtk.Align.CENTER, css_classes=["flat"], tooltip_text="Sync Apps with Windows Now")
                sync.connect("clicked", self.on_find_apps)
                group.set_header_suffix(sync)
            for app in chosen:
                row = self.app_row(app)
                group.add(row)
                self.app_rows.append((row, group, app))
            page.add(group)
        return page

    def app_row(self, app):
        row = Adw.ActionRow(title=escape(app["name"]), activatable=True, title_lines=1, subtitle_lines=1,
                            subtitle=escape("Store app" if app["program"].startswith("shell:") else app["program"]))
        row.add_prefix(icon_image(app.get("icon")))
        button = Gtk.MenuButton(icon_name="view-more-symbolic", valign=Gtk.Align.CENTER, css_classes=["flat"], tooltip_text="Pin, App Grid, Force Quit")

        def fill(button):
            menu, group = app_menu(self.window, self.name, app)
            button.insert_action_group("app-entry", group)
            button.set_menu_model(menu)
        button.set_create_popup_func(fill)
        row.add_suffix(button)
        row.connect("activated", lambda *_: self.window.open_app(self.name, app))
        return row

    def filter_apps(self):
        text = self.search.get_text().strip()
        low, shown = text.lower(), {}
        for row, group, app in self.app_rows:
            show = not low or low in app["name"].lower() or low in app["program"].lower()
            row.set_visible(show)
            shown[group] = shown.get(group, False) or show
        for group, any_shown in shown.items():
            group.set_visible(any_shown)
        self.typed_group.set_visible(bool(text))
        self.typed.set_visible(bool(text))
        self.typed.set_title(escape(f"Open “{text}”"))

    def open_typed(self):
        """Enter: the first app that fits, or the program as typed."""
        low = self.search.get_text().strip().lower()
        hit = next((app for _, _, app in self.app_rows if low and app["name"].lower().startswith(low)), None)
        if hit:
            self.window.open_app(self.name, hit)
        elif low:
            self.run_typed()

    def run_typed(self):
        try:
            parts = [p.strip('"') for p in shlex.split(self.search.get_text().strip(), posix=False)]
        except ValueError as e:
            self.window.toast(str(e))
            return
        if parts:
            self.act(lambda: lsw.run(self.name, self.m, parts[0], parts[1:]), f"Opening {parts[0]}…")

    def switches(self, keys, title=None, description=None):
        group = Adw.PreferencesGroup(title=title or "", description=description)
        isolated = lsw.setting(self.m, "isolated")
        for key, name, subtitle in (s for page in SWITCH_PAGES.values() for s in page if s[0] in keys):
            if key in LOCAL_ONLY and self.m["kind"] == "remote":
                continue
            off = isolated and key in OVERRULED
            row = Adw.SwitchRow(title=name, subtitle=escape("Off while isolated from Linux" if off else subtitle), active=lsw.setting(self.m, key), sensitive=not off)
            row.connect("notify::active", self.on_switch, key)
            group.add(row)
        return group

    def sharing_page(self):
        page = Adw.PreferencesPage()
        page.add(self.switches({"isolated"}, description="Changes take effect the next time Windows connects."))
        self.folders = self.switches({"same_folders", "disks"}, "Files")
        isolated = lsw.setting(self.m, "isolated")
        add = Gtk.Button(icon_name="list-add-symbolic", tooltip_text="Share a Folder…", css_classes=["flat"], sensitive=not isolated)
        add.connect("clicked", self.on_add_folder)
        self.folders.set_header_suffix(add)
        chosen = {f["name"]: f for f in self.m.get("folders", [])}
        for share, path in sorted(lsw.shared_folders(self.m).items()):
            row = Adw.ActionRow(title=escape(path), subtitle=escape(f"\\\\tsclient\\{share}"), sensitive=not isolated, title_lines=1)
            row.add_prefix(Gtk.Image(icon_name="folder-symbolic"))
            if share in chosen:
                lock = Gtk.ToggleButton(icon_name="changes-prevent-symbolic", tooltip_text="Read Only: Windows can't change it",
                                        valign=Gtk.Align.CENTER, css_classes=["flat"], active=bool(chosen[share].get("read_only")))
                lock.connect("toggled", self.on_read_only, share)
                row.add_suffix(lock)
            remove = Gtk.Button(icon_name="user-trash-symbolic", tooltip_text="Stop Sharing", valign=Gtk.Align.CENTER, css_classes=["flat"])
            remove.connect("clicked", self.on_unshare, share)
            row.add_suffix(remove)
            self.folders.add(row)
        page.add(self.folders)
        page.add(self.switches({"links_in_linux", "linux_apps"}, "Apps and Links"))
        return page

    def devices_page(self):
        page = Adw.PreferencesPage()
        page.add(self.switches({k for k, _, _ in SWITCH_PAGES["devices"]}, "On This Computer, for Windows", "Changes take effect the next time Windows connects."))
        return page

    def behaviour_page(self):
        page = Adw.PreferencesPage()
        page.add(self.switches({k for k, _, _ in SWITCH_PAGES["behaviour"]}))
        group = Adw.PreferencesGroup(title="In the Terminal")
        default = self.window.data["default"] == self.name
        row = Adw.ActionRow(title="Default Machine", subtitle="The one lsw uses when no machine is named" + ("; this is it" if default else ""))
        if not default:
            button = Gtk.Button(label="Make Default", valign=Gtk.Align.CENTER)
            button.connect("clicked", self.on_default)
            row.add_suffix(button)
        group.add(row)
        page.add(group)
        return page

    def about_page(self):
        m = self.m
        page = Adw.PreferencesPage()
        names = Adw.PreferencesGroup()
        self.label_row = Adw.EntryRow(title="Name", text=lsw.label(self.name, m), show_apply_button=True)
        self.label_row.connect("apply", self.on_label)
        names.add(self.label_row)
        page.add(names)

        def facts(title, lines):
            group = Adw.PreferencesGroup(title=title)
            for what, value in lines:
                if value:
                    row = Adw.ActionRow(title=what, subtitle=escape(value), subtitle_selectable=True, css_classes=["property"])
                    group.add(row)
            if any(value for _, value in lines):
                page.add(group)
        size, said = m.get("resources") or {}, self.known()["facts"]
        active = said.get("activated")
        facts("Windows", [("Edition", lsw.windows_name(said) or lsw.VERSIONS.get(m.get("version"), "")),
                          ("Version", f"{said['version']} (build {said.get('build', '?')})" if said.get("version") else ""),
                          ("Activation", "" if active is None else "Activated" if active else "Not activated"),
                          ("Updates", "" if said.get("restart") is None else "One waits for a restart" if said["restart"] else "None waits for a restart")])
        facts("Machine", [("Runs in", KIND_LABELS[m["kind"]]),
                          ("Container", m.get("container")), ("Virtual machine", m.get("domain") if m["kind"] == "libvirt" else ""),
                          ("Memory", f"{size['memory']} GB" if size.get("memory") else ""), ("Processor cores", str(size.get("cpus") or "")),
                          ("Disk, at most", f"{size['disk']} GB" if size.get("disk") else "")])
        facts("Connection", [("Account", m["user"]), ("Address", f"{m['host']}:{m['port']}"), ("Name for lsw", self.name)])
        trouble = Adw.PreferencesGroup(title="Trouble")
        for title, subtitle, callback, style in (
                ("Show the Log", "When something doesn't open", self.on_log, []),
                ("Sync Apps", "Asks Windows for its list of apps now", self.on_find_apps, []),
                ("Forget This Machine…", "Windows itself isn't touched", self.on_remove, []),
                *([("Delete This Windows…", "With its apps and every file in it", self.on_delete, ["error"])] if m.get("created") else [])):
            row = Adw.ActionRow(title=title, subtitle=subtitle, activatable=True, css_classes=style)
            row.add_suffix(Gtk.Image(icon_name="go-next-symbolic"))
            row.connect("activated", callback)
            trouble.add(row)
        page.add(trouble)
        return page

    # ---- state

    def refresh(self):
        def done(status, error):
            if status:
                self.show_status(status)
            elif error:
                set_state(self.side_state, error, "state-bad")
        fresh = self.page in ("overview", "resources")
        background(lambda: machine_status(self.name, self.m, fresh), done)

    def show_status(self, status):
        self.status = status
        setup = status["setup"]
        if setup and setup["done"] and self.m.get("installing"):
            self.window.reload()  # Windows is ready: its settings as they are now.
            return
        text, style = state_text(self.m, status)
        set_state(self.side_state, text, style)
        on = [] if style == "state-running" else ["pc-off"]
        self.small_picture.set_css_classes(on)
        usage = status["details"]["usage"]
        self.show_usage(usage)
        if self.page == "resources":
            self.show_resources(usage)
            if status["limits"] and not self.limits_shown:
                self.show_limits(status["limits"])
        if self.page != "overview":
            return
        if self.care:
            self.show_care()
        self.picture.set_css_classes(on)
        installing = bool(setup) and not setup["done"]
        if installing and setup["error"]:
            text = setup["error"]
        set_state(self.state_label, text, style)
        if installing and self.steps:
            self.show_steps(setup)
        self.progress.set_visible(installing and not setup["error"])
        if installing and setup["percent"] is not None:
            self.progress.set_fraction(setup["percent"] / 100)
        elif installing:
            self.progress.pulse()
        local, state = self.m["kind"] != "remote", status["state"]
        shown = {"desktop": not installing, "start": bool(setup["error"]) if installing else local and state in ("stopped", "paused"),
                 "stop": local and state == "running" and not installing, "disconnect": status["connected"]}
        self.buttons["start"].set_label("Try Again" if installing else "Wake Up" if state == "paused" else "Start")
        for key, button in self.buttons.items():
            button.set_visible(shown[key])
            button.set_sensitive(not self.busy)

    def act(self, work, message):
        self.busy = True
        self.window.toast(message)
        if self.status:
            self.show_status(self.status)

        def done(_, error):
            self.busy = False
            if error:
                self.window.toast(error)
            self.refresh()
        background(work, done)

    # ---- actions

    def saved(self, message):
        connected = bool(self.status and self.status["connected"])
        self.window.toast(message + (" (from the next connection)" if connected else ""))

    def change(self, work, message):
        """A setting saved at once; the page shows it as it is saved, whatever happened."""
        try:
            work()
            self.saved(message)
        except lsw.Failure as e:
            self.window.toast(str(e))
        self.window.load()
        GLib.idle_add(self.again)

    def on_switch(self, row, _, key):
        on = row.get_active()
        if lsw.setting(self.m, key) == on:
            return
        try:
            self.m = lsw.set_switches(self.name, {key: on})
            self.window.load()
            self.saved(f"{row.get_title()} {'on' if on else 'off'}")
            if key in ("isolated", "same_folders"):  # Others on the page change with it.
                GLib.idle_add(self.again)
        except lsw.Failure as e:
            row.set_active(lsw.setting(self.m, key))  # Back as it is saved.
            self.window.toast(str(e))

    def on_add_folder(self, *_):
        def chosen(dialog, result):
            try:
                folder = dialog.select_folder_finish(result)
            except GLib.Error:
                return  # Cancelled.
            self.change(lambda: lsw.share_folder(self.name, folder.get_path()), "Folder shared")
        Gtk.FileDialog(title="Share a Folder With Windows").select_folder(self.window, None, chosen)

    def on_read_only(self, button, share):
        on = button.get_active()
        self.change(lambda: lsw.set_read_only(self.name, share, on), f"{share} is {'read-only' if on else 'writable'}")

    def on_unshare(self, _, share):
        self.change(lambda: lsw.unshare_folder(self.name, share), f"{share} is no longer shared")

    def on_label(self, row):
        self.change(lambda: lsw.set_label(self.name, row.get_text()), "Renamed")

    def on_find_apps(self, *_):
        if self.found_apps:
            return
        self.found_apps = True
        self.window.toast("Asking Windows for its apps…" if lsw.connected(self.name) else "Asking Windows for its apps. This takes a minute…")

        def done(count, error):
            self.found_apps = False
            self.window.toast(error or f"{count} apps found")
            self.window.load()
            if self.name in self.window.data["machines"]:
                self.again()
        background(lambda: lsw.find_apps(self.name, self.m), done)

    def on_desktop(self, *_):
        self.act(lambda: lsw.open_desktop(self.name, self.m), "Opening the Windows desktop…")

    def on_start(self, *_):
        def work():
            if self.m.get("installing"):
                lsw.resume_install(self.name, self.m)
                return
            lsw.start_machine(self.m)
            lsw.wait_for_rdp(self.m)
        self.act(work, "Starting Windows…")

    def on_cancel(self, *_):
        def work():
            self.window.toast("Stopping the installation…")
            background(lambda: lsw.cancel_install(self.name), self.gone)
        ask(self.window, "Cancel the Installation?", "What has been downloaded and installed so far is deleted.", "Cancel Installation", work, keep="Go On")

    def on_stop(self, *_):
        def work():
            if lsw.connected(self.name):
                lsw.gdbus(self.name, "Disconnect")
            lsw.stop_machine(self.m)
        ask(self.window, f"Shut Down {lsw.label(self.name, self.m)}?", "Windows shuts down as it would on its own. Unsaved work in its apps may be lost.",
            "Shut Down", lambda: self.act(work, "Shutting Windows down…"))

    def on_disconnect(self, *_):
        self.act(lambda: lsw.gdbus(self.name, "Disconnect"), "Disconnecting…")

    def on_default(self, *_):
        def work():
            data = lsw.load()
            data["default"] = self.name
            lsw.save(data)
        self.change(work, "Now the default machine")

    def on_log(self, *_):
        path = lsw.STATE / f"client-{self.name}.log"
        if not path.is_file():
            self.window.toast("No log yet: nothing has been opened on this machine.")
            return
        Gtk.FileLauncher.new(Gio.File.new_for_path(str(path))).launch(self.window, None, None)

    def gone(self, _, error):
        if error:
            self.window.toast(error)
        else:
            self.window.reload()

    def on_delete(self, *_):
        def work():
            self.window.toast("Deleting this Windows…")
            background(lambda: lsw.delete_windows(self.name), self.gone)
        ask(self.window, f"Delete {lsw.label(self.name, self.m)} for Good?", "This Windows, its apps and every file in it are deleted. This can't be undone.",
            "Delete Windows", work)

    def on_remove(self, *_):
        ask(self.window, f"Forget {lsw.label(self.name, self.m)}?", "Its saved settings, password and app grid entries are removed. "
            "The machine itself, its container or VM and its files are not touched.",
            "Forget", lambda: background(lambda: lsw.remove_machine(self.name), self.gone))
