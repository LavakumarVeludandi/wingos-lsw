# SPDX-License-Identifier: GPL-3.0-or-later
"""The settings of lsw itself; each machine has its own on its pages."""

from gi.repository import Adw, Gtk

from .core import background, escape, lsw

LOOKS = (("system", "As the Desktop", Adw.ColorScheme.DEFAULT), ("light", "Light", Adw.ColorScheme.FORCE_LIGHT), ("dark", "Dark", Adw.ColorScheme.FORCE_DARK))
WEBSITE = "https://github.com/LavakumarVeludandi/wingos-lsw"


def apply_look():
    try:
        look = lsw.preference("look")
    except lsw.Failure:
        return  # The window says what is wrong with the file.
    Adw.StyleManager.get_default().set_color_scheme(next((scheme for key, _, scheme in LOOKS if key == look), Adw.ColorScheme.DEFAULT))


class SettingsDialog(Adw.PreferencesDialog):
    def __init__(self, window):
        super().__init__(title="Settings", search_enabled=False)
        self.window = window
        page = Adw.PreferencesPage()
        self.add(page)

        group = Adw.PreferencesGroup(title="Windows")
        machines = window.data["machines"]
        if machines:
            names = list(machines)
            row = Adw.ComboRow(title="Default Windows", subtitle="Offered first for programs, and used by lsw in a terminal",
                               model=Gtk.StringList.new([lsw.label(n, machines[n]) for n in names]),
                               selected=names.index(window.data["default"]) if window.data["default"] in names else Gtk.INVALID_LIST_POSITION)
            row.connect("notify::selected", lambda row, _: self.save(lambda: self.set_default_machine(names[row.get_selected()])))
            group.add(row)
        self.programs = Adw.SwitchRow(title="Open .exe and .msi Files", subtitle="Instead of Wine or Bottles; off, what opened them before does again", sensitive=False)
        group.add(self.programs)
        self.changing = True
        background(lsw.opens_programs, self.show_programs)
        self.programs.connect("notify::active", self.on_programs)
        grid = Adw.SwitchRow(title="New Apps Go to the App Grid", subtitle="As soon as they are installed in Windows", active=lsw.preference("new_apps"))
        grid.connect("notify::active", lambda row, _: self.save(lambda: lsw.set_preference("new_apps", row.get_active())))
        group.add(grid)
        idle = Adw.SpinRow.new_with_range(1, 240, 5)
        idle.set_title("Minutes Until Windows Pauses")
        idle.set_subtitle("With no app open; only for machines with Pause When Idle")
        idle.set_value(lsw.preference("idle_minutes"))
        idle.connect("notify::value", lambda row, _: self.save(lambda: lsw.set_preference("idle_minutes", int(row.get_value()))))
        group.add(idle)
        page.add(group)

        group = Adw.PreferencesGroup(title="This App")
        keys = [key for key, _, _ in LOOKS]
        look = Adw.ComboRow(title="Appearance", model=Gtk.StringList.new([title for _, title, _ in LOOKS]),
                            selected=keys.index(lsw.preference("look")) if lsw.preference("look") in keys else 0)
        look.connect("notify::selected", lambda row, _: (self.save(lambda: lsw.set_preference("look", keys[row.get_selected()])), apply_look()))
        group.add(look)
        for title, subtitle, callback in (("Check for Problems", "What this desktop and each Windows lack, and what to do about it", self.on_check),
                                          ("About", f"Version {lsw.VERSION}", self.on_about)):
            row = Adw.ActionRow(title=title, subtitle=subtitle, activatable=True)
            row.add_suffix(Gtk.Image(icon_name="go-next-symbolic"))
            row.connect("activated", callback)
            group.add(row)
        self.updates = Adw.ActionRow(title="Updates", subtitle="Asking GitHub…")
        self.update_button = Gtk.Button(label="Update", valign=Gtk.Align.CENTER, visible=False, css_classes=["suggested-action"])
        self.update_button.connect("clicked", self.on_update)
        self.updates.add_suffix(self.update_button)
        group.add(self.updates)
        background(lsw.find_update, self.show_update)
        page.add(group)

    def show_update(self, found, error):
        if error:
            self.updates.set_subtitle(escape(error))
            return
        release, self.update = found
        self.updates.set_subtitle(f"Release {self.update['release']} is out; this is release {release}" if self.update else f"Up to date: release {release}")
        self.update_button.set_visible(bool(self.update))

    def on_update(self, button):
        button.set_sensitive(False)
        self.updates.set_subtitle(f"Installing release {self.update['release']}…")

        def done(_, error):
            if error:
                button.set_sensitive(True)
                self.updates.set_subtitle(escape(error))
                return
            button.set_visible(False)
            self.updates.set_subtitle(f"Release {self.update['release']} is installed: close WingOS-LSW and open it again")
        background(lambda: lsw.install_update(self.update), done)

    def save(self, work):
        try:
            work()
        except lsw.Failure as e:
            self.say(str(e))
        self.window.changed()

    def say(self, text):
        self.add_toast(Adw.Toast(title=escape(text), timeout=5))

    def set_default_machine(self, name):
        data = lsw.load()
        lsw.machine(data, name)
        data["default"] = name
        lsw.save(data)

    def show_programs(self, on, error):
        self.changing = True
        self.programs.set_active(bool(on))
        self.programs.set_sensitive(not error)
        self.changing = False

    def on_programs(self, row, _):
        if self.changing:
            return
        row.set_sensitive(False)
        on = row.get_active()

        def done(_, error):
            if error:
                self.say(error)
            background(lsw.opens_programs, self.show_programs)  # As it is now, whatever was asked.
        background(lambda: lsw.set_opens_programs(on), done)

    def on_check(self, *_):
        page = Adw.PreferencesPage()
        view = Adw.ToolbarView(content=Adw.Spinner())
        view.add_top_bar(Adw.HeaderBar())
        self.push_subpage(Adw.NavigationPage(title="Check for Problems", child=view))

        def done(parts, error):
            if error:
                view.set_content(Adw.StatusPage(icon_name="dialog-error-symbolic", title="The Check Failed", description=escape(error)))
                return
            for title, checks in parts:
                group = Adw.PreferencesGroup(title=escape(title))
                for what, good, todo, needed in checks:
                    row = Adw.ActionRow(title=escape(what), subtitle=escape("" if good else todo))
                    icon, style, means = (("object-select-symbolic", "success", "Fine") if good else
                                          ("dialog-error-symbolic", "error", "Needed") if needed else ("dialog-warning-symbolic", "warning", "Missing"))
                    row.add_suffix(Gtk.Image(icon_name=icon, css_classes=[style], tooltip_text=means))
                    group.add(row)
                page.add(group)
            view.set_content(page)
        background(lambda: lsw.check_all(lsw.load()), done)

    def on_about(self, *_):
        Adw.AboutDialog(application_name="WingOS-LSW", application_icon="org.wingos.lsw.App", version=lsw.VERSION,
                        comments="Windows apps as windows on Linux", website=WEBSITE, issue_url=f"{WEBSITE}/issues",
                        license_type=Gtk.License.GPL_3_0).present(self.window)
