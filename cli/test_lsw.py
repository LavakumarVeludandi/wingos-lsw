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


if __name__ == "__main__":
    unittest.main()
