# SPDX-License-Identifier: GPL-3.0-or-later
"""Clicks through the app's window with machines of its own. Needs GTK and a
screen: skipped without. Run it on a hidden one (mutter --headless)."""

import json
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
        mock.patch.object(core.lsw, "connected", return_value=False).start()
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
            for page in ("overview", "apps", "resources", "sharing", "devices", "behaviour", "about"):
                self.window.show_machine(name, page)
                self.settle(0.1)
                self.assertEqual((self.window.machine_page().name, self.window.machine_page().page), (name, page))
        self.window.nav.pop()
        self.settle()
        self.assertIsNone(self.window.machine_page())

    def press_back(self, page):
        """Presses the Back button that is on that page, as a person does."""
        def find(widget):
            if isinstance(widget, Gtk.Button) and widget.has_css_class("back") and widget.get_mapped():
                return widget
            child = widget.get_first_child()
            while child:
                if found := find(child):
                    return found
                child = child.get_next_sibling()
        find(page).emit("clicked")
        self.settle(0.8)

    def test_one_back_leads_home(self):
        for way in (lambda page: None, lambda page: page.go("apps"), lambda page: page.list.emit("row-activated", page.list.get_row_at_index(2))):
            self.window.show_machine("pc")
            self.settle(0.8)
            page = self.window.machine_page()
            way(page)
            self.settle()
            self.press_back(page.split.get_sidebar())
            self.assertIsNone(self.window.machine_page())

    def test_back_on_a_narrow_window_shows_the_list_first(self):
        self.window.show_machine("pc")
        page = self.window.machine_page()
        page.split.set_collapsed(True)
        self.settle(0.8)
        self.assertTrue(page.split.get_show_content())
        self.press_back(page.split.get_content())
        self.assertIs(self.window.machine_page(), page)
        self.assertFalse(page.split.get_show_content())
        self.press_back(page.split.get_sidebar())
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

    def test_setup_here(self):
        from lsw_app import setup
        ready = {"podman": "Podman is not installed.", "docker": "", "libvirt": "Docker is not installed."}
        with mock.patch.object(self.lsw, "local_way", side_effect=ready.get), mock.patch.object(self.lsw, "found_windows", return_value=[]), \
                mock.patch.object(self.lsw, "install_windows") as install:
            self.window.activate_action("win.setup", None)
            self.window.nav.push(setup.WaysPage(self.window))
            self.settle()
            ways = self.window.nav.get_visible_page()
            self.assertTrue(ways.ways["docker"]["card"].get_active())  # The first that is ready.
            self.assertTrue(ways.button.get_sensitive())
            ways.ways["podman"]["card"].set_active(True)
            self.assertFalse(ways.button.get_sensitive())
            self.assertIsNotNone(ways.ways["podman"]["install"])
            ways.ways["docker"]["card"].set_active(True)
            ways.on_button()
            size = self.window.nav.get_visible_page()
            with mock.patch.object(self.lsw, "memory_free", return_value=5.0):
                size.spins["memory"].set_value(6)
                size.check_memory()
                self.assertTrue(size.warning.get_visible())
                self.assertIn("less", size.warning.get_label())
                size.spins["memory"].set_value(4)
                self.assertNotIn("less", size.warning.get_label())  # 4 GB is the least it can have.
                size.spins["memory"].set_value(6)
            size.on_button()
            self.settle()
            self.assertEqual((install.call_args.kwargs["kind"], install.call_args.kwargs["resources"]["memory"]), ("docker", 6))

    def test_setup_error_stays_on_the_page(self):
        from lsw_app import setup
        page = setup.SizePage(self.window, "podman")
        self.window.nav.push(page)
        with mock.patch.object(self.lsw, "install_windows", side_effect=self.lsw.Failure("No room")):
            page.on_button()
            self.settle()
        self.assertIs(self.window.nav.get_visible_page(), page)
        self.assertEqual(page.message.get_label(), "No room")
        self.assertTrue(page.button.get_sensitive())

    def test_another_pc_that_does_not_answer(self):
        from lsw_app import setup
        page = setup.ExistingPage(self.window, kind="remote")
        self.window.nav.push(page)
        page.host.set_text("far")
        with mock.patch.object(self.lsw, "add_machine") as add:
            page.on_button()
            self.settle()
            add.assert_not_called()
            page.on_button()  # "Add Anyway".
            self.settle()
            self.assertEqual(add.call_args.kwargs["kind"], "remote")

    def test_installing_shows_its_steps_and_can_be_cancelled(self):
        data = self.lsw.load()
        data["machines"]["pc"]["installing"] = True
        self.lsw.save(data)
        with mock.patch.object(self.lsw, "install_progress", return_value=(False, "Installing Windows", None)), mock.patch.object(self.lsw, "cancel_install") as cancel:
            self.window.show_machine("pc")
            self.settle()
            page = self.window.machine_page()
            self.assertEqual([m.get_icon_name() for _, m in page.steps],
                             ["object-select-symbolic", "object-select-symbolic", "media-playback-start-symbolic", "content-loading-symbolic"])
            with mock.patch("lsw_app.machine.ask", side_effect=lambda *a, **k: a[4]()):
                page.on_cancel()
            self.settle()
            cancel.assert_called_once_with("pc")

    def test_details_and_attention(self):
        import time
        usage = {"cpu": 42, "memory": 3000, "memoryTotal": 8192, "disk": 63000, "diskTotal": 65536, "programs": [["word.exe", 620], ["dwm.exe", 40]]}
        facts = {"edition": "Professional", "version": "25H2", "build": "26200", "activated": False, "restart": False}

        def say(t):
            self.lsw.details_file("pc").write_text(json.dumps({"facts": facts | {"time": t}, "usage": usage | {"time": t}}))
        self.addCleanup(lambda: self.lsw.details_file("pc").unlink(missing_ok=True))
        say(time.time())
        self.window.show_machine("pc")
        self.settle()
        page = self.window.machine_page()
        self.assertEqual(page.meters["cpu"][0].get_label(), "42%")
        self.assertEqual([k for k, _, _ in page.cared], ["disk", "activate"])
        page.go("resources")
        self.settle()
        self.assertTrue(page.usage_more.get_visible())
        first = page.programs.get_row_at_index(0)
        self.assertEqual(first.get_title(), "Word")  # The app's name, not its file's.
        say(time.time() - 7200)
        page.refresh()
        self.settle()
        self.assertFalse(page.usage_more.get_visible())  # Old: no graph, and how busy it was isn't shown.
        self.assertEqual(page.meters["cpu"][0].get_label(), "–")
        self.assertTrue(page.meter_age.get_visible())

    def test_limits(self):
        data = self.lsw.load()
        data["machines"]["pc"]["resources"] = {"memory": 4, "cpus": 1, "disk": 64}
        self.lsw.save(data)
        self.window.show_machine("pc", "resources")
        self.settle()
        self.window.machine_page().spins["memory"].set_value(5)
        self.settle()
        self.assertEqual(self.saved()["pc"]["resources"], {"memory": 5, "cpus": 1, "disk": 64})

    def test_no_machines_at_all(self):
        self.lsw.save({"default": None, "machines": {}})
        self.window.reload()
        self.settle()
        self.assertEqual(self.window.home.states, {})


if __name__ == "__main__":
    unittest.main()
