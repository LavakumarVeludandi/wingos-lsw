# Lab

Tools for testing lsw-client against a test Windows of your own, on a hidden
screen: nothing appears on your desktop and no keys or clicks reach it.
Output goes to `~/.cache/lsw-lab`. The Windows password comes from the keyring.

- `build.sh`: builds lsw-client (needs the `lsw-desk3` image, from Containerfile.desk3) and lsw-bridge.exe (`lsw-mingw`).
- `lab.py SCRIPT.ps1 RUN`: connects to the machine in `$VMNAME` (default
  `lswtest-new`) and runs `share/SCRIPT.ps1` there as the app. Every picture a
  window shows is saved in `~/.cache/lsw-lab/frames/RUN` (`LSW_TEST_FRAMES`).
  `GSHELL=1` uses a hidden GNOME Shell with `extension/` instead of plain mutter,
  and `STEPS` (JSON) moves a virtual mouse: see `extension/extension.js`.
  Also: `SCREEN=WxH`, `MAX=seconds`, `NOTRAY=1`.
