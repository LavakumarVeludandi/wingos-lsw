# SPDX-License-Identifier: GPL-3.0-or-later
"""The window: the start page, and a machine's pages over it."""

import os

from gi.repository import Adw, Gdk, Gio, GLib, Gtk

from .core import CSS, background, escape, lsw
from .home import HomePage
from .machine import PAGES, MachineView
from .program import ProgramWindow
from .settings import SettingsDialog, apply_look
from .setup import ExistingPage, SizePage, WaysPage, WelcomePage

APP_ID = "org.wingos.lsw.App"
REFRESH_SECONDS = 3
NARROW = "max-width: 640sp"


class Window(Adw.ApplicationWindow):
    def __init__(self, app):
        super().__init__(application=app, title="WingOS-LSW", default_width=1000, default_height=720, width_request=360, height_request=300)
        self.toasts = Adw.ToastOverlay()
        self.nav = Adw.NavigationView()
        self.toasts.set_child(self.nav)
        self.set_content(self.toasts)
        self.narrow = Adw.Breakpoint.new(Adw.BreakpointCondition.parse(NARROW))
        self.add_breakpoint(self.narrow)
        self.is_narrow = False
        self.split = None
        self.narrow.connect("apply", lambda *_: self.on_narrow(True))
        self.narrow.connect("unapply", lambda *_: self.on_narrow(False))
        action = Gio.SimpleAction.new("setup", None)
        action.connect("activate", lambda *_: self.nav.push(WelcomePage(self)))
        self.add_action(action)
        action = Gio.SimpleAction.new("settings", None)
        action.connect("activate", lambda *_: SettingsDialog(self).present(self))
        self.add_action(action)
        self.data = {"default": None, "machines": {}}
        self.load()
        self.home = HomePage(self)
        self.nav.add(self.home)
        self.nav.connect("popped", lambda *_: (self.load(), self.home.fill()))
        GLib.timeout_add_seconds(REFRESH_SECONDS, self.tick)

    def follow_width(self, split):
        self.split = split
        split.set_collapsed(self.is_narrow)

    def on_narrow(self, narrow):
        self.is_narrow = narrow
        if self.split:
            self.split.set_collapsed(narrow)

    def load(self):
        try:
            self.data = lsw.load()
        except lsw.Failure as e:
            self.toast(str(e))

    def machine_page(self):
        page = self.nav.get_visible_page()
        return page if isinstance(page, MachineView) else None

    def show_machine(self, name, page="overview"):
        self.load()
        if name not in self.data["machines"]:
            self.home.fill()
            return
        view = MachineView(self, name, page)
        self.nav.push(view) if self.nav.get_visible_page() is self.home else self.nav.replace([self.home, view])

    def reload(self, select=None):
        """After machines came or went. The page shown stays, if its machine does."""
        shown = self.machine_page()
        self.load()
        name = select or (shown.name if shown else None)
        if name in self.data["machines"]:
            self.show_machine(name, shown.page if shown and shown.name == name else "overview")
        else:
            self.nav.pop_to_page(self.home)
        self.home.fill()

    def tick(self):
        if self.is_visible() and not self.is_suspended():  # Also while another window is in front.
            self.follow_apps()
            (self.machine_page() or self.home).refresh()
        return True

    def follow_apps(self):
        """Windows' apps synced in the background (lsw sync-apps) show without reopening the window."""
        apps = lambda data: {name: m.get("apps") for name, m in data["machines"].items()}
        try:
            now = lsw.load()
        except lsw.Failure:
            return
        if now["machines"].keys() != self.data["machines"].keys():
            self.reload()  # One came or went.
        elif apps(now) != apps(self.data):
            self.changed()

    def toast(self, text):
        self.toasts.add_toast(Adw.Toast(title=escape(text), timeout=4))

    # ---- apps, from any page

    def changed(self):
        self.load()
        page = self.machine_page()
        page.again() if page else self.home.fill()

    def open_app(self, name, app):
        self.toast(f"Opening {app['name']}…")

        def done(_, error):
            if error:
                self.toast(error)
            self.load()
            (self.machine_page() or self.home).refresh()
        m = self.data["machines"][name]
        background(lambda: lsw.run(name, m, None, [], app=app), done)

    def pin_app(self, name, app, on):
        try:
            lsw.set_pinned(name, app["id"], on)
            self.toast(f"{app['name']} {'pinned' if on else 'unpinned'}")
        except lsw.Failure as e:
            self.toast(str(e))
        GLib.idle_add(self.changed)

    def show_in_grid(self, name, app, on):
        m = self.data["machines"][name]
        background(lambda: lsw.add_shortcut(name, m, app) if on else lsw.remove_shortcut(name, app),
                   lambda _, error: self.toast(error or f"{app['name']} is {'in' if on else 'out of'} the app grid"))

    def force_quit(self, name, app):
        def work():
            if not lsw.connected(name) or lsw.gdbus(name, "ForceQuit", lsw.gvariant_string(lsw.window_app_id(name, app))) != "(true,)":
                raise lsw.Failure(f"{app['name']} isn't open.")
        background(work, lambda _, error: self.toast(error or f"{app['name']} was ended"))

    def on_adopt(self, *_):
        if not lsw.WINAPPS_CONF.exists():
            self.toast("No WinApps setup found.")
            return
        name = "windows" if "windows" not in self.data["machines"] else "winapps"
        args = type("Args", (), {"name": name, "force": False})()
        background(lambda: lsw.cmd_adopt_winapps(args), lambda _, error: self.toast(error) if error else self.reload(select=name))


class App(Adw.Application):
    def __init__(self):
        super().__init__(application_id=APP_ID, flags=Gio.ApplicationFlags.HANDLES_COMMAND_LINE)

    def do_command_line(self, line):
        """lsw-app [MACHINE [PAGE]]: the tray menu opens a machine's page, also in a window that is open already.
        lsw-app FILE: the file manager opens a Windows program.
        lsw-app --setup | --settings: the pages lsw-ui opens here until it has its own."""
        where = line.get_arguments()[1:3]
        if where and where[0] in ("--setup", "--settings"):
            self.do_activate()
            self.main_window().activate_action(where[0][2:], None)
            return 0
        if where and not lsw.NAME_RE.match(where[0]):
            window = ProgramWindow(self, line.create_file_for_arg(where[0]).get_path() or where[0])
            window.present()
            self.maybe_shot(window)
            return 0
        self.do_activate()
        if where and (len(where) < 2 or where[1] in [p[0] for p in PAGES]):
            self.main_window().show_machine(*where)
        return 0

    def main_window(self):
        return next((w for w in self.get_windows() if isinstance(w, Window)), None)

    def do_startup(self):
        Adw.Application.do_startup(self)
        css = Gtk.CssProvider()
        css.load_from_string(CSS)
        Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        apply_look()

    def do_activate(self):
        if window := self.main_window():
            window.present()
            return
        window = Window(self)
        window.present()
        self.maybe_shot(window)

    def maybe_shot(self, window):
        if os.environ.get("LSW_APP_SHOT"):
            GLib.timeout_add(600, self.for_shot, window)

    def for_shot(self, window):
        """For checking the look: the page named in LSW_APP_SHOT_PAGE, a picture of the window, then quit."""
        env = os.environ.get
        if size := env("LSW_APP_SHOT_SIZE"):
            window.set_default_size(*map(int, size.split("x")))
        if env("LSW_APP_SHOT_DARK"):
            Adw.StyleManager.get_default().set_color_scheme(Adw.ColorScheme.FORCE_DARK)
        page = env("LSW_APP_SHOT_PAGE", "home")
        steps = {"setup": lambda: WelcomePage(window), "ways": lambda: WaysPage(window), "size": lambda: SizePage(window, "podman"),
                 "remote": lambda: ExistingPage(window, kind="remote")}
        if isinstance(window, ProgramWindow):
            pass
        elif page in ("settings", "check"):
            dialog = SettingsDialog(window)
            dialog.present(window)
            if page == "check":
                dialog.on_check()
        elif page in steps:
            window.nav.push(steps[page]())
        elif page != "home" and window.data["machines"]:
            window.show_machine(window.data["default"] or next(iter(window.data["machines"])), page)
        GLib.timeout_add(2500, self.save_shot, window, env("LSW_APP_SHOT"))
        return False

    def save_shot(self, window, path):
        snapshot = Gtk.Snapshot()
        Gtk.WidgetPaintable.new(window).snapshot(snapshot, window.get_width(), window.get_height())
        if node := snapshot.to_node():
            window.get_renderer().render_texture(node, None).save_to_png(path)
        self.quit()
        return False
