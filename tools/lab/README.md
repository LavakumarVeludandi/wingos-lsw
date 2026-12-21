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

Delay from mouse to picture: `GSHELL=1 STEPS='[["sweep",100,100,800,500,1500]]' python3 lab.py follow.ps1 f1`,
then `python3 lag.py f1`.
Also: INSTALL=1 puts this lab's lsw-bridge.exe into Windows.
Also: RDP="/network:lan ..." adds FreeRDP options.

Other measures: `rate.py RUN` (pictures a second per window, e.g. with `spin.ps1`), `resize.py RUN`
(after `edge` steps), `clean.ps1` ends lab windows left running in Windows, `set-fps.ps1` sets
DWMFRAMEINTERVAL from `share/fps.txt` (with a `click` on the permission prompt's Yes).

`dwm-test.cpp` (built into `share/dwm-test.exe`, run by `share/dwm-test.ps1` on Notepad): can
DWM's own picture of a window be had, DirectX parts included? Tries Windows.Graphics.Capture three
ways and `DwmGetDxSharedSurface`, each with a time limit, and says how dark the top rows are.
Build: `podman run --rm -v $PWD/tools/lab:/s -v ~/.cache/lsw-lab/share:/o -w /s lsw-mingw
x86_64-w64-mingw32-g++ -std=c++20 -O2 -municode -static -o /o/dwm-test.exe dwm-test.cpp -ld3d11 -ldxgi -lruntimeobject -ldwmapi`
