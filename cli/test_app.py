# SPDX-License-Identifier: GPL-3.0-or-later
"""Clicks through the app's window with machines of its own. Needs GTK and a
screen: skipped without. Run it on a hidden one (mutter --headless)."""

import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
try:
    import gi
    gi.require_version("Gtk", "4.0")
    from gi.repository import GLib, Gtk
    SCREEN = Gtk.init_check()
except (ImportError, ValueError):
    SCREEN = False


@unittest.skipUnless(SCREEN, "needs GTK and a screen")
class AppTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        from lsw_app import core, window
        cls.lsw = core.lsw
        base = Path(cls.dir.name)
        for name, path in (("CONFIG", base / "machines.json"), ("STATE", base), ("APPLICATIONS", base / "applications"), ("ICONS", base / "icons")):
            mock.patch.object(core.lsw, name, path).start()
        # Nothing here may reach a real container, the keyring or Windows.
        mock.patch.object(core.lsw, "runtime_state", return_value=("stopped", "")).start()
        mock.patch.object(core.lsw, "port_open", return_value=False).start()
        mock.patch.object(core.lsw, "connected_machine", return_value=None).start()
        mock.patch.object(core.lsw, "update_autostart").start()
        mock.patch.object(core.lsw, "refresh_applications").start()
        mock.patch.object(core.lsw, "forget_password").start()
        cls.run_app = mock.patch.object(core.lsw, "run").start()
        cls.app = window.App()
        cls.app.set_application_id(None)
        cls.app.register(None)
        cls.Window = window.Window

    @classmethod
    def tearDownClass(cls):
        mock.patch.stopall()
        cls.dir.cleanup()

    def settle(self, seconds=0.4):
        loop = GLib.MainLoop()
        GLib.timeout_add(int(seconds * 1000), loop.quit)
        loop.run()

    def setUp(self):
        app = {"id": "word", "name": "Word", "program": "C:\\word.exe", "source": "start", "last_used": 5}
        self.lsw.save({"default": "pc", "machines": {
            "pc": {"kind": "podman", "host": "127.0.0.1", "port": 1, "user": "me", "container": "c", "created": True,
                   "apps": [app, {"id": "paint", "name": "Paint", "program": "C:\\paint.exe", "source": "found"}]},
            "office": {"kind": "remote", "host": "office", "port": 3389, "user": "me"}}})
        self.window = self.Window(self.app)
        self.window.present()
        self.settle()

    def tearDown(self):
        self.window.destroy()

    def saved(self):
        return self.lsw.load()["machines"]

    def test_every_page_of_every_machine(self):
        for name in ("pc", "office"):
            for page in ("overview", "apps", "sharing", "devices", "behaviour", "about"):
                self.window.show_machine(name, page)
                self.settle(0.1)
                self.assertEqual((self.window.machine_page().name, self.window.machine_page().page), (name, page))
        self.window.nav.pop()
        self.settle()
        self.assertIsNone(self.window.machine_page())

    def test_pin_shows_and_is_saved(self):
        self.window.show_machine("pc", "apps")
        self.window.pin_app("pc", self.saved()["pc"]["apps"][1], True)
        self.settle()
        self.assertTrue(self.saved()["pc"]["apps"][1]["pinned"])
        self.assertEqual([a["name"] for _, g, a in self.window.machine_page().app_rows if g.get_title() == "Pinned"], ["Paint"])

    def test_search_finds_opens_and_runs(self):
        self.window.home.search.set_text("wor")
        self.assertEqual([a["id"] for _, a in self.window.home.matches()], ["word"])
        self.window.home.open_first()
        self.settle()
        self.assertEqual(self.run_app.call_args.kwargs["app"]["id"], "word")
        self.window.show_machine("pc", "apps")
        page = self.window.machine_page()
        page.search.set_text("notepad a.txt")
        page.filter_apps()
        page.open_typed()
        self.settle()
        self.assertEqual(self.run_app.call_args.args[2:], ("notepad", ["a.txt"]))

    def test_switch_is_saved_and_isolate_greys_the_rest(self):
        self.window.show_machine("pc", "sharing")
        page = self.window.machine_page()
        row = mock.Mock(get_active=lambda: True, get_title=lambda: "Isolate")
        page.on_switch(row, None, "isolated")
        self.settle()
        self.assertTrue(self.saved()["pc"]["isolated"])
        self.assertNotIn("disks", self.saved()["pc"])  # Its own setting is kept as it was.

    def test_rename(self):
        self.window.show_machine("pc", "about")
        self.window.machine_page().on_label(mock.Mock(get_text=lambda: "Home PC"))
        self.settle()
        self.assertEqual(self.window.machine_page().side_name.get_label(), "Home PC")

    def test_machine_gone(self):
        self.window.show_machine("pc")
        self.lsw.remove_machine("pc")
        self.window.machine_page().gone(None, None)
        self.settle(0.6)
        self.assertIsNone(self.window.machine_page())
        self.assertEqual(list(self.window.home.states), ["office"])

    def test_no_machines_at_all(self):
        self.lsw.save({"default": None, "machines": {}})
        self.window.reload()
        self.settle()
        self.assertEqual(self.window.home.states, {})


if __name__ == "__main__":
    unittest.main()
