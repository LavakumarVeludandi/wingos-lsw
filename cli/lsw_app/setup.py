# SPDX-License-Identifier: GPL-3.0-or-later
"""Setting up a Windows, one question at a time: where, how, how large; or one that exists."""

import os
from pathlib import Path

from gi.repository import Adw, GLib, Gtk

from .core import KIND_LABELS, background, escape, heading, lsw, pc_picture, scrolled, set_state

LOCAL_WAYS = (("podman", "Podman Container", "package-x-generic-symbolic", "Light, and needs no administrator."),
              ("docker", "Docker Container", "package-x-generic-symbolic", "The same, for computers that use Docker already."),
              ("libvirt", "Virtual Machine", "computer-symbolic", "A full PC of its own, with Secure Boot and TPM, for apps that look for them."))
MEMORY_LEFT = 2  # GB this computer keeps for itself before a warning.


def card(title, text, icon, callback=None, extra=None):
    """A large choice: a button, or a toggle where one of several is picked (no callback)."""
    box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
    box.append(Gtk.Image(icon_name=icon, pixel_size=32, halign=Gtk.Align.START, css_classes=["accent"]))
    box.append(Gtk.Label(label=title, xalign=0, css_classes=["title-4"], wrap=True))
    box.append(Gtk.Label(label=text, xalign=0, css_classes=["dim-label"], wrap=True, max_width_chars=22, vexpand=True, valign=Gtk.Align.START))
    if extra:
        box.append(extra)
    button = Gtk.Button(child=box) if callback else Gtk.ToggleButton(child=box)
    button.set_css_classes(["card", "machine-card"])
    if callback:
        button.connect("clicked", lambda *_: callback())
    return button


def cards(*children):
    flow = Gtk.FlowBox(selection_mode=Gtk.SelectionMode.NONE, homogeneous=True, min_children_per_line=1, max_children_per_line=len(children),
                       column_spacing=12, row_spacing=12, vexpand=False, valign=Gtk.Align.START)
    for child in children:
        flow.append(child)
        child.get_parent().set_focusable(False)  # The button inside takes the keyboard.
    return flow


def welcome(window):
    """Where should Windows run? Also what the start page shows while there is no machine."""
    box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
    hero = Adw.WrapBox(child_spacing=24, line_spacing=8, margin_bottom=12)
    hero.append(pc_picture(200))
    text = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6, valign=Gtk.Align.CENTER)
    text.append(Gtk.Label(label="Windows Apps, Right Here on Linux", xalign=0, css_classes=["title-1"], wrap=True, max_width_chars=22))
    text.append(Gtk.Label(label="Word, Photoshop and the rest open as normal windows. Where should Windows run?", xalign=0, wrap=True, max_width_chars=38))
    hero.append(text)
    box.append(hero)
    box.append(cards(card("On This Computer", "Windows is downloaded from Microsoft, installed and set up for you. Nothing to do but wait.", "computer-symbolic",
                          lambda: window.nav.push(WaysPage(window))),
                     card("On Another PC", "Use the apps of an office PC, a server or a PC at home, over the network.", "network-workgroup-symbolic",
                          lambda: window.nav.push(ExistingPage(window, kind="remote")))))
    box.append(heading("Windows You Already Have Here"))
    existing = Gtk.ListBox(css_classes=["boxed-list"], selection_mode=Gtk.SelectionMode.NONE)
    box.append(existing)

    def add(title, subtitle, callback, at=-1):
        row = Adw.ActionRow(title=escape(title), subtitle=escape(subtitle), activatable=True)
        row.add_suffix(Gtk.Image(icon_name="go-next-symbolic"))
        row.connect("activated", lambda *_: callback())
        existing.insert(row, at)
    if lsw.WINAPPS_CONF.exists() and not any(m.get("adopted") == "winapps" for m in window.data["machines"].values()):
        add("My WinApps Setup", "Uses its Windows, account and apps as they are", window.on_adopt)
    add("Another Container or Virtual Machine", "Enter its details yourself", lambda: window.nav.push(ExistingPage(window)))

    def found(machines, error):
        for f in machines or []:
            add(f.get("container") or f["vm"], KIND_LABELS[f["kind"]], lambda f=f: window.nav.push(ExistingPage(window, **f)), 0)
    background(lsw.found_windows, found)
    return box


class SetupPage(Adw.NavigationPage):
    """A step: its content, and one button that leads on."""

    def __init__(self, window, title, content, button=None, width=760):
        super().__init__(title=title)
        self.window = window
        view = Adw.ToolbarView(content=scrolled(content, width))
        view.add_top_bar(Adw.HeaderBar())
        if button:
            self.button = Gtk.Button(label=button, css_classes=["pill", "suggested-action"], halign=Gtk.Align.CENTER, margin_top=10, margin_bottom=14)
            self.button.connect("clicked", self.on_button)
            view.add_bottom_bar(self.button)
        self.set_child(view)


class WelcomePage(SetupPage):
    def __init__(self, window):
        super().__init__(window, "Add Windows", welcome(window))


class WaysPage(SetupPage):
    def __init__(self, window):
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        box.append(Gtk.Label(label="How Should It Run?", xalign=0, css_classes=["title-1"], wrap=True))
        box.append(Gtk.Label(label="All of them give you the same apps.", xalign=0, css_classes=["dim-label"], margin_bottom=8, wrap=True))
        self.ways, first = {}, None
        for kind, title, text, icon in ((k, t, d, i) for k, t, i, d in LOCAL_WAYS):
            foot = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
            state = Gtk.Label(label="Checking this computer…", xalign=0, css_classes=["caption-heading", "state-off"], wrap=True, max_width_chars=22)
            foot.append(state)
            choice = card(title, text, icon, extra=foot)
            choice.set_group(first)
            first = first or choice
            choice.connect("toggled", lambda *_: self.chosen())
            self.ways[kind] = {"card": choice, "state": state, "foot": foot, "ready": False, "install": None}
        box.append(cards(*(w["card"] for w in self.ways.values())))
        super().__init__(window, "On This Computer", box, "Continue", 900)
        self.button.set_sensitive(False)
        self.look()

    def look(self, then=None):
        def done(reasons, error):
            for kind, way in self.ways.items():
                reason = error or reasons[kind]
                way["ready"] = not reason
                set_state(way["state"], reason or "Ready", "state-busy" if reason else "state-running")
                if way["install"]:
                    way["foot"].remove(way["install"])
                    way["install"] = None
                # Docker is the user's own to install: it runs as administrator.
                if reason and "not installed" in reason and kind != "docker":
                    install = Gtk.Button(label="Install It", halign=Gtk.Align.START)
                    install.connect("clicked", self.on_install, kind)
                    way["foot"].append(install)
                    way["install"] = install
            best = next((k for k in self.ways if self.ways[k]["ready"]), None)
            if best and not any(w["card"].get_active() for w in self.ways.values()):
                self.ways[best]["state"].set_label("Ready, recommended here")
                self.ways[best]["card"].set_active(True)
            if then and self.ways[then]["ready"]:
                self.ways[then]["card"].set_active(True)
            self.chosen()
        background(lambda: {kind: lsw.local_way(kind) for kind in self.ways}, done)

    def chosen(self):
        self.button.set_sensitive(any(w["card"].get_active() and w["ready"] for w in self.ways.values()))

    def on_install(self, button, kind):
        button.set_sensitive(False)
        button.set_label("Installing…")

        def done(_, error):
            if error:
                self.window.toast(error)
            self.look(then=kind)
        background(lambda: lsw.install_packages(kind), done)

    def on_button(self, *_):
        self.window.nav.push(SizePage(self.window, next(k for k, w in self.ways.items() if w["card"].get_active())))


class SizePage(SetupPage):
    def __init__(self, window, kind):
        self.kind = kind
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12)
        box.append(Gtk.Label(label="How Much May It Use?", xalign=0, css_classes=["title-1"], wrap=True))
        defaults = lsw.default_resources()
        total = round(os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") / 2**30)
        cores = max(os.cpu_count() or 2, 2)
        size = Adw.PreferencesGroup(description="Chosen for this computer. The disk takes only the space Windows fills.")
        self.spins = {}
        for key, title, subtitle, low, high in (("memory", "Memory, GB", f"This computer has {total} GB", 4, max(total, 4)),
                                                ("cpus", "Processor Cores", f"This computer has {cores}", 1, cores), ("disk", "Disk at Most, GB", "", 64, 4096)):
            spin = Adw.SpinRow.new_with_range(low, high, 1)
            spin.set_title(title)
            spin.set_subtitle(subtitle)
            spin.set_value(min(defaults[key], high))
            size.add(spin)
            self.spins[key] = spin
        box.append(size)
        self.warning = Gtk.Label(xalign=0, wrap=True, css_classes=["warning"], visible=False)
        box.append(self.warning)
        self.spins["memory"].connect("notify::value", lambda *_: self.check_memory())

        taken = window.data["machines"]
        name = next(n for n in ["windows"] + [f"windows{i}" for i in range(2, 99)] if n not in taken)
        more = Adw.PreferencesGroup(title="Windows", description="It runs without a licence at first. Enter yours in its Settings when it is ready.")
        # A virtual machine gets Microsoft's plain Windows 11 Pro.
        self.versions = ["11"] if kind == "libvirt" else list(lsw.VERSIONS)
        self.version = Adw.ComboRow(title="Version", model=Gtk.StringList.new([lsw.VERSIONS[v] for v in self.versions]), sensitive=len(self.versions) > 1)
        self.name = Adw.EntryRow(title="Name Here", text=name)
        account = Adw.ExpanderRow(title="Account in Windows", subtitle="Made for you; lsw signs in by itself")
        self.user = Adw.EntryRow(title="User name", text="lsw")
        self.password = Adw.PasswordEntryRow(title="Password (empty: a random one)")
        account.add_row(self.user)
        account.add_row(self.password)
        for row in (self.version, self.name, account):
            more.add(row)
        box.append(more)
        self.fields = box
        self.message = Gtk.Label(xalign=0, wrap=True, visible=False)
        box.append(self.message)
        super().__init__(window, KIND_LABELS[kind], box, "Install Windows", 640)
        self.check_memory()

    def check_memory(self):
        free, asked = lsw.memory_free(), int(self.spins["memory"].get_value())
        tight = asked + MEMORY_LEFT > free
        self.warning.set_visible(tight)
        less = ", or give Windows less" if asked > self.spins["memory"].get_adjustment().get_lower() else ""
        self.warning.set_label(f"Only {free:.0f} GB are free right now. Close some programs first{less}: when memory runs out, Linux ends programs.")

    def say(self, text, error=False):
        self.message.set_visible(True)
        self.message.set_label(text)
        self.message.set_css_classes(["error"] if error else ["dim-label"])
        return False

    def on_button(self, *_):
        args = dict(name=self.name.get_text().strip(), kind=self.kind, user=self.user.get_text().strip(), password=self.password.get_text(),
                    version=self.versions[self.version.get_selected()], resources={k: int(r.get_value()) for k, r in self.spins.items()},
                    say=lambda text: GLib.idle_add(self.say, text))
        self.button.set_sensitive(False)
        self.fields.set_sensitive(False)
        self.say("Getting ready…")

        def done(_, error):
            self.button.set_sensitive(True)
            self.fields.set_sensitive(True)
            if error:
                self.say(error, True)
            else:
                self.window.reload(select=args["name"])
        background(lambda: lsw.install_windows(**args), done)


class ExistingPage(SetupPage):
    """A Windows that exists already, here or on another PC; what is known of it is filled in."""

    def __init__(self, window, kind="docker", container="", vm="", uri="qemu:///system", host="127.0.0.1", port=3389, user=""):
        self.uri, self.unanswered, self.remote = uri, False, kind == "remote"
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=18)
        box.append(Gtk.Label(label="Connect to Another PC" if self.remote else "A Windows You Have", xalign=0, css_classes=["title-1"], wrap=True))
        if self.remote:
            prepare = Adw.PreferencesGroup(title="Prepare That PC", description="It needs Windows Pro, Enterprise, Education or Server.")
            row = Adw.ActionRow(title="Setup File", subtitle="Copy it to that PC and run it there once. It turns on what is needed and shows the PC's address.")
            save = Gtk.Button(label="Save…", valign=Gtk.Align.CENTER)
            save.connect("clicked", self.on_save_script)
            row.add_suffix(save)
            prepare.add(row)
            box.append(prepare)
        place = Adw.PreferencesGroup(title="Its Address" if self.remote else "Where It Runs",
                                     description=None if self.remote else "Containers and virtual machines start when an app opens.")
        self.kinds = ["remote"] if self.remote else [k for k in KIND_LABELS if k != "remote"]
        self.kind = Adw.ComboRow(title="Kind", model=Gtk.StringList.new([KIND_LABELS[k] for k in self.kinds]), visible=not self.remote)
        self.kind.set_selected(self.kinds.index(kind))
        self.container = Adw.EntryRow(title="Container name", text=container)
        self.vm = Adw.EntryRow(title="Virtual machine name", text=vm)
        self.host = Adw.EntryRow(title="Address", text="" if self.remote else host)
        self.port = Adw.SpinRow.new_with_range(1, 65535, 1)
        self.port.set_title("Port")
        self.port.set_value(port)
        self.name = Adw.EntryRow(title="Name here, like office or work-pc", text=lsw.slug(container or vm)[:32] if container or vm else "")
        for row in (self.kind, self.container, self.vm, self.host, self.port, self.name):
            place.add(row)
        self.kind.connect("notify::selected", lambda *_: self.update_kind())
        account = Adw.PreferencesGroup(title="Your Account There", description="The password is kept in the keyring.")
        self.user = Adw.EntryRow(title="User name", text=user)
        self.password = Adw.PasswordEntryRow(title="Password")
        self.domain = Adw.EntryRow(title="Domain (if any)")
        self.share = Adw.SwitchRow(title="Share My Home Folder", subtitle="Windows can read and change everything in it, keys included. Only for machines you trust.")
        for row in (self.user, self.password, self.domain, self.share):
            account.add(row)
        box.append(place)
        box.append(account)
        self.fields = box
        super().__init__(window, "Another PC" if self.remote else "Add a Machine", box, "Connect" if self.remote else "Add", 640)
        self.update_kind()

    def update_kind(self):
        kind = self.kinds[self.kind.get_selected()]
        self.container.set_visible(kind in ("docker", "podman"))
        self.vm.set_visible(kind == "libvirt")

    def on_save_script(self, *_):
        def chosen(dialog, result):
            try:
                path = dialog.save_finish(result).get_path()
                Path(path).write_bytes(lsw.setup_script())
                self.window.toast("Saved. Run it on the other PC as administrator.")
            except GLib.Error:
                return  # Cancelled.
            except (OSError, TypeError, lsw.Failure) as e:
                self.window.toast(f"Could not save it: {e}")
        Gtk.FileDialog(initial_name="windows-setup.bat").save(self.window, None, chosen)

    def on_button(self, *_):
        args = dict(name=self.name.get_text().strip(), kind=self.kinds[self.kind.get_selected()], host=self.host.get_text().strip(),
                    port=int(self.port.get_value()), user=self.user.get_text().strip(), password=self.password.get_text(),
                    domain=self.domain.get_text().strip(), container=self.container.get_text().strip(),
                    vm=self.vm.get_text().strip(), uri=self.uri, share_home=self.share.get_active())
        self.button.set_sensitive(False)

        def work():
            if self.remote and not self.unanswered and args["host"] and not lsw.port_open(args, timeout=4):
                return False
            lsw.add_machine(**args)
            return True

        def done(added, error):
            self.button.set_sensitive(True)
            if error:
                self.window.toast(error)
            elif added:
                self.window.reload(select=args["name"])
            else:
                # It may just be off: said once, then it's theirs to decide.
                self.unanswered = True
                self.button.set_label("Add Anyway")
                self.window.toast(f"No Remote Desktop answers at {args['host']}:{args['port']}. Is the PC on, and has the setup file run there?")
        background(work, done)
