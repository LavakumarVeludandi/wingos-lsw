# SPDX-License-Identifier: GPL-3.0-or-later
"""Setting up a Windows: a new one here, or one that exists."""

from pathlib import Path

from gi.repository import Adw, Gio, GLib, Gtk  # noqa: F401

from .core import KIND_LABELS, background, lsw

LOCAL_WAYS = (("podman", "Podman Container", "Light, and needs no administrator"),
              ("docker", "Docker Container", "The same, with Docker"),
              ("libvirt", "Virtual Machine", "A full PC of its own, as in virt-manager"))


class SetupDialog(Adw.Dialog):
    """How do you want to run Windows? Then does it."""

    def __init__(self, window):
        super().__init__(title="Set Up Windows", content_width=560, content_height=680)
        self.window = window
        self.nav = Adw.NavigationView()
        self.set_child(self.nav)
        page = Adw.PreferencesPage()
        self.local = Adw.PreferencesGroup(title="On This Computer",
                                          description="Windows is downloaded from Microsoft, installed and set up for you. Nothing to do but wait.")
        self.local_rows = {}
        for kind, title, subtitle in LOCAL_WAYS:
            row = self.row(title, subtitle, lambda *_, k=kind: self.show_local(k))
            self.local_rows[kind] = row
            self.local.add(row)
        page.add(self.local)
        remote = Adw.PreferencesGroup(title="Somewhere Else")
        remote.add(self.row("Another PC or a Server", "Windows Pro, Enterprise or Server, reached over the network", lambda *_: self.add_existing(kind="remote")))
        page.add(remote)
        self.existing = Adw.PreferencesGroup(title="Windows You Already Have Here")
        if lsw.WINAPPS_CONF.exists() and not any(m.get("adopted") == "winapps" for m in window.data["machines"].values()):
            self.existing.add(self.row("My WinApps Setup", "Uses its Windows, account and apps as they are", lambda *_: (self.close(), window.on_adopt())))
        self.other = self.row("Another Container or Virtual Machine", "Enter its details yourself", lambda *_: self.add_existing())
        self.existing.add(self.other)
        page.add(self.existing)
        self.push("How Do You Want to Run Windows?", page)
        background(self.look_around, self.looked_around)

    def row(self, title, subtitle, callback):
        row = Adw.ActionRow(title=GLib.markup_escape_text(title), subtitle=GLib.markup_escape_text(subtitle), activatable=True)
        row.add_suffix(Gtk.Image(icon_name="go-next-symbolic"))
        row.connect("activated", callback)
        return row

    def push(self, title, child, end=None):
        view = Adw.ToolbarView(content=child)
        header = Adw.HeaderBar()
        if end:
            header.pack_end(end)
        view.add_top_bar(header)
        self.nav.push(Adw.NavigationPage(title=title, child=view))

    def look_around(self):
        return {kind: lsw.local_way(kind) for kind, _, _ in LOCAL_WAYS}, lsw.found_windows()

    def looked_around(self, result, error):
        if error:
            self.window.toast(error)
            return
        reasons, found = result
        for kind, reason in reasons.items():
            if reason:
                self.local_rows[kind].set_subtitle(GLib.markup_escape_text(reason))
        best = next((k for k in ("podman", "docker", "libvirt") if not reasons[k]), None)
        if best:
            self.local_rows[best].add_prefix(Gtk.Image(icon_name="starred-symbolic", tooltip_text="Recommended here"))
        self.existing.remove(self.other)
        for f in found:
            what = f.get("container") or f["vm"]
            self.existing.add(self.row(what, KIND_LABELS[f["kind"]], lambda *_, f=f: self.add_existing(**f)))
        self.existing.add(self.other)

    def add_existing(self, **known):
        self.close()
        AddMachineDialog(self.window, **known).present(self.window)

    # ---- a new Windows

    def show_local(self, kind):
        def checked(reason, error):
            if reason or error:
                self.show_missing(kind, reason or error)
            else:
                self.show_options(kind)
        background(lambda: lsw.local_way(kind), checked)

    def show_missing(self, kind, reason):
        status = Adw.StatusPage(icon_name="dialog-warning-symbolic", title="Not Ready Yet", description=GLib.markup_escape_text(reason))
        if "not installed" in reason and kind != "docker":
            button = Gtk.Button(label="Install It", css_classes=["pill", "suggested-action"], halign=Gtk.Align.CENTER)

            def done(_, error):
                button.set_sensitive(True)
                button.set_label("Install It")
                if error:
                    status.set_description(GLib.markup_escape_text(error))
                else:
                    self.nav.pop()
                    self.show_local(kind)

            def install(*_):
                button.set_sensitive(False)
                button.set_label("Installing…")
                background(lambda: lsw.install_packages(kind), done)
            button.connect("clicked", install)
            status.set_child(button)
        self.push(dict((k, t) for k, t, _ in LOCAL_WAYS)[kind], status)

    def show_options(self, kind):
        defaults = lsw.default_resources()
        page = Adw.PreferencesPage()
        group = Adw.PreferencesGroup(description="Windows runs without a licence at first. Enter yours in its Settings when it is ready.")
        taken = self.window.data["machines"]
        name = Adw.EntryRow(title="Name", text=next(n for n in ["windows"] + [f"windows{i}" for i in range(2, 99)] if n not in taken))
        # A virtual machine gets Microsoft's plain Windows 11 Pro.
        versions = ["11"] if kind == "libvirt" else list(lsw.VERSIONS)
        version = Adw.ComboRow(title="Windows", model=Gtk.StringList.new([lsw.VERSIONS[v] for v in versions]))
        for row in (name, version):
            group.add(row)
        account = Adw.PreferencesGroup(title="Windows Account", description="Leave the password empty for a random one. lsw signs in for you; it is kept in the keyring.")
        user = Adw.EntryRow(title="User name", text="lsw")
        password = Adw.PasswordEntryRow(title="Password (optional)")
        account.add(user)
        account.add(password)
        size = Adw.PreferencesGroup(title="Size", description="Chosen for this computer. The disk takes only the space Windows uses.")
        spins = {}
        for key, title, low, high in (("memory", "Memory (GB)", 4, 256), ("cpus", "Processors", 1, max(os.cpu_count() or 2, 2)), ("disk", "Disk (GB)", 64, 4096)):
            spins[key] = Adw.SpinRow.new_with_range(low, high, 1)
            spins[key].set_title(title)
            spins[key].set_value(defaults[key])
            size.add(spins[key])
        for g in (group, account, size):
            page.add(g)
        button = Gtk.Button(label="Install", css_classes=["suggested-action"])
        message = Adw.Banner()
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        box.append(message)
        page.set_vexpand(True)
        box.append(page)

        def install(*_):
            args = dict(name=name.get_text().strip(), kind=kind, user=user.get_text().strip(), password=password.get_text(),
                        version=versions[version.get_selected()], resources={k: int(r.get_value()) for k, r in spins.items()},
                        say=lambda text: GLib.idle_add(say, text))
            button.set_sensitive(False)
            page.set_sensitive(False)

            def done(_, error):
                button.set_sensitive(True)
                page.set_sensitive(True)
                if error:
                    say(error)
                    return
                self.close()
                self.window.reload(select=args["name"])
                self.window.toast("Windows is being installed. You can close this window meanwhile.")
            background(lambda: lsw.install_windows(**args), done)

        def say(text):
            message.set_title(GLib.markup_escape_text(text))
            message.set_revealed(True)
            return False
        button.connect("clicked", install)
        self.push(dict((k, t) for k, t, _ in LOCAL_WAYS)[kind], box, button)


class AddMachineDialog(Adw.Dialog):
    """A Windows that exists already; what is known of it is filled in."""

    def __init__(self, window, kind="docker", container="", vm="", uri="qemu:///system", host="127.0.0.1", port=3389, user=""):
        super().__init__(title="Add a PC" if kind == "remote" else "Add a Machine", content_width=460)
        self.window, self.uri = window, uri
        self.unanswered = False
        view = Adw.ToolbarView()
        header = Adw.HeaderBar(show_end_title_buttons=False, show_start_title_buttons=False)
        cancel = Gtk.Button(label="Cancel")
        cancel.connect("clicked", lambda *_: self.close())
        self.add_button = Gtk.Button(label="Add", css_classes=["suggested-action"])
        self.add_button.connect("clicked", self.on_add)
        header.pack_start(cancel)
        header.pack_end(self.add_button)
        view.add_top_bar(header)

        page = Adw.PreferencesPage()
        machine = Adw.PreferencesGroup(description="Where Windows runs. Containers and virtual machines start when an app opens.")
        self.name = Adw.EntryRow(title="Name (like office or work-pc)")
        self.kind = Adw.ComboRow(title="Kind", model=Gtk.StringList.new(list(KIND_LABELS.values())))
        self.container = Adw.EntryRow(title="Container name")
        self.vm = Adw.EntryRow(title="Virtual machine name")
        self.host = Adw.EntryRow(title="Address", text="127.0.0.1")
        self.port = Adw.SpinRow.new_with_range(1, 65535, 1)
        self.port.set_title("Port")
        self.port.set_value(3389)
        for row in (self.name, self.kind, self.container, self.vm, self.host, self.port):
            machine.add(row)
        self.kind.set_selected(list(KIND_LABELS).index(kind))
        self.container.set_text(container)
        self.vm.set_text(vm)
        self.host.set_text("" if kind == "remote" else host)
        self.port.set_value(port)
        self.name.set_text(lsw.slug(container or vm)[:32] if container or vm else "")
        if kind == "remote":
            self.kind.set_visible(False)
            machine.set_description("The PC must allow Remote Desktop and single apps. The setup file does both: run it there once, as administrator.")
            save_row = Adw.ActionRow(title="Setup File for That PC", subtitle="Save it, copy it there and run it")
            save = Gtk.Button(label="Save…", valign=Gtk.Align.CENTER)
            save.connect("clicked", self.on_save_script)
            save_row.add_suffix(save)
            machine.add(save_row)
        self.kind.connect("notify::selected", lambda *_: self.update_kind())

        account = Adw.PreferencesGroup(title="Windows Account", description="The password is kept in the keyring.")
        self.user = Adw.EntryRow(title="User name", text=user)
        self.password = Adw.PasswordEntryRow(title="Password")
        self.domain = Adw.EntryRow(title="Domain (if any)")
        for row in (self.user, self.password, self.domain):
            account.add(row)

        sharing = Adw.PreferencesGroup(title="Sharing")
        self.share = Adw.SwitchRow(title="Share My Home Folder",
                                   subtitle="Windows can read and change everything in it, keys included. Only for machines you trust.")
        sharing.add(self.share)

        for group in (machine, account, sharing):
            page.add(group)
        view.set_content(page)
        self.set_child(view)
        self.update_kind()

    def kind_value(self):
        return list(KIND_LABELS)[self.kind.get_selected()]

    def update_kind(self):
        kind = self.kind_value()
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

    def on_add(self, *_):
        args = dict(name=self.name.get_text().strip(), kind=self.kind_value(), host=self.host.get_text().strip(),
                    port=int(self.port.get_value()), user=self.user.get_text().strip(), password=self.password.get_text(),
                    domain=self.domain.get_text().strip(), container=self.container.get_text().strip(),
                    vm=self.vm.get_text().strip(), uri=self.uri, share_home=self.share.get_active())
        self.add_button.set_sensitive(False)

        def done(added, error):
            self.add_button.set_sensitive(True)
            if error:
                self.window.toast(error)
                return
            if not added:
                # It may just be off: said once, then it's theirs to decide.
                self.unanswered = True
                self.add_button.set_label("Add Anyway")
                self.window.toast(f"No Remote Desktop answers at {args['host']}:{args['port']}. Is the PC on, and has the setup file run there?")
                return
            self.close()
            self.window.reload(select=args["name"])

        def work():
            if args["kind"] == "remote" and not self.unanswered and args["host"] and not lsw.port_open(args, timeout=4):
                return False
            lsw.add_machine(**args)
            return True
        background(work, done)
