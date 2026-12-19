# SPDX-License-Identifier: GPL-3.0-or-later
"""The lsw command as a module, and what every page shares."""

import importlib.machinery
import importlib.util
import json
import os
import subprocess
import sys
import threading
import time
from pathlib import Path

from gi.repository import Adw, Gio, GLib, Gsk, Gtk, Pango


def _load_lsw():
    # Beside the starter (/usr/bin), or beside this package in the source.
    starter = Path(os.path.realpath(sys.argv[0])).parent / "lsw"
    path = next(p for p in (Path(__file__).resolve().parent.parent / "lsw", starter) if p.is_file())
    loader = importlib.machinery.SourceFileLoader("lsw", str(path))
    module = importlib.util.module_from_spec(importlib.util.spec_from_loader("lsw", loader))
    loader.exec_module(module)
    return module


lsw = _load_lsw()

KIND_LABELS = {"docker": "Docker container", "podman": "Podman container", "libvirt": "Virtual machine", "remote": "Another PC"}

# Every switch of a machine, on the page it belongs to.
SWITCH_PAGES = {
    "sharing": [
        ("isolated", "Isolate From Linux", "Shares nothing but sound; for programs you don't trust"),
        ("same_folders", "Same Folders as Linux", "Windows' Documents, Pictures, Music and Videos become yours here; what is in them moves over"),
        ("disks", "Windows' Disks in Files", "C: and the others in Files' sidebar while Windows is connected"),
        ("links_in_linux", "Open Links in Linux", "Every link clicked in Windows opens in your browser here; Edge itself stays closed"),
        ("linux_apps", "Linux Apps in Windows", "In its Start menu and its “Open with”"),
    ],
    "devices": [
        ("sound", "Sound", "Windows plays through this computer"),
        ("microphone", "Microphone", "Apps in Windows can record from it"),
        ("camera", "Cameras", "Apps in Windows can use this computer's cameras"),
        ("printers", "Printers", "Windows can print to this computer's printers"),
    ],
    "behaviour": [
        ("start_at_login", "Start at Login", "Windows is ready by the time you open an app"),
        ("pause_idle", "Pause When Idle", "After 10 minutes with no Windows app open, then 10 with no connection"),
        ("follow_theme", "Light or Dark as Linux", "Windows and its apps switch when your desktop does"),
        ("bridge", "Windows Helper", "Needed for new apps in the app grid, drag and drop, links and disks"),
    ],
}
# What Isolate switches off, whatever the switch says.
OVERRULED = {"same_folders", "disks", "links_in_linux", "linux_apps", "microphone", "camera", "printers", "follow_theme"}
# Not for another PC: lsw can't start or pause it.
LOCAL_ONLY = {"start_at_login", "pause_idle"}

CSS = """
.machine-card { padding: 16px; }
.app-tile { padding: 10px 6px; }
.state-running { color: @success_color; } .state-busy { color: @warning_color; }
.state-off { opacity: .7; } .state-bad { color: @error_color; }
.pc-off { opacity: .45; }
button.machine-card:checked { box-shadow: 0 0 0 3px @accent_color; }
"""


def escape(text):
    return GLib.markup_escape_text(str(text))


def background(work, done):
    """Runs work() off the GUI thread and done(result, error) back on it."""
    def run():
        try:
            result, error = work(), None
        except lsw.Failure as e:
            result, error = None, str(e)
        except Exception as e:  # noqa: BLE001 - shown to the user, never lost
            result, error = None, f"{type(e).__name__}: {e}"

        def finish():
            done(result, error)
            return False
        GLib.idle_add(finish)
    threading.Thread(target=run, daemon=True).start()


def machine_status(name, m, fresh=False):
    """What is shown of a machine; slow (asks docker, virsh), so off the GUI thread."""
    setup = None
    if m.get("installing"):
        try:
            done, step, percent = lsw.install_progress(name, go_on=False)
            setup = {"done": done, "step": step, "percent": percent, "error": ""}
        except lsw.Failure as e:
            setup = {"done": False, "step": "", "percent": None, "error": str(e)}
    state, why = lsw.runtime_state(m)
    answering = lsw.port_open(m, timeout=0.5)
    connected, shown = False, 0
    current = lsw.connected_machine()
    if current == name:
        r = subprocess.run(["busctl", "--user", "--json=short", "call", lsw.BUS_NAME, lsw.BUS_PATH, lsw.BUS_NAME, "Status"],
                           text=True, capture_output=True, timeout=5)
        try:
            status = json.loads(json.loads(r.stdout)["data"][0])
            connected = status["connected"]
            shown = sum(1 for w in status["windows"] if w.get("visible"))
        except (ValueError, KeyError, IndexError):
            connected = True
        if fresh and connected:
            try:
                lsw.gdbus("RefreshDetails")  # Shown at the next look, a moment later.
            except lsw.Failure:
                pass  # A client from before the update.
    # Of a machine lsw didn't make, only looked at.
    limits = lsw.limits(m) if fresh and not m.get("resources") else {}
    return {"details": lsw.details(name), "limits": limits, "state": state, "why": why, "answering": answering, "connected": connected, "shown": shown,
            "other": current if current != name else None, "setup": setup}


def state_text(m, status):
    """(text, style) for a machine's state in one line."""
    if status is None:
        return "Checking…", "state-off"
    setup = status["setup"]
    if setup and not setup["done"]:
        if setup["error"]:
            return "Setup stopped", "state-bad"
        return f"{setup['step']}…" + (f" {setup['percent']}%" if setup["percent"] is not None else ""), "state-busy"
    if status["connected"]:
        n = status["shown"]
        return f"Running, {n} window{'' if n == 1 else 's'} open" if n else "Connected, no window open", "state-running"
    if m["kind"] == "remote":
        return ("Ready", "state-running") if status["answering"] else ("Doesn't answer", "state-off")
    if status["state"] == "running":
        return ("Running", "state-running") if status["answering"] else ("Starting up", "state-busy")
    if status["state"] == "stopped":
        return "Shut down", "state-off"
    if status["state"] == "paused":
        return "Paused", "state-off"
    return (f"Unknown: {status['why']}" if status["why"] else "Unknown"), "state-bad"


def set_state(widget, text, style):
    """Text and colour; the widget keeps its other styles."""
    widget.set_label(text)
    for c in ("state-running", "state-busy", "state-off", "state-bad"):
        widget.remove_css_class(c)
    widget.add_css_class(style)


def pc_picture(width):
    picture = Gtk.Picture.new_for_filename(str(Path(__file__).resolve().parent / "pc.svg"))
    picture.set_content_fit(Gtk.ContentFit.CONTAIN)
    # The clamp holds it to this width; on its own it would be as large as the file says.
    clamp = Adw.Clamp(child=picture, maximum_size=width, tightening_threshold=width, valign=Gtk.Align.CENTER)
    clamp.set_size_request(width, int(width * 180 / 260))
    return clamp


def icon_image(path, size=32):
    if path and Path(path).is_file():
        image = Gtk.Image.new_from_file(path)
    else:
        image = Gtk.Image.new_from_icon_name("application-x-executable")
    image.set_pixel_size(size)
    return image


def app_menu(window, name, app):
    """An app's menu: its model, with the actions behind it."""
    group = Gio.SimpleActionGroup()

    def add(action, callback):
        a = Gio.SimpleAction.new(action, None)
        a.connect("activate", lambda *_: callback())
        group.add_action(a)
    add("pin", lambda: window.pin_app(name, app, not app.get("pinned")))
    add("grid", lambda: window.show_in_grid(name, app, not lsw.has_shortcut(name, app)))
    add("quit", lambda: window.force_quit(name, app))
    menu = Gio.Menu()
    menu.append("Unpin" if app.get("pinned") else "Pin", "app-entry.pin")
    menu.append("Remove From App Grid" if lsw.has_shortcut(name, app) else "Show in App Grid", "app-entry.grid")
    menu.append("Force Quit", "app-entry.quit")
    return menu, group


def app_tile(window, name, app, subtitle=None):
    """A big icon with its name; opens the app. Its menu is on a right click or a long press."""
    box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
    box.append(icon_image(app.get("icon"), 48))
    for text, styles in ((app["name"], ["caption-heading"]), (subtitle, ["caption", "dim-label"])):
        if text:
            box.append(Gtk.Label(label=text, wrap=True, wrap_mode=Pango.WrapMode.WORD_CHAR, lines=2, ellipsize=Pango.EllipsizeMode.END,
                                 max_width_chars=12, width_chars=12, justify=Gtk.Justification.CENTER, css_classes=styles))
    button = Gtk.Button(child=box, css_classes=["flat", "app-tile"], tooltip_text=app["name"] + (f", {subtitle}" if subtitle else ""))
    button.connect("clicked", lambda *_: window.open_app(name, app))

    def popup(*_):
        menu, group = app_menu(window, name, app)
        button.insert_action_group("app-entry", group)
        popover = Gtk.PopoverMenu.new_from_model(menu)
        popover.set_parent(button)
        popover.connect("closed", lambda p: GLib.idle_add(p.unparent))
        popover.popup()
    click = Gtk.GestureClick(button=3)
    click.connect("pressed", popup)
    button.add_controller(click)
    press = Gtk.GestureLongPress(touch_only=True)
    press.connect("pressed", popup)
    button.add_controller(press)
    keys = Gtk.ShortcutController()
    keys.add_shortcut(Gtk.Shortcut.new(Gtk.ShortcutTrigger.parse_string("Menu|<Shift>F10"), Gtk.CallbackAction.new(lambda *_: popup() or True)))
    button.add_controller(keys)
    return button


def tiles():
    return Gtk.FlowBox(selection_mode=Gtk.SelectionMode.NONE, homogeneous=True, min_children_per_line=2, max_children_per_line=8,
                       column_spacing=4, row_spacing=4)


def heading(text):
    return Gtk.Label(label=text, xalign=0, css_classes=["heading"], margin_top=12)


def scrolled(child, width=880):
    """A page's content: centred, never wider than it reads well."""
    clamp = Adw.Clamp(child=child, maximum_size=width, margin_top=18, margin_bottom=32, margin_start=12, margin_end=12)
    return Gtk.ScrolledWindow(child=clamp, hscrollbar_policy=Gtk.PolicyType.NEVER, vexpand=True)


def when(time_said):
    """How old a reading is, in words; '' while it is fresh."""
    if not time_said:
        return ""
    old = time.time() - time_said
    if old < 20:
        return ""
    at = GLib.DateTime.new_from_unix_local(int(time_said))
    return at.format("Last seen today at %H:%M" if old < 86400 and at.get_day_of_month() == GLib.DateTime.new_now_local().get_day_of_month()
                     else "Last seen on %-d %B at %H:%M")


def size_text(mb):
    return f"{mb / 1024:.1f} GB" if mb >= 1024 else f"{int(mb)} MB"


class Graph(Gtk.Widget):
    """Percentages, the newest on the right."""

    def __init__(self, points):
        super().__init__(height_request=110, hexpand=True, accessible_role=Gtk.AccessibleRole.IMG)
        self.points = points
        self.update_property([Gtk.AccessibleProperty.LABEL], ["Processor use over the last minutes"])

    def do_snapshot(self, snapshot):
        w, h, points = self.get_width(), self.get_height(), list(self.points)
        if len(points) < 2:
            return
        step = w / (self.points.maxlen - 1)
        start = w - step * (len(points) - 1)
        line, area = Gsk.PathBuilder(), Gsk.PathBuilder()
        area.move_to(start, h)
        for i, value in enumerate(points):
            x, y = start + i * step, 2 + (h - 4) * (1 - min(100, max(0, value)) / 100)
            line.line_to(x, y) if i else line.move_to(x, y)
            area.line_to(x, y)
        area.line_to(w, h)
        area.close()
        colour = Adw.StyleManager.get_default().get_accent_color_rgba()
        light = colour.copy()
        light.alpha = 0.22
        snapshot.append_fill(area.to_path(), Gsk.FillRule.WINDING, light)
        snapshot.append_stroke(line.to_path(), Gsk.Stroke.new(2), colour)


def ask(window, title, body, label, work, keep="Cancel"):
    """Asks before something that can't be taken back."""
    dialog = Adw.AlertDialog(heading=title, body=body)
    dialog.add_response("cancel", keep)
    dialog.add_response("go", label)
    dialog.set_response_appearance("go", Adw.ResponseAppearance.DESTRUCTIVE)
    dialog.connect("response", lambda _, response: work() if response == "go" else None)
    dialog.present(window)
