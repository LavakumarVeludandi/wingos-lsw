# SPDX-License-Identifier: GPL-3.0-or-later
"""A Windows program or installer opened in Linux: which Windows gets it?"""

from pathlib import Path

from gi.repository import Adw, Gtk, Pango

from .core import KIND_LABELS, background, escape, lsw

# Beside a program, these say that it comes as several files.
PARTS = {".dll", ".cab", ".msi", ".mst", ".pak", ".dat", ".bin", ".inf"}


def comes_as_several(path):
    """A guess for the switch. Never for a folder of all kinds of downloads."""
    installers = others = 0
    for i, f in enumerate(path.parent.iterdir()):
        if i > 500:
            return False
        if f != path:
            installers += f.suffix.lower() == ".exe"
            others += f.suffix.lower() in PARTS
    return bool(others) and installers < 5 and path.parent != Path.home() and path.parent.name != "Downloads"


class ProgramWindow(Adw.ApplicationWindow):
    def __init__(self, app, path):
        super().__init__(application=app, title="Open in Windows", default_width=460, default_height=560, width_request=360, height_request=300)
        self.app, self.path, self.chosen = app, Path(path), None
        view = Adw.ToolbarView()
        view.add_top_bar(Adw.HeaderBar())
        self.stack = Gtk.Stack(transition_type=Gtk.StackTransitionType.CROSSFADE)
        view.set_content(self.stack)
        self.set_content(view)
        try:
            self.data = lsw.load()
        except lsw.Failure as e:
            self.say("dialog-error-symbolic", "Could Not Read Your Machines", str(e))
            return
        if not self.path.is_file() or self.path.suffix.lower() not in lsw.PROGRAM_FILES:
            self.say("dialog-error-symbolic", "Not a Windows Program", f"{self.path.name} can't be opened this way. Windows programs and installers end in .exe or .msi.")
        elif not self.data["machines"]:
            self.say("computer-symbolic", "No Windows Yet", f"Set one up to open {self.path.name}.", "Set Up Windows", self.on_set_up)
        else:
            self.choose()

    def say(self, icon, title, text, button=None, callback=None):
        page = Adw.StatusPage(icon_name=icon, title=escape(title), description=escape(text))
        if button:
            b = Gtk.Button(label=button, halign=Gtk.Align.CENTER, css_classes=["pill", "suggested-action"])
            b.connect("clicked", callback)
            page.set_child(b)
        self.stack.add_child(page)
        self.stack.set_visible_child(page)

    def choose(self):
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=18, margin_top=6, margin_bottom=24, margin_start=18, margin_end=18)
        top = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        top.append(Gtk.Image(icon_name="application-x-executable", pixel_size=64))
        top.append(Gtk.Label(label=self.path.name, css_classes=["title-2"], wrap=True, wrap_mode=Pango.WrapMode.WORD_CHAR, justify=Gtk.Justification.CENTER))
        top.append(Gtk.Label(label="It can do in Windows what any app there can, also with the folders you share. Open only what you trust.",
                             css_classes=["dim-label"], wrap=True, justify=Gtk.Justification.CENTER))
        box.append(top)

        machines = self.data["machines"]
        default = self.data["default"]
        group = Adw.PreferencesGroup(title="Open In")
        first = None
        # The default one first, and chosen unless it can't.
        for name in sorted(machines, key=lambda n: n != default):
            m = machines[name]
            why = lsw.cannot_open_programs(m)
            row = Adw.ActionRow(title=escape(lsw.label(name, m)), subtitle=escape(why or KIND_LABELS[m["kind"]] + (", the default" if name == default and len(machines) > 1 else "")),
                                sensitive=not why)
            if len(machines) == 1:  # Nothing to choose.
                self.chosen = None if why else name
                group.add(row)
                continue
            pick = Gtk.CheckButton(valign=Gtk.Align.CENTER, group=first)
            first = first or pick
            pick.connect("toggled", self.on_pick, name)
            row.add_prefix(pick)
            row.set_activatable_widget(pick)
            if not why and not self.chosen:
                pick.set_active(True)
            group.add(row)
        box.append(group)

        more = Adw.PreferencesGroup()
        self.folder = Adw.SwitchRow(title="Copy the Files Beside It Too", subtitle="For programs that come as several files", active=self.several())
        more.add(self.folder)
        box.append(more)
        # Always in sight, however many machines there are.
        bottom = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12, margin_top=12, margin_bottom=18, margin_start=18, margin_end=18)
        self.error = Gtk.Label(css_classes=["error"], wrap=True, visible=False, justify=Gtk.Justification.CENTER)
        bottom.append(self.error)
        self.open = Gtk.Button(label="Open", halign=Gtk.Align.CENTER, css_classes=["pill", "suggested-action"], sensitive=bool(self.chosen))
        self.open.connect("clicked", self.on_open)
        bottom.append(self.open)
        self.set_default_widget(self.open)
        self.page = Adw.ToolbarView(content=Gtk.ScrolledWindow(child=Adw.Clamp(child=box, maximum_size=480), hscrollbar_policy=Gtk.PolicyType.NEVER))
        self.page.add_bottom_bar(bottom)
        self.stack.add_child(self.page)
        wait = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=18, valign=Gtk.Align.CENTER)
        wait.append(Adw.Spinner(width_request=48, height_request=48, halign=Gtk.Align.CENTER))
        self.waiting = Gtk.Label(wrap=True, justify=Gtk.Justification.CENTER, css_classes=["title-4"])
        wait.append(self.waiting)
        wait.append(Gtk.Label(label="If Windows was shut down, it starts first.", css_classes=["dim-label"]))
        self.wait = wait
        self.stack.add_child(wait)

    def several(self):
        try:
            return comes_as_several(self.path)
        except OSError:
            return False

    def on_pick(self, pick, name):
        if pick.get_active():
            self.chosen = name

    def on_open(self, *_):
        name, m, folder = self.chosen, self.data["machines"][self.chosen], self.folder.get_active()
        self.waiting.set_label(f"Opening in {lsw.label(name, m)}…")
        self.stack.set_visible_child(self.wait)
        self.app.hold()  # Also when this window is closed meanwhile.

        def done(_, error):
            if error and self.is_visible():
                self.error.set_label(error)
                self.error.set_visible(True)
                self.stack.set_visible_child(self.page)
            elif error:
                lsw.notify(f"Could not open {self.path.name}", error)
            else:
                self.close()
            self.app.release()
        background(lambda: lsw.open_program(name, m, self.path, folder), done)

    def on_set_up(self, *_):
        self.app.activate()
        self.close()
