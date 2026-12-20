# WingOS – Linux Subsystem for Windows

Windows apps as ordinary windows on a Linux Wayland desktop: each app in its
own window, in the dock and the app grid, with copy and paste, files and tray
icons shared between the two. The aim is the same kind of seamless desktop
that Parallels Desktop's Coherence gives on a Mac.

Windows runs somewhere else: in a Docker or Podman container on this
computer, a libvirt virtual machine, or another PC. `lsw` connects to it over
RDP (RemoteApp) and shows each Windows app as a Wayland window.

It is part of WingOS and also works on its own on any Wayland desktop.

> **Beta.** Tested on Fedora 45 with GNOME, with KDE's KWin and Sway
> tested in containers, against Windows 11 Pro. Expect rough edges.

## What works

- Windows apps as separate windows, with their own icons, in the dock and
  the app grid; a loading window while an app starts
- Copy and paste both ways: text, formatted text (RTF), pictures, files and
  folders; dropping Linux files onto a Windows app
- Windows' tray icons and notifications in the Linux top bar, and lsw's own
  menu there to open apps or disconnect
- Per machine: sound, microphone, printers and which folders Windows sees;
  pausing Windows when it isn't used
- Windows Apps, a GTK app: recently used and pinned apps, a search over every
  machine, and pages for each one, as in Windows' Settings: what it is, what it
  uses, what it shares, and what needs attention
- Windows installed by itself, in a container or a virtual machine
- Windows' disks in Files, and for every other program in
  `$XDG_RUNTIME_DIR/windows-disks`; Store apps next to the others
- `lsw doctor`, which says what this desktop or a machine lacks and what to do

What is missing, and what Parallels does that lsw doesn't yet:
[docs/parallels-parity.md](docs/parallels-parity.md). Desktop support:
[docs/desktops.md](docs/desktops.md).

## Parts

| Part | What it is |
|---|---|
| `client/` | `lsw-client`, the RDP client (C++, Qt 6, FreeRDP 3) |
| `cli/lsw` | The `lsw` command: machines, apps, starting and connecting (Python, standard library only) |
| `cli/lsw-app`, `cli/lsw_app/` | Windows Apps, the GTK 4 / libadwaita app |

## Installing

**Fedora 45:** download the package from the
[releases page](https://github.com/LavakumarVeludandi/wingos-linux-subsystem-for-windows/releases)
and install it with `sudo dnf install ./wingos-lsw-*.rpm`. `lsw doctor` then
says whether this desktop lacks anything.

Or build the package in a throwaway container (needs Podman):

```sh
packaging/build-rpm.sh
sudo dnf install dist/wingos-lsw-*.x86_64.rpm
```

**Other distributions:** needs CMake 3.25, a C++20 compiler, Qt 6.8 or later
(base, private headers, Wayland), FreeRDP 3.32 or later, Wayland and
wayland-protocols; MinGW-w64 for the Windows helper; and to run, Python 3,
PyGObject, GTK 4 and libadwaita.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
sudo cmake --install build
```

Windows Apps then appears in the app grid. The first time, it asks how you
want to run Windows and sets that up:

- **On this computer:** a virtual machine (libvirt, as in virt-manager), a
  Podman container or a Docker container. Windows is downloaded from
  Microsoft, installed and configured with no questions asked. It needs a
  processor with virtualisation turned on and 40 GB of free disk space, and
  takes 15 minutes or more after the download.
- **On another PC or server:** its address and account. The app saves a small
  setup file to run there once, which allows Remote Desktop and single apps.
- **A container or virtual machine you already have**, WinApps' included.

Windows needs a licence of your own; enter it in Windows' Settings.

`lsw` installs its helper,
`lsw-bridge`, into Windows by itself on the first connection
(`lsw set --bridge off` to not).

## Using it

```sh
lsw install                  # download and set up Windows here, all by itself
lsw install work --using libvirt   # or podman, docker; --memory, --cpus, --disk
lsw limits work --memory 8 --cpus 4   # how much it may use, from its next start
lsw find-apps work           # list its apps again
lsw delete work              # delete a Windows lsw installed, files and all
lsw setup-script > windows-setup.bat   # readies another Windows PC; run it there
lsw adopt-winapps            # use an existing WinApps setup, or:
lsw add office --kind docker --container WinApps --user me
lsw apps --import-winapps    # the apps WinApps knows about
lsw run notepad              # open a program
lsw run --app word ~/Documents/report.docx
lsw desktop                  # the whole Windows desktop in one window, like Remote Desktop
                             # (Ctrl+Alt+Break: full screen)
lsw shortcut add word        # put an app in the app grid
lsw set --microphone on      # what the machine gets of this computer
lsw share office ~/Projects  # show a folder to Windows as \\tsclient\Projects
```

Passwords are kept in the keyring and passed to the client on standard input,
never on a command line.

## Windows programs and installers

Open an `.exe` or `.msi` from your file manager with **Windows Apps** (or run
`lsw open setup.exe`): it asks which Windows gets it, the default one chosen,
copies it there and opens it. Windows' own checks and permission prompts apply,
and what it installs appears in the app grid. To have a double click do this
instead of starting Wine or Bottles, switch on *Open .exe and .msi Files* in
Settings, the gear at the bottom left of Windows Apps. The copies are in
Windows' temporary folder; those older than a day go the next time.

## Opening files with Windows apps

Windows apps are in Files' "Open With" for the types they know. They never
replace the app that opens a type now. A file in a shared folder opens from
there. For any other, Windows gets the file's folder until it next connects,
since programs save by putting a new file in the old one's place; a
notification says so. lsw doesn't lend your home folder itself, hidden folders,
or folders with links that lead out of them.

## The container

`container/Containerfile` is the whole recipe: dockur/windows at a fixed
version, with lsw's setup files in it. `lsw` builds it on your computer in a
second or two; nothing is published. It holds no Windows: that is downloaded
from Microsoft, and needs a licence of your own.

For a server without lsw, `lsw compose FOLDER` writes the same container as a
compose file, with everything it is built from.

## Permission prompts

When a program wants to become administrator, Windows normally asks on a dimmed
screen of its own, which single app windows can't show. In a Windows that lsw
installs, it asks in an ordinary window instead. Other programs can't press its
buttons, but one could cover or imitate it, so read what it names before you
allow it. For the dimmed screen, set `PromptOnSecureDesktop` to 1 under
`HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\System`; a
notification on Linux then says when Windows is waiting, and the prompt is
answered on the whole Windows desktop. A Windows that lsw didn't install is
left as it is.

## Credits and licence

`lsw-client` started as a fork of `wildos-rdp` from
[Wild OS](https://github.com/wildorigins/wildos) and has since been rewritten
module by module. [WinApps](https://github.com/winapps-org/winapps) and
[dockur/windows](https://github.com/dockur/windows) are what most people will
run Windows with.

GPL-3.0-or-later. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
