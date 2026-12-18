# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for the parts of lsw that need no machine: python3 -m unittest cli/test_lsw.py"""

import importlib.machinery
import importlib.util
import unittest
from pathlib import Path

_path = str(Path(__file__).with_name("lsw"))
_loader = importlib.machinery.SourceFileLoader("lsw", _path)
_spec = importlib.util.spec_from_loader("lsw", _loader)
lsw = importlib.util.module_from_spec(_spec)
_loader.exec_module(lsw)


class ShellConf(unittest.TestCase):
    def test_values_quotes_and_comments(self):
        conf = lsw.parse_shell_conf('RDP_USER="me"\n# RDP_PASS="old"\nRDP_PASS=\'p a$s"\'\nRDP_PORT=3390 # port\nRDP_DOMAIN=""\n')
        self.assertEqual(conf["RDP_USER"], "me")
        self.assertEqual(conf["RDP_PASS"], 'p a$s"')
        self.assertEqual(conf["RDP_PORT"], "3390")
        self.assertEqual(conf["RDP_DOMAIN"], "")

    def test_never_runs_anything(self):
        conf = lsw.parse_shell_conf('RDP_PASS="$(touch /tmp/lsw-pwned)"\n')
        self.assertEqual(conf["RDP_PASS"], "$(touch /tmp/lsw-pwned)")
        self.assertFalse(Path("/tmp/lsw-pwned").exists())


class WindowsArgs(unittest.TestCase):
    def test_quoting(self):
        self.assertEqual(lsw.windows_args(["/c", "exit"]), "/c exit")
        self.assertEqual(lsw.windows_args([r"\\tsclient\home\My File.txt"]), r'"\\tsclient\home\My File.txt"')
        self.assertEqual(lsw.windows_args(['say "hi"']), r'"say \"hi\""')
        self.assertEqual(lsw.windows_args([r"C:\dir with space\\"]), '"C:\\dir with space\\\\\\\\"')
        self.assertEqual(lsw.windows_args([""]), '""')


class Programs(unittest.TestCase):
    def test_names(self):
        self.assertEqual(lsw.program_parts("notepad"), ("notepad.exe", "lsw-notepad", "notepad"))
        self.assertEqual(lsw.program_parts(r"C:\Program Files\App\My App.exe")[1:], ("lsw-my-app", "My App"))


class Detected(unittest.TestCase):
    def test_lists_in_step(self):
        text = 'NAMES=()\nNAMES+=("Paint .NET")\nEXES+=("C:\\Program Files\\paint.net\\paintdotnet.exe")\nICONS+=("iVBOR")\n'
        self.assertEqual(lsw.parse_detected(text), [{"name": "Paint .NET", "program": "C:\\Program Files\\paint.net\\paintdotnet.exe", "icon": "iVBOR"}])


class Paths(unittest.TestCase):
    def test_home_files_and_refusals(self):
        import os, tempfile
        with tempfile.TemporaryDirectory() as home:
            old = os.environ.get("HOME")
            os.environ["HOME"] = home
            try:
                Path(home, "Docs").mkdir()
                f = Path(home, "Docs", "a b.docx")
                f.write_text("x")
                self.assertEqual(lsw.to_windows_path(str(f), {"share_home": True}), "\\\\tsclient\\home\\Docs\\a b.docx")
                self.assertEqual(lsw.to_windows_path("/c", {"share_home": True}), "/c")
                with self.assertRaises(lsw.Failure):
                    lsw.to_windows_path(str(f), {"share_home": False})
                with self.assertRaises(lsw.Failure):
                    lsw.to_windows_path("/etc/hostname", {"share_home": True})
            finally:
                os.environ["HOME"] = old


class Devices(unittest.TestCase):
    def test_defaults_and_switches(self):
        self.assertEqual(lsw.device_args({"kind": "docker"}), ["/sound", "/printer"])
        self.assertEqual(lsw.device_args({"kind": "remote"}), ["/sound"])
        self.assertEqual(lsw.device_args({"kind": "remote", "sound": False, "microphone": True, "printers": True}),
                         ["/microphone", "/printer"])

    def test_folders(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            inner = Path(d, "Work", "Inner")
            inner.mkdir(parents=True)
            Path(inner, "f.txt").write_text("x")
            m = {"kind": "docker", "folders": [{"name": "Work", "path": str(Path(d, "Work"))}, {"name": "In", "path": str(inner)}]}
            self.assertIn(f"/drive:Work,{Path(d, 'Work')}", lsw.device_args(m))
            # The innermost share wins.
            self.assertEqual(lsw.to_windows_path(str(inner / "f.txt"), m), "\\\\tsclient\\In\\f.txt")
            for bad in ("home", "Work", "work", "a,b", "", "x" * 40, "../x", "a/b"):
                with self.assertRaises(lsw.Failure, msg=bad):
                    lsw.check_folder(bad, d, m)
            with self.assertRaises(lsw.Failure):
                lsw.check_folder("ok", "/", m)
            with self.assertRaises(lsw.Failure):
                lsw.check_folder("ok", str(inner / "f.txt"), m)
            comma = Path(d, "a,b")
            comma.mkdir()
            with self.assertRaises(lsw.Failure):
                lsw.check_folder("ok", str(comma), m)
            self.assertEqual(lsw.check_folder("ok", str(inner), m), str(inner.resolve()))


class Idle(unittest.TestCase):
    def test_connections(self):
        ss = ("0 0 127.0.0.1:50122 127.0.0.1:3389\n0 0 [::ffff:127.0.0.1]:4 [::ffff:127.0.0.1]:3389\n"
              "0 0 127.0.0.1:3389 127.0.0.1:50122\n0 0 10.0.0.2:5 10.0.0.9:3389\n")
        self.assertEqual(lsw.rdp_connections({"host": "127.0.0.1", "port": 3389}, ss), 2)
        self.assertEqual(lsw.rdp_connections({"host": "127.0.0.1", "port": 3390}, ss), 0)
        self.assertFalse(lsw.setting({"kind": "docker"}, "pause_idle"))


class DesktopExec(unittest.TestCase):
    def test_quote(self):
        self.assertEqual(lsw.desktop_quote("run"), "run")
        self.assertEqual(lsw.desktop_quote("/home/me/My Apps/lsw"), '"/home/me/My Apps/lsw"')
        self.assertEqual(lsw.desktop_quote('a"$b'), '"a\\\\"\\\\$b"')


class ImportWinApps(unittest.TestCase):
    def test_entries_scan_and_duplicates(self):
        import base64, tempfile
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            (d / "apps" / "word-o365").mkdir(parents=True)
            (d / "apps" / "word-o365" / "info").write_text('NAME="Word"\nFULL_NAME="Microsoft Word"\nWIN_EXECUTABLE="C:\\Office\\WINWORD.EXE"\nMIME_TYPES="application/msword;"\n')
            (d / "apps" / "word-o365" / "icon.svg").write_text("<svg/>")
            png = base64.b64encode(b"\x89PNG\r\n\x1a\nrest").decode()
            (d / "detected").write_text(f'NAMES+=("Word again")\nEXES+=("C:\\office\\winword.exe")\nICONS+=("{png}")\n'
                                        f'NAMES+=("Tool")\nEXES+=("C:\\Tools\\tool.exe")\nICONS+=("{png}")\n'
                                        'NAMES+=("Bad icon")\nEXES+=("C:\\Tools\\bad.exe")\nICONS+=("not base64!")\n')
            lsw.WINAPPS_DATA, lsw.ICONS = d, d / "icons"
            m = {}
            self.assertEqual(lsw.import_winapps_apps("pc", m), 3)
            self.assertEqual([a["id"] for a in m["apps"]], ["word-o365", "tool", "bad"])
            self.assertEqual(m["apps"][0]["mime"], ["application/msword"])
            self.assertTrue(Path(m["apps"][0]["icon"]).is_file())
            self.assertTrue(Path(m["apps"][1]["icon"]).read_bytes().startswith(b"\x89PNG"))
            self.assertNotIn("icon", m["apps"][2])
            self.assertEqual(lsw.import_winapps_apps("pc", m), 0)


if __name__ == "__main__":
    unittest.main()


class StartMenu(unittest.TestCase):
    def test_adds_keeps_and_removes(self):
        import base64, tempfile
        with tempfile.TemporaryDirectory() as d:
            lsw.ICONS = Path(d)
            png = base64.b64encode(b"\x89PNG\r\n\x1a\nrest").decode()
            m = {"apps": [{"id": "word", "name": "Word", "program": "C:\\Office\\WINWORD.EXE", "source": "winapps"}]}
            found = [{"name": "Word", "program": "c:\\office\\winword.exe", "icon": png},
                     {"name": "Paint.NET", "program": "C:\\Program Files\\paint.net\\paintdotnet.exe", "icon": png},
                     {"name": "Web page", "program": "https://example.com"},
                     {"name": "", "program": "C:\\x.exe"}]
            added, removed = lsw.sync_apps("pc", m, found)
            self.assertEqual([a["id"] for a in added], ["paint-net"])
            self.assertEqual(removed, [])
            self.assertTrue(Path(m["apps"][0]["icon"]).is_file())  # The known app gets the icon it lacked.
            # Paint.NET uninstalled: it goes; Word, from WinApps, stays.
            added, removed = lsw.sync_apps("pc", m, found[:1])
            self.assertEqual(([a["id"] for a in added], [a["id"] for a in removed]), ([], ["paint-net"]))
            self.assertEqual([a["id"] for a in m["apps"]], ["word"])
            # An empty list is a failed scan: nothing is removed.
            self.assertEqual(lsw.sync_apps("pc", m, []), ([], []))


class StartAtLogin(unittest.TestCase):
    def test_entry_follows_machines(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            lsw.AUTOSTART = Path(d) / "autostart" / "x.desktop"
            data = {"machines": {"pc": {"kind": "podman", "start_at_login": True}, "far": {"kind": "remote", "start_at_login": True}}}
            lsw.update_autostart(data)
            self.assertIn(" autostart", lsw.AUTOSTART.read_text())
            data["machines"]["pc"]["start_at_login"] = False
            lsw.update_autostart(data)  # A remote PC alone is never started.
            self.assertFalse(lsw.AUTOSTART.exists())


class SameFolders(unittest.TestCase):
    def test_lines(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            home = Path(d)
            (home / "Docs").mkdir()
            (home / "Desk").mkdir()
            real_home = lsw.Path.home
            lsw.Path.home = classmethod(lambda cls: home)
            try:
                dirs = {"DOCUMENTS": str(home / "Docs"), "DESKTOP": str(home / "Desk"), "MUSIC": str(home), "VIDEOS": str(home / "gone")}
                real_xdg = lsw.xdg_folders
                lsw.xdg_folders = lambda user_dir=None: real_xdg(user_dir or dirs.get)
                try:
                    # Home shared anyway: through it. Otherwise each folder on its own, never all of home.
                    # Desktop stays Windows' own (downloads keep their internet mark there).
                    self.assertEqual(lsw.same_folders({"same_folders": True, "share_home": True}), ["Documents=\\\\tsclient\\home\\Docs"])
                    m = {"same_folders": True}
                    self.assertEqual(lsw.same_folders(m), ["Documents=\\\\tsclient\\lsw-Documents"])
                    self.assertNotIn("+home-drive", lsw.device_args(m))
                    self.assertIn(f"/drive:lsw-Documents,{home / 'Docs'}", lsw.device_args(m))
                finally:
                    lsw.xdg_folders = real_xdg
            finally:
                lsw.Path.home = real_home


class OpenFromWindows(unittest.TestCase):
    def test_paths_and_refusals(self):
        import os, tempfile
        with tempfile.TemporaryDirectory() as d:
            share = Path(d) / "share"
            (share / "sub").mkdir(parents=True)
            (share / "sub" / "report.pdf").write_text("x")
            (share / "run.sh").write_text("x")
            script = share / "tool"
            script.write_text("x")
            os.chmod(script, 0o755)
            (Path(d) / "secret").write_text("x")
            m = {"folders": [{"name": "work", "path": str(share)}]}
            self.assertEqual(lsw.linux_path_of("\\\\tsclient\\WORK\\sub\\report.pdf", "pc", m), (share / "sub" / "report.pdf").resolve())
            for bad in ("\\\\tsclient\\work\\..\\secret", "\\\\server\\work\\sub\\report.pdf", "\\\\tsclient\\other\\x", "C:\\x.pdf"):
                with self.assertRaises(lsw.Failure):
                    lsw.linux_path_of(bad, "pc", m)
            self.assertTrue(lsw.may_open(share / "sub" / "report.pdf", "application/pdf"))
            self.assertFalse(lsw.may_open(share / "run.sh", "application/x-shellscript"))
            self.assertFalse(lsw.may_open(script, "text/plain"))  # Executable: never.
            self.assertFalse(lsw.may_open(share / "sub" / "report.pdf", "application/x-desktop"))
            self.assertFalse(lsw.may_open(share / "sub" / "report.pdf", "application/x-ms-shortcut"))  # Not listed: no.
            self.assertTrue(lsw.may_open(share / "sub" / "report.pdf", "image/png"))
            self.assertFalse(lsw.may_open(share / "sub" / "report.pdf", "application/vnd.ms-excel.sheet.macroEnabled.12"))
            with self.assertRaises(lsw.Failure):
                lsw.open_from_windows("pc", m, "link", "file:///etc/passwd")

    def test_links(self):
        self.assertEqual(lsw.safe_link("https://example.org/a?b=c"), "https://example.org/a?b=c")
        self.assertIsNone(lsw.safe_link("https:///nohost"))
        self.assertIsNone(lsw.safe_link("javascript:alert(1)"))
        self.assertEqual(lsw.safe_link("mailto:a@b.org?subject=Hi%20there&attach=/home/u/.ssh/id_rsa&body=x"),
                         "mailto:a@b.org?subject=Hi%20there&body=x")
        self.assertIsNone(lsw.safe_link("mailto:--attach=/etc/passwd"))
        self.assertIsNone(lsw.safe_link("mailto:a@b.org%3Fattach%3D%2Fetc%2Fpasswd"))
        self.assertIsNone(lsw.safe_link("mailto:a@b.org?cc=%2Dx"))
        self.assertEqual(lsw.safe_link("mailto:a@b.org,c@d.org"), "mailto:a@b.org,c@d.org")


class Isolated(unittest.TestCase):
    def test_nothing_shared(self):
        m = {"isolated": True, "share_home": True, "folders": [{"name": "w", "path": "/tmp"}], "printers": True, "microphone": True}
        self.assertEqual(lsw.device_args(m), ["/sound", "-clipboard"])


class LinuxApps(unittest.TestCase):
    def test_list_and_open_with(self):
        import os, tempfile
        with tempfile.TemporaryDirectory() as d:
            apps = Path(d) / "applications"
            apps.mkdir()
            (apps / "viewer.desktop").write_text("[Desktop Entry]\nType=Application\nName=Viewer\nExec=viewer %f\nMimeType=application/pdf;\n")
            (apps / "term.desktop").write_text("[Desktop Entry]\nType=Application\nName=Term tool\nExec=tool\nTerminal=true\n")
            (apps / "hidden.desktop").write_text("[Desktop Entry]\nType=Application\nName=H\nExec=h\nNoDisplay=true\n")
            (apps / "lsw-pc-word.desktop").write_text("[Desktop Entry]\nType=Application\nName=Word\nExec=w\n")
            old = (lsw.DATA, os.environ.get("XDG_DATA_DIRS"))
            lsw.DATA = Path(d)
            os.environ["XDG_DATA_DIRS"] = str(Path(d) / "none")
            try:
                found = lsw.linux_apps()
                self.assertEqual([a["id"] for a in found], ["viewer"])
                self.assertEqual(found[0]["types"], ["application/pdf"])
                with self.assertRaises(lsw.Failure):
                    lsw.open_from_windows("pc", {"linux_apps": True}, "app", "term")
            finally:
                lsw.DATA = old[0]
                if old[1] is None:
                    os.environ.pop("XDG_DATA_DIRS", None)
                else:
                    os.environ["XDG_DATA_DIRS"] = old[1]


class ReadOnly(unittest.TestCase):
    def test_view_shared_in_its_place(self):
        import tempfile
        real = lsw.read_only_view
        lsw.read_only_view = lambda path: "/run/view/" + Path(path).name
        try:
            with tempfile.TemporaryDirectory() as d:
                (Path(d) / "work").mkdir()
                (Path(d) / "pics").mkdir()
                work, pics = str(Path(d) / "work"), str(Path(d) / "pics")
                m = {"folders": [{"name": "work", "path": work, "read_only": True}, {"name": "pics", "path": pics}]}
                args = lsw.device_args(m)
                self.assertIn("/drive:work,/run/view/work", args)
                self.assertIn(f"/drive:pics,{pics}", args)
                self.assertEqual(lsw.shared_folders(m)["work"], work)  # Paths from Windows still map to the real folder.
        finally:
            lsw.read_only_view = real


class ReadOnlyChecks(unittest.TestCase):
    def test_overlaps_and_links(self):
        import os, tempfile
        with tempfile.TemporaryDirectory() as d:
            ro = Path(d) / "ro"
            (ro / "sub").mkdir(parents=True)
            outside = Path(d) / "outside"
            outside.mkdir()
            m = {"folders": [{"name": "ro", "path": str(ro), "read_only": True}, {"name": "sub", "path": str(ro / "sub")}]}
            self.assertEqual(lsw.writable_over(m, str(ro), ignore="ro"), str(ro / "sub"))  # A writable share inside it.
            with self.assertRaises(lsw.Failure):
                lsw.check_read_only(m, str(ro), ignore="ro")
            self.assertIsNone(lsw.writable_over({"folders": []}, str(ro)))
            os.symlink(ro / "sub", ro / "absolute")  # Inside, but absolute: from the view, the real folder.
            self.assertEqual(lsw.links_out(str(ro)), ro / "absolute")
            os.unlink(ro / "absolute")
            os.symlink("sub", ro / "relative")
            self.assertIsNone(lsw.links_out(str(ro)))
            os.symlink("../ro/sub", ro / "climbs")  # Leaves and comes back: refused.
            self.assertEqual(lsw.links_out(str(ro)), ro / "climbs")
            os.unlink(ro / "climbs")
            os.symlink(ro, outside / "back")  # A writable share linking into it.
            self.assertEqual(lsw.link_into(str(outside), str(ro)), outside / "back")
            with self.assertRaises(lsw.Failure):
                lsw.check_read_only({"folders": [{"name": "o", "path": str(outside)}]}, str(ro))
            with self.assertRaises(lsw.Failure):
                lsw.check_read_only({"share_home": True}, str(ro))
            os.symlink(outside, ro / "away")
            self.assertEqual(lsw.links_out(str(ro)), ro / "away")
            with self.assertRaises(lsw.Failure):
                lsw.check_read_only({"folders": []}, str(ro))
