# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for the parts of lsw that need no machine: python3 -m unittest cli/test_lsw.py"""

import importlib.machinery
import importlib.util
import os
import socket
import json
import re
import tempfile
import subprocess
from unittest import mock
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


class Installing(unittest.TestCase):
    def test_progress_from_the_container(self):
        arrow = "\x1b[1;34m\u276f \x1b[1;36m"
        log = f"{arrow}Requesting Windows 11 from the Microsoft servers...\x1b[0m\n"
        self.assertEqual(lsw.progress_of(log), ("Starting", None))
        log += f"{arrow}Downloading Windows 11...\x1b[0m\n"
        self.assertEqual(lsw.progress_of(log), ("Downloading Windows", 0))
        log += "10% \u2192 20% \u2192 30%"
        self.assertEqual(lsw.progress_of(log), ("Downloading Windows", 30))
        log += f" \u2192 100%\n{arrow}Adding drivers to image...\x1b[0m\n"
        self.assertEqual(lsw.progress_of(log), ("Preparing the installation", None))
        log += f"{arrow}Windows started successfully, visit http://127.0.0.1:8006/\x1b[0m\n"
        self.assertEqual(lsw.progress_of(log), ("Installing Windows", None))

    def test_an_error_it_got_over(self):
        blocked = "\u276f ERROR: Microsoft blocked the automated download request based on your IP address.\n"
        log = "\u276f Requesting Windows 11 from the Microsoft servers...\n" + blocked
        self.assertEqual(lsw.progress_of(log), ("ERROR: Microsoft blocked the automated download request based on your IP address.", None))
        log += "\u276f Microsoft download request failed, retrying using a different method...\n" + blocked + "\u276f Downloading Windows 11 using a static link...\n"
        self.assertEqual(lsw.progress_of(log), ("Downloading Windows", 0))

    def test_password_stays_off_the_command_line(self):
        m = {"user": "me", "port": 3390, "version": "11", "resources": {"memory": 4, "cpus": 2, "disk": 64}, "image": "localhost/lsw-windows:x"}
        self.assertNotIn("PASSWORD", lsw.container_command("podman", "lsw-x", m, False))
        cmd = lsw.container_command("podman", "lsw-x", m, True)
        self.assertEqual(cmd[cmd.index("PASSWORD") - 1], "-e")
        self.assertFalse(any(c.startswith("PASSWORD=") for c in cmd))
        # Only this computer reaches it, and Windows' screen isn't published.
        ports = [cmd[i + 1] for i, c in enumerate(cmd) if c == "-p"]
        self.assertEqual(ports, ["127.0.0.1:3390:3389/tcp", "127.0.0.1:3390:3389/udp"])

    def test_accounts(self):
        lsw.check_windows_account("Jane Doe", "p")
        for user in ("", "a/b", "x" * 21, "Administrator", "a&b", "dot."):
            with self.assertRaises(lsw.Failure):
                lsw.check_windows_account(user, "p")
        for password in ("", "a\nb", "x" * 128):
            with self.assertRaises(lsw.Failure):
                lsw.check_windows_account("me", password)

    def test_answer_file(self):
        import base64
        import xml.etree.ElementTree as ET
        root = ET.fromstring(lsw.answer_file("Jane Doe", 'p&<"w', "de-DE"))
        ns = {"u": "urn:schemas-microsoft-com:unattend"}
        self.assertEqual(root.find(".//u:LocalAccount/u:Name", ns).text, "Jane Doe")
        secret = root.find(".//u:LocalAccount/u:Password/u:Value", ns).text
        self.assertEqual(base64.b64decode(secret).decode("utf-16-le"), 'p&<"wPassword')
        self.assertIn(r"C:\lsw-setup\install.bat", root.find(".//u:CommandLine", ns).text)

    def test_windows_scripts_end_with_the_ready_sign(self):
        script = lsw.setup_script().decode()
        self.assertNotIn("\n", script.replace("\r\n", ""))
        self.assertGreater(script.index("UserAuthentication /t"), script.index("fAllowUnlistedRemotePrograms"))
        # Nobody gets in before signing in is required.
        self.assertGreater(script.index("fDenyTSConnections"), script.index("UserAuthentication /t"))
        install = lsw.INSTALL_BAT
        self.assertGreater(install.index("windows-setup.bat"), install.index("AutoAdminLogon"))

    def test_rdp_answers(self):
        import socket, threading
        nla, tls = "030000130ed000001234000300080005000000", "030000130ed000001234000200080001000000"
        for reply, expected in ((nla, "nla"), (tls, "open"), ("", None), ("485454502f312e31", None)):
            with socket.create_server(("127.0.0.1", 0)) as server:
                def answer():
                    c, _ = server.accept()
                    with c:
                        c.recv(64)
                        c.sendall(bytes.fromhex(reply))
                t = threading.Thread(target=answer)
                t.start()
                self.assertEqual(lsw.rdp_security({"host": "127.0.0.1", "port": server.getsockname()[1]}), expected)
                t.join()

    def test_deletes_only_what_lsw_installed(self):
        from unittest import mock
        with mock.patch.object(lsw, "load", lambda: {"default": "w", "machines": {"w": {"kind": "docker", "container": "WinApps"}}}), \
                mock.patch.object(lsw.subprocess, "run", side_effect=AssertionError("ran something")):
            with self.assertRaises(lsw.Failure):
                lsw.delete_windows("w")

    def test_every_switch_can_be_set(self):
        from unittest import mock
        for switch in lsw.SWITCHES:
            with mock.patch.object(lsw, "load", lambda: {"default": "w", "machines": {"w": {"kind": "docker"}}}), \
                    mock.patch.object(lsw, "set_switches", return_value={"kind": "docker"}) as put, mock.patch.object(lsw, "changed_note"), \
                    mock.patch("builtins.print"):
                self.assertEqual(lsw.main(["set", "w", "--" + switch.replace("_", "-"), "off"]), 0)
            put.assert_called_once_with("w", {switch: False})

    def test_vm_cannot_reach_localhost(self):
        from unittest import mock
        m = {"domain": "lsw-x", "port": 3390, "resources": {"memory": 4, "cpus": 2, "disk": 64}}
        self.assertNotIn("<interface", lsw.vm_xml(m, Path("/a"), Path("/b")))
        import tempfile
        with tempfile.TemporaryDirectory() as tmp, mock.patch.dict(lsw.os.environ, {"XDG_RUNTIME_DIR": tmp}), \
                mock.patch.object(lsw, "run_or_fail") as ran:
            (Path(tmp) / "lsw").mkdir()
            (Path(tmp) / "lsw" / "lsw-x.pid").write_text("12")
            self.assertEqual(lsw.start_vm_network(m), 12)
        self.assertIn("--no-map-gw", ran.call_args.args[0])

    def test_locale(self):
        self.assertEqual(lsw.windows_locale("de_DE.UTF-8"), ("de", "de-DE"))
        self.assertEqual(lsw.windows_locale("en_GB.UTF-8"), ("en-GB", "en-GB"))
        self.assertEqual(lsw.windows_locale("C.UTF-8"), ("en", ""))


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


class AppWindow(unittest.TestCase):
    """The app's switch pages (lsw-ui's machine page), read as text."""

    def setUp(self):
        qml = (Path(lsw.__file__).parent.parent / "ui" / "qml" / "DashboardPage.qml").read_text()
        pages = qml[qml.index("readonly property var pages"):qml.index("readonly property var overruled")]
        self.keys = re.findall(r'\["([a-z_]+)", qsTr\(', pages)
        self.overruled = set(re.findall(r'"([a-z_]+)"', re.search(r"property var overruled: \[(.*?)\]", qml).group(1)))

    def test_every_switch_is_on_one_page(self):
        self.assertEqual(sorted(self.keys), sorted(set(lsw.SWITCHES) - {"share_home"}))  # Home is in the list of folders.

    def test_isolate_overrules_all_but_these(self):
        self.assertEqual(set(lsw.SWITCHES) - self.overruled,
                         {"sound", "start_at_login", "pause_idle", "bridge", "isolated", "share_home", "tray_icons"})

    def test_a_program_says_where_it_can_open(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / "setup.exe"
            exe.write_bytes(b"MZ")
            (Path(d) / "data.cab").write_bytes(b"")
            self.assertTrue(lsw.comes_as_several(exe))
            (Path(d) / "data.cab").unlink()
            self.assertFalse(lsw.comes_as_several(exe))


class Certificates(unittest.TestCase):
    def test_deleting_forgets_only_that_machines(self):
        import tempfile
        from unittest import mock
        machines = {"default": "a", "machines": {"a": {"kind": "podman", "container": "a", "created": True, "host": "127.0.0.1", "port": 3391},
                                                 "b": {"kind": "docker", "container": "b", "host": "127.0.0.1", "port": 3389}}}
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG_HOME", Path(d)), mock.patch.object(lsw, "STATE", Path(d)), \
                mock.patch.object(lsw, "load", return_value=machines), mock.patch.object(lsw, "connected", return_value=False), \
                mock.patch.object(lsw, "runtime_state", return_value=("stopped", "")), mock.patch.object(lsw, "run_or_fail"), \
                mock.patch.object(lsw.subprocess, "run", return_value=mock.Mock(returncode=0)), mock.patch.object(lsw, "remove_machine"):
            kept = Path(d) / "freerdp" / "server"
            kept.mkdir(parents=True)
            for name in ("127.0.0.1_3391.pem", "127.0.0.1_3389.pem"):
                (kept / name).touch()
            lsw.delete_windows("a")
            self.assertEqual([f.name for f in kept.iterdir()], ["127.0.0.1_3389.pem"])
            with self.assertRaises(lsw.Failure):  # Not made by lsw: nothing of it is touched.
                lsw.delete_windows("b")
            self.assertEqual([f.name for f in kept.iterdir()], ["127.0.0.1_3389.pem"])


class Limits(unittest.TestCase):
    POD = {"kind": "podman", "container": "c", "created": True, "resources": {"memory": 6, "cpus": 4, "disk": 64}}

    def apply(self, now, fail=None, there=(), mtu=lsw.PACKETS):
        """Runs apply_limits with the container as it is now; returns what was done to it."""
        from unittest import mock
        done, there = [], set(there) | {"c"}

        def run(cmd, what, env=None):
            done.append(cmd[1])
            if cmd[1] == fail:
                raise lsw.Failure("no")
            if cmd[1] == "rename":
                there.discard(cmd[2])
                there.add(cmd[3])
            elif cmd[1] == "rm":
                there.discard(cmd[-1])
        with mock.patch.object(lsw, "limits", return_value=now), mock.patch.object(lsw, "run_or_fail", side_effect=run), \
                mock.patch.object(lsw, "container_env", return_value={"MTU": mtu} if mtu else {}), \
                mock.patch.object(lsw, "container_there", side_effect=lambda kind, name: name in there), \
                mock.patch.object(lsw, "create_container", side_effect=lambda m: there.add("c")):
            try:
                return lsw.apply_limits(dict(self.POD)), done, there
            except lsw.Failure:
                return "failed", done, there

    def test_unchanged_is_left_alone(self):
        self.assertEqual(self.apply({"memory": 6, "cpus": 4}), (False, [], {"c"}))
        self.assertEqual(self.apply({}), (False, [], {"c"}))  # Can't be told: nothing is touched.

    def test_changed_is_made_again(self):
        self.assertEqual(self.apply({"memory": 4, "cpus": 4}), (True, ["rename", "start", "rm"], {"c"}))

    def test_small_packets_are_changed_too(self):
        self.assertEqual(self.apply({"memory": 6, "cpus": 4}, mtu="")[:2], (True, ["rename", "start", "rm"]))

    def test_one_that_does_not_start_comes_back(self):
        self.assertEqual(self.apply({"memory": 4, "cpus": 4}, fail="start"), ("failed", ["rename", "start", "rm", "rename"], {"c"}))

    def test_cut_short_earlier(self):
        self.assertEqual(self.apply({"memory": 6, "cpus": 4}, there={"c-setup"}), (False, ["rm", "rename"], {"c"}))

    def test_others_machines_are_never_touched(self):
        from unittest import mock
        with mock.patch.object(lsw, "limits") as look, mock.patch.object(lsw, "recover_container") as recover:
            self.assertFalse(lsw.apply_limits({"kind": "docker", "container": "WinApps"}))
            look.assert_not_called()
            recover.assert_not_called()

    def test_vm_definition(self):
        text = ("<memory unit='KiB'>4194304</memory>\n<currentMemory unit='KiB'>4194304</currentMemory>\n<vcpu placement='static'>4</vcpu>"
                "<topology sockets='1' dies='1' cores='4' threads='1'/>")
        self.assertEqual(lsw.vm_with_limits(text, 8, 6), text.replace("4194304", "8388608").replace(">4<", ">6<").replace("cores='4'", "cores='6'"))

    def test_set(self):
        from unittest import mock
        data = {"default": "pc", "machines": {"pc": {**self.POD, "resources": dict(self.POD["resources"])}, "other": {"kind": "docker", "container": "x"}}}
        with mock.patch.object(lsw, "load", return_value=data), mock.patch.object(lsw, "save") as save:
            self.assertEqual(lsw.set_limits("pc", 5, 1)["resources"], {"memory": 5, "cpus": 1, "disk": 64})
            save.assert_called_once()
            for name, memory, cpus in (("other", 5, 1), ("pc", 3, 1), ("pc", 5, 0), ("pc", 100000, 1)):
                with self.assertRaises(lsw.Failure):
                    lsw.set_limits(name, memory, cpus)


class Details(unittest.TestCase):
    def read(self, text):
        import tempfile
        from unittest import mock
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "STATE", Path(d)):
            if text is not None:
                lsw.details_file("pc").write_text(text)
            return lsw.details("pc")

    def test_only_well_formed_values(self):
        nothing = {"facts": {}, "usage": {"programs": []}}
        for text in (None, "", "[]", "{", '{"facts": 3, "usage": {"cpu": 5}}'):
            self.assertEqual(self.read(text), nothing)
        said = self.read('{"facts": {"edition": 7, "build": "26200", "activated": false, "time": 5, "evil": 1},'
                         ' "usage": {"cpu": true, "memory": 100, "time": 6, "programs": [["a.exe", 3], ["b", "x"], 4]}}')
        self.assertEqual(said, {"facts": {"build": "26200", "activated": False, "time": 5}, "usage": {"memory": 100, "time": 6, "programs": [("a.exe", 3)]}})

    def test_name(self):
        self.assertEqual(lsw.windows_name({"edition": "Professional", "build": "26200"}), "Windows 11 Pro")
        self.assertEqual(lsw.windows_name({"edition": "Core", "build": "19045"}), "Windows 10 Home")
        self.assertEqual(lsw.windows_name({}), "")

    def test_attention(self):
        well = {"facts": {"activated": True, "restart": False}, "usage": {"disk": 50, "diskTotal": 100}}
        self.assertEqual(lsw.attention({"kind": "podman"}, well), [])
        ill = {"facts": {"activated": False, "restart": True}, "usage": {"disk": 95, "diskTotal": 100}}
        self.assertEqual([k for k, _, _ in lsw.attention({"kind": "podman", "bridge": False}, ill)], ["disk", "activate", "restart", "bridge"])
        unknown = {"facts": {"activated": None}, "usage": {}}
        self.assertEqual(lsw.attention({"kind": "podman"}, unknown), [])  # Not known isn't "not activated".


class InstallScreens(unittest.TestCase):
    def test_steps(self):
        steps = ["Starting", "Downloading Windows", "Checking the download", "Making the virtual machine", "Preparing the installation",
                 "Installing Windows", "Finishing"]
        self.assertEqual([lsw.install_step(s) for s in steps], [0, 0, 0, 1, 1, 2, 3])

    def test_memory_free(self):
        self.assertGreater(lsw.memory_free(), 0.1)

    def test_cancel_stops_the_worker_then_deletes(self):
        import subprocess, sys, tempfile
        from unittest import mock
        machines = {"default": "pc", "machines": {"pc": {"kind": "podman", "installing": True, "created": True}}}
        # Stands in for the worker: holds the lock, with its process id in it.
        code = ("import fcntl,os,sys,time; f=open(sys.argv[1],'a'); fcntl.flock(f,fcntl.LOCK_EX); f.truncate(0); f.write(str(os.getpid())); f.flush(); "
                "print('up',flush=True); time.sleep(60)")
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "STATE", Path(d)), mock.patch.object(lsw, "load", return_value=machines), \
                mock.patch.object(lsw, "delete_windows") as delete, mock.patch.object(lsw, "forget_iso"):
            with subprocess.Popen([sys.executable, "-c", code, str(Path(d) / "install-pc.lock"), "finish-install", "pc"], stdout=subprocess.PIPE) as worker:
                worker.stdout.readline()
                lsw.cancel_install("pc")
                self.assertEqual(worker.wait(5), -15)
            delete.assert_called_once_with("pc")

    def test_cancel_leaves_a_finished_one(self):
        from unittest import mock
        with mock.patch.object(lsw, "load", return_value={"default": "pc", "machines": {"pc": {"kind": "podman"}}}), \
                mock.patch.object(lsw, "delete_windows") as delete, self.assertRaises(lsw.Failure):
            lsw.cancel_install("pc")
        delete.assert_not_called()


class VmNetwork(unittest.TestCase):
    def test_dns_of_this_computer(self):
        from unittest import mock
        for text, want in (("nameserver 127.0.0.53\n", ["--dns-host", "127.0.0.53"]), ("# x\nnameserver 192.168.2.1\nnameserver 127.0.0.1\n", []),
                           ("nameserver ::1\n", []), ("", [])):
            with mock.patch.object(lsw.Path, "read_text", return_value=text):
                self.assertEqual(lsw.own_dns(), want)

    def test_started_again_only_when_gone(self):
        import tempfile
        from unittest import mock
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "network_socket", return_value=Path(d) / "x.net"), \
                mock.patch.object(lsw, "start_vm_network") as start:
            lsw.keep_vm_network({})  # No process noted at all.
            self.assertEqual(start.call_count, 1)
            (Path(d) / "x.pid").write_text(str(os.getpid()))  # Alive, but not passt: the number was used again.
            lsw.keep_vm_network({})
            self.assertEqual(start.call_count, 2)
            with mock.patch.object(lsw.Path, "read_text", side_effect=["123", "passt.avx2\n"]):
                lsw.keep_vm_network({})
            self.assertEqual(start.call_count, 2)


class Image(unittest.TestCase):
    M = {"user": "me", "port": 3390, "version": "11", "resources": {"memory": 4, "cpus": 2, "disk": 64}, "image": "localhost/lsw-windows:x"}

    def setUp(self):
        import tempfile
        from unittest import mock
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.exe = Path(self.dir.name) / "bridge.exe"
        self.exe.write_bytes(b"one")
        patch = mock.patch.object(lsw, "bridge_exe", return_value=self.exe)
        patch.start()
        self.addCleanup(patch.stop)

    def image(self, there):
        from unittest import mock
        with mock.patch.object(lsw, "image_there", side_effect=there), mock.patch.object(lsw, "run_or_fail") as run:
            return lsw.windows_image("podman"), run.call_count

    def test_built_once_and_again_when_its_files_change(self):
        first, built = self.image([False, True])
        self.assertEqual(built, 1)
        self.assertEqual(self.image([True]), (first, 0))
        self.exe.write_bytes(b"two")
        self.assertNotEqual(self.image([True])[0], first)

    def test_base_is_fixed_by_digest(self):
        text = (Path(lsw.__file__).resolve().parent.parent / "container" / "Containerfile").read_text()
        self.assertRegex(text, r"(?m)^ARG BASE=ghcr\.io/dockur/windows@sha256:[0-9a-f]{64}$")

    def test_compose_is_the_same_container(self):
        text, cmd = lsw.compose_file("windows", self.M), lsw.container_command("podman", "lsw-windows", self.M, False)
        for i, word in enumerate(cmd):
            if word == "-e" and "=" in cmd[i + 1]:
                key, _, value = cmd[i + 1].partition("=")
                self.assertIn(f'      {key}: "{value}"\n', text)
            elif word in ("--device", "--cap-add", "-p"):
                self.assertIn(f'      - "{cmd[i + 1]}"\n', text)
        self.assertIn('PASSWORD: "${WINDOWS_PASSWORD?', text)  # Asked for, never written; unset, nothing starts.

    def test_compose_never_over_files(self):
        from unittest import mock
        (Path(self.dir.name) / "mine").touch()
        with self.assertRaises(lsw.Failure):
            args = mock.Mock(folder=self.dir.name, user="me")
            args.name = "windows"
            lsw.cmd_compose(args)


class OpenWith(unittest.TestCase):
    def setUp(self):
        import tempfile
        from unittest import mock
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.home = Path(self.dir.name) / "home"
        for d in ("Work", ".secret", "Shared/ro"):
            (self.home / d).mkdir(parents=True)
        for patch in (mock.patch.dict(os.environ, {"XDG_RUNTIME_DIR": self.dir.name + "/run"}), mock.patch.object(lsw.Path, "home", return_value=self.home),
                      mock.patch.object(lsw, "notify")):
            patch.start()
            self.addCleanup(patch.stop)

    def file(self, name):
        path = self.home / name
        path.write_text("old")
        return str(path)

    def test_saving_the_way_word_does_reaches_the_original(self):
        path = self.file("Work/letter.docx")
        seen = lsw.windows_file(path, "pc", {"kind": "podman"})
        self.assertRegex(seen, r"^\\\\tsclient\\lsw-drop\\open-[0-9a-f]{12}\\letter\.docx$")
        here = lsw.drop_dir("pc") / seen.split("\\")[-2]
        (here / "~new.tmp").write_text("new")
        os.replace(here / "~new.tmp", here / "letter.docx")
        self.assertEqual(Path(path).read_text(), "new")
        self.assertEqual(lsw.windows_file(path, "pc", {"kind": "podman"}), seen)  # Again: the same place.

    def test_shared_folders_come_first(self):
        path = self.file("Shared/a.txt")
        m = {"kind": "podman", "folders": [{"name": "Shared", "path": str(self.home / "Shared")}]}
        self.assertEqual(lsw.windows_file(path, "pc", m), r"\\tsclient\Shared\a.txt")
        self.assertFalse(lsw.drop_dir("pc").exists())

    def test_what_is_never_lent(self):
        plain = {"kind": "podman"}
        ro = {"kind": "podman", "folders": [{"name": "ro", "path": str(self.home / "Shared" / "ro"), "read_only": True}]}
        for name, m in (("a.txt", plain), (".secret/key", plain), ("Shared/b.txt", ro), ("Work/c.txt", {"kind": "podman", "isolated": True}),
                        ("Work/c.txt", {"kind": "podman", "bridge": False})):
            with self.assertRaises(lsw.Failure, msg=name):
                lsw.windows_file(self.file(name), "pc", m)
        self.assertFalse(lsw.drop_dir("pc").exists())
        with self.assertRaises(lsw.Failure):
            lsw.lend_folder("pc", plain, "/etc/hostname")

    def test_links_that_lead_to_more(self):
        (self.home / ".secret" / "key").write_text("x")
        (self.home / "Other").mkdir()
        (self.home / "Other" / "o.txt").write_text("x")
        (self.home / "Shared" / "ro" / "r.txt").write_text("x")
        ro = {"kind": "podman", "folders": [{"name": "ro", "path": str(self.home / "Shared" / "ro"), "read_only": True}]}
        path, link = self.file("Work/a.txt"), self.home / "Work" / "link"
        for to, m, lent in ((".secret/key", {"kind": "podman"}, False), ("Other", {"kind": "podman"}, False), ("Shared/ro/r.txt", ro, False),
                            ("Other/o.txt", ro, False), ("Work", ro, True), ("../Work/a.txt", ro, False), ("./a.txt", ro, True)):
            link.unlink(missing_ok=True)
            link.symlink_to(to if to.startswith(".") and to != ".secret/key" else self.home / to)
            if lent:
                lsw.windows_file(path, "pc", m)
            else:
                with self.assertRaises(lsw.Failure, msg=to):
                    lsw.windows_file(path, "pc", m)

    def test_a_folder_that_cannot_be_checked(self):
        path, shut = self.file("Work/a.txt"), self.home / "Work" / "shut"
        shut.mkdir()
        for mode in (0o000, 0o400):  # Not readable; readable, but what is in it can't be looked at.
            shut.chmod(mode)
            try:
                with self.assertRaises(lsw.Failure):
                    lsw.windows_file(path, "pc", {"kind": "podman"})
            finally:
                shut.chmod(0o700)

    def test_no_code_from_the_current_folder(self):
        here, marker = os.getcwd(), Path(self.dir.name) / "ran"
        (self.home / "json.py").write_text(f"open({str(marker)!r}, 'w')")
        os.chdir(self.home)
        try:
            lsw.mime_defaults(["text/plain"])
        finally:
            os.chdir(here)
        self.assertFalse(marker.exists())

    def test_said_once_per_folder(self):
        for name in ("Work/a.txt", "Work/b.txt"):
            lsw.windows_file(self.file(name), "pc", {"kind": "podman"})
        lsw.notify.assert_called_once()

    def test_names_windows_reads_as_folders(self):
        for name in ("Work/..\\..\\x.txt", "Work/a\nb.txt"):
            with self.assertRaises(lsw.Failure):
                lsw.windows_file(self.file(name), "pc", {"kind": "podman"})

    def test_arguments_that_are_no_files_stay(self):
        self.assertEqual(lsw.windows_file("/nowhere/x", "pc", {"kind": "podman"}), "/nowhere/x")
        self.assertEqual(lsw.windows_file("--flag", "pc", {"kind": "podman"}), "--flag")

    def test_types(self):
        by_type = {"text/plain": ["txt", "asc"], "application/x-msdownload": ["exe"], "text/csv": ["csv"]}
        self.assertEqual(lsw.types_of_extensions("csv;txt;exe;../x;", by_type), ["text/csv", "text/plain"])
        self.assertEqual(lsw.types_of_extensions("", by_type), [])

    def test_learned_from_windows(self):
        from unittest import mock
        m = {"apps": [{"id": "w", "name": "W", "program": "C:\\w.exe", "mime": ["a/b"], "source": "winapps"}, {"id": "s", "name": "S", "program": "C:\\s.exe", "mime": [], "source": "start"}]}
        with mock.patch.object(lsw, "ICONS", self.home / "icons"), mock.patch.object(lsw, "extensions_by_type", return_value={"text/plain": ["txt"]}):
            lsw.sync_apps("pc", m, [{"name": n, "program": f"C:\\{n}.exe", "exts": "txt"} for n in "wsn"])
        self.assertEqual({a["id"]: a["mime"] for a in m["apps"]}, {"w": ["a/b"], "s": ["text/plain"], "n": ["text/plain"]})


class SeveralMachines(unittest.TestCase):
    def names(self, owned, note=None):
        import tempfile
        from unittest import mock
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "STATE", Path(d)), mock.patch.object(lsw, "bus_has", side_effect=lambda n: n in owned):
            if note:
                (Path(d) / "client-machine").write_text(note + "\n")
            return {n: (lsw.bus_name(n), lsw.connected(n)) for n in ("pc", "work-2")}

    def test_each_has_its_own(self):
        base = lsw.BUS_NAME
        self.assertEqual(self.names({f"{base}.m-pc"}), {"pc": (f"{base}.m-pc", True), "work-2": (f"{base}.m-work-2", False)})

    def test_a_client_from_before_the_update(self):
        base = lsw.BUS_NAME
        self.assertEqual(self.names({base}, "pc"), {"pc": (base, True), "work-2": (f"{base}.m-work-2", False)})
        self.assertEqual(self.names(set(), "pc")["pc"], (f"{base}.m-pc", False))  # Closed since.

    def test_disconnect_one_or_all(self):
        from unittest import mock
        with mock.patch.object(lsw, "load", return_value={"default": "a", "machines": {"a": {}, "b": {}, "c": {}}}), \
                mock.patch.object(lsw, "connected", side_effect=lambda n: n != "c"), mock.patch.object(lsw, "gdbus") as bus:
            lsw.cmd_disconnect(mock.Mock(machine="b"))
            self.assertEqual(bus.call_args_list, [mock.call("b", "Disconnect")])
            lsw.cmd_disconnect(mock.Mock(machine=None))
            self.assertEqual([c.args[0] for c in bus.call_args_list[1:]], ["a", "b"])

    def test_memory_is_mentioned_only_when_short(self):
        from unittest import mock
        data = {"default": "a", "machines": {"a": {"kind": "podman"}, "b": {"kind": "docker"}, "pc": {"kind": "remote"}}}
        with mock.patch.object(lsw, "load", return_value=data), mock.patch.object(lsw, "runtime_state", return_value=("running", "")), mock.patch.object(lsw, "notify") as said:
            for free, times in ((20.0, 0), (4.5, 1)):
                with mock.patch.object(lsw, "memory_free", return_value=free):
                    lsw.warn_memory("a", {"kind": "podman", "resources": {"memory": 4}})
                self.assertEqual(said.call_count, times)
            self.assertIn("Shut down b if", said.call_args.args[1])


class FastLane(unittest.TestCase):
    def test_docker_listens_on_its_bridge_only(self):
        from unittest import mock
        with mock.patch.object(lsw.subprocess, "run", return_value=mock.Mock(stdout="192.0.2.9 127.0.0.1 ")):  # The first isn't ours to listen on.
            s, address = lsw.open_lane({"kind": "docker", "container": "c"})
        with s:
            self.assertEqual((address, s.getsockname()[0]), ("127.0.0.1", "127.0.0.1"))

    def test_none_for_others(self):
        from unittest import mock
        with mock.patch.object(lsw.subprocess, "run") as run:
            for kind in ("libvirt", "remote"):
                self.assertIsNone(lsw.open_lane({"kind": kind, "container": "c"}))
            run.assert_not_called()

    def test_a_stopped_container_has_none(self):
        from unittest import mock
        with mock.patch.object(lsw.subprocess, "run", return_value=mock.Mock(stdout="0\n")):
            self.assertIsNone(lsw.open_lane({"kind": "podman", "container": "c"}))


class FirstApp(unittest.TestCase):
    """What the first app of a connection hands to the client."""

    def given(self, args, title="App"):
        import tempfile
        from unittest import mock
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "connected", return_value=False), mock.patch.object(lsw, "make_ready"), \
                mock.patch.object(lsw, "lookup_password", return_value="x"), mock.patch.object(lsw, "desktop_open", return_value=False), \
                mock.patch.object(lsw, "bridge_setup", return_value=None), mock.patch.object(lsw, "client_binary", return_value="client"), \
                mock.patch.object(lsw, "STATE", Path(d)), mock.patch.object(lsw.subprocess, "Popen") as popen:
            popen.return_value.wait.return_value = 0
            lsw.run("pc", {"kind": "remote", "host": "h", "port": 1, "user": "u"}, r"C:\\a.exe", args, title)
            return popen.return_value.stdin.write.call_args.args[0].decode().splitlines()

    def test_commas(self):
        lines = self.given(["a, b.txt"], "Word, the app")
        self.assertIn(r"/app:program:C:\\a.exe,name:Word  the app", lines)
        self.assertIn('/lsw-cmd:"a, b.txt"', lines)

    def test_a_line_break_adds_no_option(self):
        with self.assertRaises(lsw.Failure):
            self.given(["a\n/drive:all,/"])


class DesktopLane(unittest.TestCase):
    """The whole desktop has the fast lane, but not when Windows is isolated."""

    def opened(self, **settings):
        import tempfile
        from unittest import mock
        with tempfile.TemporaryDirectory() as d, socket.socket() as s, mock.patch.object(lsw, "connected", return_value=False), mock.patch.object(lsw, "make_ready"), \
                mock.patch.object(lsw, "lookup_password", return_value="x"), mock.patch.object(lsw, "desktop_open", return_value=False), \
                mock.patch.object(lsw, "drop_setup", return_value=(["--drop-dir", d], "/drive:lsw-drop")), mock.patch.object(lsw, "client_binary", return_value="client"), \
                mock.patch.object(lsw, "open_lane", return_value=(s, "gateway")), mock.patch.object(lsw, "STATE", Path(d)), mock.patch.object(lsw.subprocess, "Popen") as popen:
            popen.return_value.wait.return_value = 0
            popen.return_value.pid = 1
            fd = s.fileno()
            lsw.open_desktop("pc", {"kind": "podman", "host": "h", "port": 1, "user": "u", **settings})
            return fd, popen.call_args

    def test_given(self):
        fd, call = self.opened()
        command = call.args[0]
        self.assertEqual(command[command.index("--lane") + 1:][:2], [str(fd), "gateway"])
        self.assertEqual(call.kwargs["pass_fds"], [fd])

    def test_isolated(self):
        _, call = self.opened(isolated=True)
        self.assertNotIn("--lane", call.args[0])


class DownloadProgress(unittest.TestCase):
    def test_from_the_containers_message(self):
        self.assertEqual(lsw.message_percent("<p>Downloading Windows 11 (12.7%)...</p>"), 12)
        self.assertEqual(lsw.message_percent("Downloading Windows 11 100%"), 100)
        for text in ("", "Downloading Windows 11...", "Creating a 64 GB disk 50%"):
            self.assertEqual(lsw.message_percent(text), 0)

    def test_only_asked_while_downloading(self):
        import tempfile
        from unittest import mock
        arrow, asked = "\u276f ", []

        def run(cmd, **kw):
            asked.append(cmd[1])
            return mock.Mock(stdout=log if cmd[1] == "logs" else "Downloading Windows 11 (41.2%)")
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "STATE", Path(d)), mock.patch.object(lsw, "worker_running", return_value=True), \
                mock.patch.object(lsw.subprocess, "run", side_effect=run), \
                mock.patch.object(lsw, "load", return_value={"default": "pc", "machines": {"pc": {"kind": "podman", "container": "c", "installing": True}}}):
            log = f"{arrow}Downloading Windows 11...\n"
            self.assertEqual(lsw.install_progress("pc"), (False, "Downloading Windows", 41))
            log += f"100%\n{arrow}Adding drivers to image...\n"
            self.assertEqual(lsw.install_progress("pc"), (False, "Preparing the installation", None))
        self.assertEqual(asked, ["logs", "exec", "logs"])


class Interrupted(unittest.TestCase):
    def test_started_means_running(self):
        import tempfile
        from unittest import mock
        # A worker that takes its time to begin, started the way the real one is.
        code = ("import fcntl,sys,time; time.sleep(0.5); f=open(sys.argv[1],'a'); fcntl.flock(f,fcntl.LOCK_EX); time.sleep(2)")
        started, real = [], lsw.subprocess.Popen
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "STATE", Path(d)), mock.patch.object(lsw.subprocess, "Popen", side_effect=lambda *a, **k: started.append(
                real([lsw.sys.executable, "-c", code, str(Path(d) / "install-pc.lock")]))):
            lsw.start_worker("pc")
            self.assertTrue(lsw.worker_running("pc"))
            started[0].terminate()
            started[0].wait()
            self.assertFalse(lsw.worker_running("pc"))

    def test_looking_starts_nothing(self):
        import tempfile
        from unittest import mock
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "STATE", Path(d)), mock.patch.object(lsw, "start_worker") as start, \
                mock.patch.object(lsw, "load", return_value={"default": "pc", "machines": {"pc": {"kind": "libvirt", "installing": True}}}):
            with self.assertRaises(lsw.Failure):
                lsw.install_progress("pc", go_on=False)
            start.assert_not_called()
            lsw.install_progress("pc")
            start.assert_called_once()


class RecentAndPinned(unittest.TestCase):
    def setUp(self):
        import tempfile
        from unittest import mock
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        patch = mock.patch.object(lsw, "CONFIG", Path(self.dir.name) / "machines.json")
        patch.start()
        self.addCleanup(patch.stop)
        lsw.save({"default": "pc", "machines": {"pc": {"kind": "podman", "apps": [
            {"id": f"a{i}", "name": f"App {i}", "program": f"C:\\a{i}.exe"} for i in range(10)]}}})

    def test_recent_newest_first(self):
        from unittest import mock
        for i in range(10):
            with mock.patch.object(lsw.time, "time", return_value=1000 + i):
                lsw.note_opened("pc", f"a{i}")
        self.assertEqual([app["id"] for _, app in lsw.recent_apps(lsw.load())], [f"a{i}" for i in range(9, 1, -1)])
        lsw.note_opened("pc", "gone")
        lsw.note_opened("nowhere", "a1")

    def test_never_opened_is_not_recent(self):
        self.assertEqual(lsw.recent_apps(lsw.load()), [])

    def test_apps_shown_leave_out_helpers_scans_and_twins(self):
        named = [{"id": i, "name": n} for i, n in [("calc", "Calculator"), ("calc2", "calculator"),
                                                   ("sdx", "Microsoft Office SDX Helper"), ("skype", "DocumentChat COM SkypeServer"), ("lm", "LicenseManagerShellExt"),
                                                   ("paint", "Paint")]]
        scans = [{"id": "calculatorapp", "name": "Calculator [UWP]"}, {"id": "aimgr", "name": "aimgr [UWP]"}]
        self.assertEqual([a["id"] for a in lsw.shown_apps({"apps": named + scans})], ["calc", "paint"])
        # Only scans (WinApps found nothing else): they are all it has, named plainly.
        self.assertEqual([a["name"] for a in lsw.shown_apps({"apps": scans})], ["Calculator", "aimgr"])

    def test_pin(self):
        self.assertTrue(lsw.find_app(lsw.set_pinned("pc", "a1", True), "a1")["pinned"])
        self.assertNotIn("pinned", lsw.find_app(lsw.set_pinned("pc", "a1", False), "a1"))

    def test_label(self):
        self.assertEqual(lsw.label("pc", lsw.load()["machines"]["pc"]), "pc")
        self.assertEqual(lsw.label("pc", lsw.set_label("pc", "  My   Windows ")), "My Windows")
        self.assertEqual(lsw.label("pc", lsw.set_label("pc", " ")), "pc")

    def test_opening_notes_the_app(self):
        from unittest import mock
        app = lsw.load()["machines"]["pc"]["apps"][3]
        with mock.patch.object(lsw, "desktop_open", return_value=True), self.assertRaises(lsw.Failure):
            lsw.run("pc", {}, None, [], app=app)
        self.assertEqual([a["id"] for _, a in lsw.recent_apps(lsw.load())], ["a3"])


class Disks(unittest.TestCase):
    def test_switch(self):
        self.assertTrue(lsw.setting({"kind": "podman"}, "disks"))
        self.assertFalse(lsw.setting({"kind": "remote"}, "disks"))

    def test_windows_asks_where_linux_shows_it(self):
        text = lsw.install_bat().decode()
        for value in ("EnableLUA /t REG_DWORD /d 1", "ConsentPromptBehaviorAdmin /t REG_DWORD /d 5", "PromptOnSecureDesktop /t REG_DWORD /d 0"):
            self.assertIn(value, text)
        # The links' part needs the helper's program, and must come while this still runs as administrator.
        self.assertLess(text.index("--install"), text.index("--links-ready"))
        self.assertLess(text.index("--links-ready"), text.index("windows-setup.bat"))

    def test_firewall_comes_before_the_looser_policy(self):
        lines = lsw.install_bat().decode().split("\r\n")
        at = [next(i for i, l in enumerate(lines) if what in l) for what in
              ("allprofiles state on", "no remote administration", "LocalAccountTokenFilterPolicy", ":nodisks")]
        self.assertEqual(at, sorted(at))
        for i in at[:2]:
            self.assertEqual(lines[i + 1], "if errorlevel 1 goto nodisks")

    def test_links_for_every_file_manager(self):
        import tempfile
        from unittest import mock
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw.Path, "home", return_value=Path(d) / "home"), \
                mock.patch.dict(lsw.os.environ, {"XDG_RUNTIME_DIR": d}):
            there = Path(d) / "gvfs" / "smb-share:port=1,server=pc.localhost,share=c$"
            other = Path(d) / "gvfs" / "smb-share:port=2,server=pc2.localhost,share=c$"
            for p in (there, other):
                p.mkdir(parents=True)
                (p / "file").write_text("x")
            lsw.link_disk("pc", {"label": "My/PC"}, "C", str(there))
            lsw.link_disk("pc", {"label": "My/PC"}, "D", None)  # Without gvfs-fuse.
            lsw.link_disk("pc2", {}, "C", str(other))
            mine = Path(d) / "windows-disks" / "My-PC"
            # Never in the home folder: a Windows may be shown all of that. Release 48's go.
            self.assertFalse((Path(d) / "home").exists())
            before = Path(d) / "home" / "Windows Disks" / "My-PC" / "C"
            before.parent.mkdir(parents=True)
            before.symlink_to(there)
            self.assertEqual([x.name for x in mine.iterdir()], ["C"])
            self.assertEqual((mine / "C" / "file").read_text(), "x")
            (mine / "note").write_text("the user's")
            lsw.unlink_disks("pc")
            self.assertEqual([x.name for x in mine.iterdir()], ["note"])
            self.assertEqual(list((Path(d) / "home").iterdir()), [])
            self.assertTrue((mine.parent / "pc2" / "C" / "file").exists())
            lsw.unlink_disks("pc2")
            self.assertFalse((mine.parent / "pc2").exists())
            self.assertTrue((there / "file").exists() and (other / "file").exists())

    def test_not_mounted_when_isolated_or_off(self):
        from unittest import mock
        for m in ({"kind": "podman", "isolated": True}, {"kind": "podman", "disks": False}):
            with mock.patch.object(lsw, "load"), mock.patch.object(lsw, "machine", return_value=("pc", m)), \
                    mock.patch.object(lsw, "unmount_disks") as touched, mock.patch.object(lsw, "lookup_password") as password, \
                    mock.patch.dict("sys.modules", {"gi": mock.MagicMock(), "gi.repository": mock.MagicMock()}):
                lsw.cmd_mount_disks(mock.Mock(machine="pc", port=1, letters="C"))
                touched.assert_not_called()
                password.assert_not_called()


class StoreApps(unittest.TestCase):
    CALC = "shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"

    def test_listed_by_id(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            lsw.ICONS = Path(d)
            m = {"apps": [{"id": "notepad", "name": "Notepad", "program": "notepad.exe", "source": "winapps"}]}
            exe = {"name": "X", "program": "C:\\x.exe"}
            added, _ = lsw.sync_apps("pc", m, [exe, {"name": "Calculator", "program": self.CALC},
                                               {"name": "Notepad", "program": "shell:AppsFolder\\Microsoft.WindowsNotepad_8wekyb3d8bbwe!App"},
                                               {"name": "Bad", "program": self.CALC + ",x"}, {"name": "Bad", "program": "shell:Startup"}])
            self.assertEqual([a["id"] for a in added], ["x", "calculator"])
            # A list without any Store app is a failed scan of them.
            self.assertEqual(lsw.sync_apps("pc", m, [exe]), ([], []))

    def test_started_through_explorer(self):
        from unittest import mock
        sent = []
        with mock.patch.object(lsw, "desktop_open", return_value=False), mock.patch.object(lsw, "connected", return_value=True), \
                mock.patch.object(lsw, "note_opened"), \
                mock.patch.object(lsw, "gdbus", side_effect=lambda machine, *a: sent.append(a) or "(true,)"):
            app = {"id": "calculator", "name": "Calculator", "program": self.CALC}
            lsw.run("pc", {}, None, [], app=app)
            self.assertIn("Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", sent[0][4])
            self.assertEqual(sent[1][1], lsw.gvariant_string("explorer.exe"))
            self.assertEqual(sent[1][2], lsw.gvariant_string(self.CALC))
            # Files go through the helper: these apps take no command line.
            with mock.patch.object(lsw, "windows_file", side_effect=lambda a, name, m: a.replace("/tmp", "\\\\tsclient\\tmp")):
                lsw.run("pc", {}, None, ["/tmp/a b"], app=app)
                self.assertEqual(sent[3][1], lsw.gvariant_string("\\\\tsclient\\lsw-setup\\lsw-bridge.exe"))
                self.assertEqual(sent[3][2], lsw.gvariant_string('--open-store Microsoft.WindowsCalculator_8wekyb3d8bbwe!App "\\\\tsclient\\tmp/a b"'))
                with self.assertRaises(lsw.Failure):
                    lsw.run("pc", {"bridge": False}, None, ["/tmp/x"], app=app)


class Doctor(unittest.TestCase):
    def run_doctor(self, desktop, machines):
        from unittest import mock
        import contextlib, io
        out, code = io.StringIO(), 0
        with mock.patch.object(lsw, "load", return_value={"machines": machines}), mock.patch.object(lsw, "check_desktop", return_value=desktop), \
                contextlib.redirect_stdout(out):
            try:
                lsw.cmd_doctor(mock.Mock(machine=None))
            except SystemExit as e:
                code = e.code
        return code, out.getvalue()

    def test_only_what_is_needed_is_a_problem(self):
        code, text = self.run_doctor([("Tray", False, "Turn it on.", False), ("Keyring", True, "unseen", True)], {})
        self.assertEqual(code, 0)
        self.assertIn("missing  Tray\n           Turn it on.", text)
        self.assertNotIn("unseen", text)
        self.assertEqual(self.run_doctor([("Keyring", False, "Install it.", True)], {})[0], 1)

    def test_machine(self):
        from unittest import mock
        pc = {"kind": "remote", "host": "h", "port": 1}
        with mock.patch.object(lsw, "lookup_password", side_effect=lsw.Failure("No password")), mock.patch.object(lsw, "port_open", return_value=False), \
                mock.patch.object(lsw, "runtime_state", return_value=("unknown", "")):
            self.assertEqual([c[1] for c in lsw.check_machine("pc", pc)], [False, False])
        with mock.patch.object(lsw, "lookup_password", return_value="x"), mock.patch.object(lsw, "local_way", return_value=""), \
                mock.patch.object(lsw, "runtime_state", return_value=("stopped", "")), mock.patch.object(lsw, "port_open") as asked:
            self.assertTrue(all(c[1] for c in lsw.check_machine("pod", {"kind": "podman"})))
            asked.assert_not_called()  # A stopped one can't answer, and that is no fault.

    def test_fast_pictures_gone(self):
        # Removed after beta 9: a machine that had it on connects as any other.
        self.assertNotIn("fast_pictures", lsw.SWITCHES)

    def test_tray_icons(self):
        self.assertTrue(lsw.setting({"kind": "remote"}, "tray_icons"))
        self.assertIn("no tray icons", lsw.lent({"kind": "podman", "tray_icons": False}))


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


class ProgramsFromLinux(unittest.TestCase):
    def setUp(self):
        import tempfile
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.home = Path(self.dir.name)
        for what, value in (("CONFIG", self.home / "machines.json"), ("APPLICATIONS", self.home / "data" / "applications")):
            patch = mock.patch.object(lsw, what, value)
            patch.start()
            self.addCleanup(patch.stop)
        patch = mock.patch.dict("os.environ", {"XDG_RUNTIME_DIR": str(self.home / "run"), "XDG_DATA_HOME": str(self.home / "data"),
                                               "XDG_CONFIG_HOME": str(self.home / "config"), "XDG_DATA_DIRS": str(self.home / "none")})
        patch.start()
        self.addCleanup(patch.stop)

    def file(self, name):
        path = self.home / "Downloads" / name
        path.parent.mkdir(exist_ok=True)
        path.write_text("MZ")
        return path

    def opened(self, path, m, **more):
        sent = []
        with mock.patch.object(lsw, "desktop_open", return_value=False), mock.patch.object(lsw, "connected", return_value=True), \
                mock.patch.object(lsw, "gdbus", side_effect=lambda machine, *a: sent.append(a) or "(true,)"):
            lsw.open_program("pc", m, path, **more)
        return sent

    def test_one_file_and_nothing_beside_it(self):
        path = self.file("Setup: new \"x\".exe")
        self.file("private.txt")
        prepare, launch = self.opened(path, {"kind": "podman"})
        self.assertIn("Setup", prepare[4])  # The program whose window is waited for.
        self.assertIn("lsw-bridge.exe", launch[1])
        self.assertIn("--open-program", launch[2])
        (link,) = lsw.drop_dir("pc").glob("program-*/*")
        self.assertEqual(link.name, "Setup_ new _x_.exe")
        self.assertEqual(link.resolve(), path.resolve())

    def test_with_its_folder(self):
        with mock.patch.object(lsw, "notify"):
            launch = self.opened(self.file("setup.msi"), {"kind": "podman"}, folder=True)[1]
        self.assertIn("--with-folder", launch[2])
        (link,) = lsw.drop_dir("pc").iterdir()
        self.assertEqual(link.resolve(), (self.home / "Downloads").resolve())

    def test_refused(self):
        for name, m in (("a.txt", {}), ("a.exe", {"isolated": True}), ("a.exe", {"bridge": False}), ("a.exe", {"installing": True})):
            with self.assertRaises(lsw.Failure):
                self.opened(self.file(name), {"kind": "podman", **m})
        with self.assertRaises(lsw.Failure):
            self.opened(self.home / "gone.exe", {"kind": "podman"})

    def test_a_line_break_in_the_name_adds_no_option(self):
        path = self.file("a\ndrive:all,\n.exe")
        title = self.opened(path, {"kind": "podman"})[0][2]
        self.assertNotRegex(title, r"\n|\\n")
        with self.assertRaises(lsw.Failure):
            lsw.client_options(["/app:program:a\n/drive:all,/"])
        self.assertEqual(lsw.client_options(["/a", "/b"]), b"/a\n/b\n")

    def test_read_only_stays_read_only(self):
        path = self.file("a.exe")
        with mock.patch.object(lsw, "read_only_view", return_value="/view"):
            lsw.lend_file(str(path), "pc", {"folders": [{"name": "d", "path": str(path.parent), "read_only": True}]})
        (link,) = lsw.drop_dir("pc").glob("program-*/*")
        self.assertEqual(os.readlink(link), "/view/a.exe")

    def entry(self, name):
        lsw.APPLICATIONS.mkdir(parents=True, exist_ok=True)
        (lsw.APPLICATIONS / name).write_text(f"[Desktop Entry]\nType=Application\nName={name}\nExec=true %f\nMimeType={';'.join(lsw.PROGRAM_TYPES)};\n")
        lsw.refresh_applications()

    def test_taking_over_from_wine_and_giving_back(self):
        self.entry("other.desktop")
        self.entry("wine.desktop")
        for t in lsw.PROGRAM_TYPES:
            subprocess.run(["gio", "mime", t, "wine.desktop"], capture_output=True)
        with self.assertRaises(lsw.Failure):
            lsw.set_opens_programs(True)  # No entry to open them with.
        lsw.keeping_defaults(lsw.PROGRAM_TYPES, lambda: self.entry(lsw.APP_ENTRY))
        self.assertFalse(lsw.opens_programs())
        lsw.set_opens_programs(True)
        self.assertTrue(lsw.opens_programs())
        lsw.set_opens_programs(True)  # Again: what was before isn't forgotten.
        lsw.set_opens_programs(False)
        self.assertEqual(set(lsw.mime_defaults(lsw.PROGRAM_TYPES).values()), {"wine.desktop"})
        lsw.set_opens_programs(True)
        (lsw.APPLICATIONS / "wine.desktop").unlink()
        lsw.refresh_applications()
        lsw.set_opens_programs(False)
        self.assertEqual(set(lsw.mime_defaults(lsw.PROGRAM_TYPES).values()), {"other.desktop"})


class Preferences(unittest.TestCase):
    def test_kept_beside_the_machines(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"):
            self.assertEqual(lsw.idle_minutes(), 10)
            lsw.save({"default": "pc", "machines": {"pc": {}}})
            lsw.set_preference("idle_minutes", 30)
            self.assertEqual(lsw.idle_minutes(), 30)
            self.assertEqual(lsw.load()["default"], "pc")

    def test_new_apps_stay_out_of_the_grid(self):
        import io, tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"), mock.patch.object(lsw, "ICONS", Path(d)), \
                mock.patch.object(lsw, "APPLICATIONS", Path(d) / "apps"), mock.patch.object(lsw, "ensure_app_folder"), mock.patch.object(lsw, "notify") as notify:
            lsw.save({"default": "pc", "machines": {"pc": {"apps_synced": True}}})
            for on, program in ((False, "a"), (True, "b")):
                lsw.set_preference("new_apps", on)
                found = [{"name": x, "program": f"C:\\{x}.exe"} for x in ("a", program)]
                with mock.patch("sys.stdin", io.StringIO(json.dumps({"apps": found}))), mock.patch("sys.stderr", io.StringIO()):
                    lsw.cmd_sync_apps(type("A", (), {"machine": "pc"}))
            self.assertEqual([p.name for p in (Path(d) / "apps").glob("*.desktop")], ["lsw-pc-b.desktop"])
            self.assertEqual(len(lsw.load()["machines"]["pc"]["apps"]), 2)
            notify.assert_called_once()

    def test_the_desktops_picture_is_found_on_gnome_and_kde(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            package = Path(d) / "Next" / "contents" / "images"
            package.mkdir(parents=True)
            (package / "small.jpg").write_bytes(b"x")
            (package / "big.jpg").write_bytes(b"xxxx")
            (Path(d) / "plasma-org.kde.plasma.desktop-appletsrc").write_text(f"[Wallpaper]\nImage=file://{Path(d) / 'Next'}\n")
            with mock.patch.dict(os.environ, {"XDG_CONFIG_HOME": d}), mock.patch.object(lsw.shutil, "which", return_value=None):
                self.assertEqual(lsw.desktop_wallpapers(), [(package / "big.jpg").as_uri()] * 2)
            light, slideshow = Path(d) / "light.png", Path(d) / "slides.xml"
            light.write_bytes(b"x")
            slideshow.write_text("<background/>")
            answers = {"picture-uri": f"'{light.as_uri()}'\n", "picture-uri-dark": f"'{slideshow.as_uri()}'\n"}
            ran = lambda cmd, **kw: mock.Mock(returncode=0, stdout=answers[cmd[-1]])
            with mock.patch.object(lsw.shutil, "which", return_value="/usr/bin/gsettings"), mock.patch.object(lsw.subprocess, "run", side_effect=ran):
                self.assertEqual(lsw.desktop_wallpapers(), [light.as_uri()] * 2)  # (a slideshow can't be shown: the light one)

    def test_changed_by_lsw_setting_and_read_by_lsw_ui_settings(self):
        import contextlib, io, tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"), \
                mock.patch.object(lsw, "opens_programs", return_value=False):
            lsw.save({"default": "a", "machines": {"a": {"kind": "docker"}, "b": {"kind": "docker"}}})
            for key, value in (("idle_minutes", "500"), ("new_apps", "off"), ("look", "dark"), ("default", "b"),
                               ("reduce_transparency", "on")):
                self.assertEqual(lsw.main(["setting", key, value]), 0)
            with mock.patch("sys.stderr", io.StringIO()):
                self.assertNotEqual(lsw.main(["setting", "look", "purple"]), 0)
                self.assertNotEqual(lsw.main(["setting", "increase_contrast", "maybe"]), 0)
            out = io.StringIO()
            with contextlib.redirect_stdout(out), mock.patch.object(lsw, "desktop_wallpapers", return_value=["file:///a.jpg", "file:///b.jpg"]):
                lsw.main(["ui", "settings"])
            got = json.loads(out.getvalue())
            self.assertEqual((got["idle_minutes"], got["new_apps"], got["look"], got["default"], got["programs"]), (240, False, "dark", "b", False))
            self.assertEqual((got["reduce_transparency"], got["increase_contrast"]), (True, False))
            self.assertNotIn("material", got)
            self.assertEqual(got["wallpapers"], ["file:///a.jpg", "file:///b.jpg"])
            self.assertEqual([m["name"] for m in got["machines"]], ["a", "b"])

    def test_a_password_comes_on_stdin_never_the_command_line(self):
        import io, tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"), \
                mock.patch.object(lsw, "add_machine") as add, mock.patch("sys.stdin", io.StringIO("s3cret word\n")), \
                mock.patch("getpass.getpass", side_effect=AssertionError("no terminal to ask on")), mock.patch("sys.stdout", io.StringIO()):
            self.assertEqual(lsw.main(["add", "pc", "--kind", "remote", "--host", "10.0.0.2", "--user", "me", "--password-stdin"]), 0)
            self.assertEqual(add.call_args.args[5], "s3cret word")

    def test_setup_answers_what_the_app_asks_first(self):
        import contextlib, io, tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"), \
                mock.patch.object(lsw, "found_windows", return_value=[]), mock.patch.object(lsw, "local_way", return_value="not installed"), \
                mock.patch.object(lsw, "memory_free", return_value=8.0):
            lsw.save({"default": "windows", "machines": {"windows": {"kind": "docker"}}})
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                lsw.main(["ui", "setup"])
            got = json.loads(out.getvalue())
            self.assertEqual(got["name"], "windows2")
            self.assertEqual(got["ways"]["podman"], "not installed")
            self.assertIn("11", got["versions"])

    def test_machine_says_whether_its_size_can_change(self):
        import contextlib, io, tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"), \
                mock.patch.object(lsw, "limits", return_value={}), mock.patch.object(lsw, "has_shortcut", return_value=False):
            lsw.save({"default": "mine", "machines": {"mine": {"kind": "podman", "container": "c", "created": True, "resources": {"memory": 6, "cpus": 4}},
                                                      "theirs": {"kind": "docker", "container": "WinApps"}}})
            said = {}
            for name in ("mine", "theirs"):
                out = io.StringIO()
                with contextlib.redirect_stdout(out):
                    lsw.main(["ui", "machine", "-m", name])
                said[name] = json.loads(out.getvalue())
            self.assertTrue(said["mine"]["sizeEditable"])
            self.assertEqual(said["mine"]["limits"], {"memory": 6, "cpus": 4})
            self.assertFalse(said["theirs"]["sizeEditable"], "made elsewhere: changed where it was made")
            self.assertGreaterEqual(said["mine"]["hostMemory"], 4)

    def test_machine_says_when_each_app_was_last_used(self):
        import contextlib, io, tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"), \
                mock.patch.object(lsw, "limits", return_value={}), mock.patch.object(lsw, "has_shortcut", return_value=False):
            lsw.save({"default": "m", "machines": {"m": {"kind": "podman", "container": "c", "apps": [
                {"id": "calc", "name": "Calculator", "last_used": 1700000000}, {"id": "paint", "name": "Paint"}]}}})
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                lsw.main(["ui", "machine", "-m", "m"])
            used = {a["id"]: a["used"] for a in json.loads(out.getvalue())["apps"]}
            self.assertEqual(used, {"calc": 1700000000, "paint": 0}, "never opened: 0, not in Recent")

    def test_home_says_the_default_the_tools_and_the_favourites(self):
        import contextlib, io, tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"), \
                mock.patch.object(lsw, "has_shortcut", return_value=False):
            apps = [{"id": "calc", "name": "Calculator"}, {"id": "regedit", "name": "Registry Editor"},
                    {"id": "charmap", "name": "Character Map"}, {"id": "word", "name": "Word"}, {"id": "dfrgui", "name": "dfrgui"}]
            lsw.save({"default": "b", "machines": {"a": {"kind": "podman", "container": "c", "apps": apps},
                                                   "b": {"kind": "docker", "container": "d", "apps": apps[:1]}}})
            def home():
                out = io.StringIO()
                with contextlib.redirect_stdout(out):
                    lsw.main(["ui", "home"])
                return json.loads(out.getvalue())
            said = home()
            self.assertEqual([m["default"] for m in said["machines"]], [False, True])
            tools = {app["name"] for app in said["apps"] if app["tool"]}
            self.assertEqual(tools, {"Registry Editor", "Character Map", "dfrgui"}, "the system's own tools, not its apps")
            self.assertEqual(said["favourites"], [])
            with contextlib.redirect_stdout(io.StringIO()):
                lsw.main(["favourites", "--set", "Word", "calculator", "Word"])
            self.assertEqual(home()["favourites"], ["Word", "calculator"], "in the order given, once each")
            with contextlib.redirect_stdout(io.StringIO()):
                lsw.main(["favourites", "--set"])
            self.assertEqual(home()["favourites"], [])

    def test_start_can_say_when_it_is_ready(self):
        import contextlib, io, tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"), \
                mock.patch.object(lsw, "start_machine"), mock.patch.object(lsw, "wait_for_rdp"), mock.patch.object(lsw, "notify") as told:
            lsw.save({"default": "windows", "machines": {"windows": {"kind": "podman", "container": "c"}}})
            with contextlib.redirect_stdout(io.StringIO()):
                lsw.main(["start", "windows"])
                told.assert_not_called()
                lsw.main(["start", "windows", "--notify"])
            self.assertIn("is ready", told.call_args[0][0])

    def test_licences_beside_the_sources(self):
        titles = [title for title, path in lsw.licence_files()]
        self.assertTrue(titles[0].startswith("WingOS-LSW"))
        self.assertIn("Linking with the Strata SDK", titles)

    def test_version(self):
        self.assertIn(f"VERSION {lsw.VERSION} ", (Path(__file__).parent.parent / "CMakeLists.txt").read_text())


class SyncApps(unittest.TestCase):
    def test_now_while_connected(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d, mock.patch.object(lsw, "CONFIG", Path(d) / "machines.json"), \
                mock.patch.object(lsw, "desktop_open", return_value=False), mock.patch.object(lsw, "connected", return_value=True), \
                mock.patch("time.sleep"):
            lsw.save({"default": "pc", "machines": {"pc": {"apps": [], "apps_synced_at": 1}}})

            def helper_answers(name, method):  # The client runs lsw sync-apps a moment later.
                data = lsw.load()
                data["machines"]["pc"].update(apps=[{"id": "a"}, {"id": "b"}], apps_synced_at=2)
                lsw.save(data)
                return "(true,)"
            with mock.patch.object(lsw, "gdbus", side_effect=helper_answers):
                self.assertEqual(lsw.find_apps("pc", lsw.load()["machines"]["pc"]), 2)
            with mock.patch.object(lsw, "gdbus", return_value="(true,)"):  # An older helper never answers.
                self.assertRaises(lsw.Failure, lsw.find_apps, "pc", lsw.load()["machines"]["pc"])
            with mock.patch.object(lsw, "gdbus", return_value="(false,)"):
                self.assertRaises(lsw.Failure, lsw.find_apps, "pc", lsw.load()["machines"]["pc"])


class Updates(unittest.TestCase):
    D = "https://github.com/LavakumarVeludandi/wingos-lsw/releases/download/"

    def releases(self):
        def asset(tag, name, url=None):
            return {"name": name, "browser_download_url": url or f"{self.D}{tag}/{name}"}
        return [
            {"draft": True, "assets": [asset("d", "wingos-lsw-0.1.0-99.fc45.x86_64.rpm"), asset("d", "SHA256SUMS")]},
            {"draft": False, "assets": [asset("b3", "wingos-lsw-0.1.0-57.fc45.x86_64.rpm", "https://example.com/x.rpm"), asset("b3", "SHA256SUMS")]},
            {"draft": False, "assets": [asset("b2", "wingos-lsw-0.1.0-56.fc45.x86_64.rpm"), asset("b2", "wingos-lsw-0.1.0-56.fc45.src.rpm"),
                                        asset("b2", "wingos-lsw_0.1.0+58.ubuntu26.04_amd64.deb"), asset("b2", "SHA256SUMS")]},
            {"draft": False, "assets": [asset("b1", "wingos-lsw-0.1.0-54.fc45.x86_64.rpm"), asset("b1", "SHA256SUMS")]},
        ]

    def find(self, package):
        with mock.patch.object(lsw, "installed_package", return_value=package), \
                mock.patch.object(lsw, "download", return_value=json.dumps(self.releases()).encode()):
            return lsw.find_update()

    def test_newest_for_this_system_only(self):
        current, update = self.find(("dnf", "0.1.0", 55, ".fc45.x86_64.rpm"))
        self.assertEqual(current, 55)
        self.assertEqual((update["name"], update["release"]), ("wingos-lsw-0.1.0-56.fc45.x86_64.rpm", 56))  # Not the draft, nor from elsewhere.
        self.assertEqual(update["sums"], self.D + "b2/SHA256SUMS")
        self.assertEqual(self.find(("apt", "0.1.0", 55, ".ubuntu26.04_amd64.deb"))[1]["release"], 58)
        self.assertIsNone(self.find(("dnf", "0.1.0", 56, ".fc45.x86_64.rpm"))[1])
        self.assertIsNone(self.find(("apt", "0.1.0", 55, ".debianforky_amd64.deb"))[1])

    def test_not_from_a_package(self):
        with mock.patch.object(lsw, "installed_package", return_value=None):
            self.assertRaises(lsw.Failure, lsw.find_update)

    def test_installs_only_what_matches_its_checksum(self):
        import hashlib
        update = {"name": "wingos-lsw-0.1.0-56.fc45.x86_64.rpm", "url": self.D + "b2/a", "sums": self.D + "b2/SHA256SUMS", "release": 56}
        good = b"package"
        for body, installed in ((good, True), (b"tampered", False)):
            files = {update["sums"]: f"{hashlib.sha256(good).hexdigest()}  {update['name']}\n".encode(), update["url"]: body}
            with mock.patch.object(lsw, "installed_package", return_value=("dnf", "0.1.0", 55, ".fc45.x86_64.rpm")), \
                    mock.patch.object(lsw, "download", side_effect=files.get), mock.patch.object(lsw, "run_or_fail") as run, \
                    mock.patch("shutil.which", return_value="/usr/bin/dnf"):
                if installed:
                    lsw.install_update(update)
                    self.assertEqual(run.call_args[0][0][:4], ["pkexec", "/usr/bin/dnf", "install", "-y"])
                    self.assertTrue(run.call_args[0][0][4].endswith("/" + update["name"]))
                else:
                    self.assertRaises(lsw.Failure, lsw.install_update, update)
                    run.assert_not_called()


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
                with mock.patch.object(lsw, "extensions_by_type", return_value={"application/pdf": ["pdf", "msi", "exe"]}):
                    self.assertEqual(lsw.linux_apps()[0]["exts"], ["pdf"])  # Windows opens its own programs.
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


class UiFigures(unittest.TestCase):
    """lsw ui live: what lsw-ui draws its graphs and the open apps from."""

    def fake_proc(self, d):
        proc, group = Path(d, "proc"), Path(d, "cgroup")
        (proc / "42" / "net").mkdir(parents=True)
        (group / "docker-1.scope").mkdir(parents=True)
        (proc / "42" / "cgroup").write_text("0::/docker-1.scope\n")
        (proc / "42" / "net" / "route").write_text("Iface\tDestination\tGateway\nqemu\t0000A8C0\t00000000\neth0\t00000000\t0100A8C0\n")
        (proc / "42" / "net" / "dev").write_text("Inter-|\n face |\n    lo: 9 0 0 0 0 0 0 0 9 0 0 0 0 0 0 0\n"
                                                 "  qemu: 500 0 0 0 0 0 0 0 600 0 0 0 0 0 0 0\n  eth0: 1000 7 0 0 0 0 0 0 200 3 0 0 0 0 0 0\n")
        (group / "docker-1.scope" / "cpu.stat").write_text("usage_usec 1234\nuser_usec 1000\n")
        (group / "docker-1.scope" / "memory.current").write_text("4096\n")
        (group / "docker-1.scope" / "io.stat").write_text("259:0 rbytes=30 wbytes=7 rios=1\n8:0 rbytes=10 wbytes=3 rios=1\n")
        (proc / "meminfo").write_text("MemTotal:       1000 kB\nMemFree:  10 kB\nMemAvailable:    400 kB\n")
        (proc / "stat").write_text("cpu  10 1 5 80 4 0 0 0 0 0\ncpu0 1 1 1 1 1 1 1 1 1 1\n")
        return proc, group

    def test_a_containers_totals_come_from_its_cgroup_and_outward_network(self):
        import tempfile
        from unittest import mock
        with tempfile.TemporaryDirectory() as d:
            proc, group = self.fake_proc(d)
            with mock.patch.object(lsw, "PROC", proc), mock.patch.object(lsw, "CGROUP", group), \
                    mock.patch.object(lsw.subprocess, "run", return_value=mock.Mock(returncode=0, stdout="42 2026-12-22T02:00:30.826322271Z\n")):
                got = lsw.machine_counters({"kind": "docker", "container": "w"})
                self.assertEqual({k: got[k] for k in ("cpu", "memory", "read", "written", "received", "sent")},
                                 {"cpu": 1234, "memory": 4096, "read": 40, "written": 10, "received": 1000, "sent": 200})
                self.assertAlmostEqual(got["started"], 1797904830.826322, places=3)
                self.assertEqual(lsw.host_figures() | {"cores": 0}, {"memTotal": 1024000, "memAvailable": 409600, "cpuBusy": 16, "cpuAll": 100, "cores": 0})
            with mock.patch.object(lsw.subprocess, "run", return_value=mock.Mock(returncode=0, stdout="0 0001-01-01T00:00:00Z\n")):
                self.assertEqual(lsw.machine_counters({"kind": "docker", "container": "w"}), {})  # Not running.
        self.assertEqual(lsw.machine_counters({"kind": "remote"}), {})

    def test_live_names_the_open_apps_and_counts_only_a_running_machine(self):
        from unittest import mock
        apps = [{"id": "excel", "name": "Excel", "icon": "/x.svg"}, {"id": "word", "name": "Word"}]
        status = {"details": {"facts": {"edition": "Pro"}, "usage": {"cpu": 5}}, "limits": {}, "state": "running", "why": "", "answering": True,
                  "connected": True, "shown": 2, "showing": ["lsw-w-excel", "lsw-w-excel"], "setup": None}
        with mock.patch.object(lsw, "machine_status", return_value=status), mock.patch.object(lsw, "machine_counters", return_value={"cpu": 1}) as counters:
            got = lsw.live_figures("w", {"kind": "docker", "apps": apps})
            self.assertEqual(got["open"], [{"id": "excel", "name": "Excel", "icon": "/x.svg"}])
            self.assertEqual((got["style"], got["runtime"], got["counters"], got["facts"]), ("running", "running", {"cpu": 1}, {"edition": "Pro"}))
            status["state"] = "stopped"
            self.assertEqual(lsw.live_figures("w", {"kind": "docker", "apps": apps})["counters"], {})
            status["state"] = "paused"  # It still holds its memory.
            self.assertEqual(lsw.live_figures("w", {"kind": "docker", "apps": apps})["counters"], {"cpu": 1})
            self.assertEqual(counters.call_count, 2)
        with mock.patch.object(lsw, "machine_status", side_effect=lsw.Failure("docker is gone")):
            got = lsw.live_figures("w", {"kind": "docker", "apps": apps})
            self.assertEqual((got["text"], got["style"], got["open"], got["counters"]), ("docker is gone", "bad", [], {}))
