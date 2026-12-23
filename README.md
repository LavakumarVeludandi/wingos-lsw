# WingOS-LSW

**Windows apps as ordinary windows on Linux.** Each Windows app opens in its
own window, sits in the dock and the app grid, and shares copy and paste,
files, links, sound and notifications with Linux, the way Parallels Desktop's
Coherence does on a Mac. WingOS-LSW is part of WingOS and works on its own
on any Wayland desktop.

![A Windows app being resized, moved, maximised and restored on GNOME](docs/images/windows.gif)

> **Beta.** Tested on Fedora 45 with GNOME, with KDE's KWin and Sway
> tested in containers, against Windows 11 Pro. Expect rough edges.

## How it works

Windows runs out of sight: in a Podman or Docker container on this computer,
a libvirt virtual machine, or another PC. WingOS-LSW connects to it over
Remote Desktop (RemoteApp) and shows each Windows app as a Wayland window of
its own. A small helper inside Windows, `lsw-bridge`, tells Linux about new
apps, notifications and links, and carries files over an encrypted fast lane.

```
 Linux desktop                              Windows (container, VM or PC)
 ┌──────────────────────────────┐   RDP    ┌──────────────────────────────┐
 │ WingOS-LSW app, lsw command  │◀────────▶│ Windows apps                 │
 │ lsw-client: one window per   │   fast   │ lsw-bridge: apps, links,     │
 │ Windows window               │◀────────▶│ notifications, files         │
 └──────────────────────────────┘   lane   └──────────────────────────────┘
```

### Your Windows and its apps

Open **WingOS-LSW** from the app grid. The first time, it sets Windows up for
you (downloaded from Microsoft, installed and prepared with nothing to do but
wait), or connects to one you have. Then it shows the apps you used last and
your machines; every app is also in the app grid, in a "Windows" folder.

![The WingOS-LSW start page](docs/images/home.png)

Each machine has pages like Windows' own Settings: its apps, what it may use,
and what it shares with Linux.

![The apps of a Windows](docs/images/apps.png)
![What a Windows shares with Linux](docs/images/sharing.png)

### Installing Windows programs

Open an `.exe` or `.msi` with WingOS-LSW, choose the Windows, and it is
copied in and started there, Windows' own permission prompt included. What it
installs appears in the app grid by itself.

<p><img src="docs/images/open-program.png" width="380" alt="Choosing the Windows that opens an installer">
<img src="docs/images/install.gif" width="520" alt="Installing 7-Zip: the permission prompt, the setup, done"></p>

### Settings

The gear at the bottom left: the default Windows, whether `.exe` and `.msi`
files open with WingOS-LSW instead of Wine or Bottles, new apps in the app
grid, when Windows pauses, light or dark, a check for problems, and updates:
Settings asks GitHub for a newer package for your system, and its Update
button installs it after checking it against the release's checksums.

![Settings](docs/images/settings.png)

## What works

- Windows apps as separate windows, with their own icons, in the dock and
  the app grid; a loading window while an app starts; resizing, snapping and
  maximising drawn whole, at sixty pictures a second
- Copy and paste both ways: text, formatted text, pictures, files and
  folders; dragging files onto Windows apps and out of them
- "Open With" a Windows app in Files; "Open in Linux" in Windows; links in
  Windows open in your Linux browser
- Windows' tray icons and notifications in the Linux top bar, and a short
  menu there with the apps used most
- Per machine: sound, microphone, cameras, printers and which folders Windows
  sees; isolating it from Linux; pausing Windows when it isn't used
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
| `ui/` | WingOS-LSW, the app (`lsw-ui`, Qt Quick on the Strata SDK); `cli/lsw-app` starts it |
| `bridge/` | `lsw-bridge.exe`, the helper inside Windows (C++, built with MinGW-w64) |

## Installing

Download the package for your system from the
[releases page](https://github.com/LavakumarVeludandi/wingos-lsw/releases),
then `lsw doctor` says whether this desktop lacks anything.

| System | Package | Install |
|---|---|---|
| Fedora 45 | `wingos-lsw-*.fc45.x86_64.rpm` | `sudo dnf install ./wingos-lsw-*.rpm` |
| Ubuntu 26.04 LTS | `wingos-lsw_*~ubuntu26.04_amd64.deb` | `sudo apt install ./wingos-lsw_*.deb` |
| Ubuntu 26.10 | `wingos-lsw_*~ubuntu26.10_amd64.deb` | `sudo apt install ./wingos-lsw_*.deb` |
| Debian testing (forky) | `wingos-lsw_*~debianforky_amd64.deb` | `sudo apt install ./wingos-lsw_*.deb` |

Each package is tied to the exact Qt of the system it was built for: after
a Qt update, wait for a new package. Ubuntu 24.04 and Debian 13 have a Qt too old for it.

Or build a package in a throwaway container (needs Podman):

```sh
packaging/build-rpm.sh                 # Fedora
packaging/build-deb.sh ubuntu:26.04    # or ubuntu:26.10, debian:testing
```

**Other distributions:** needs CMake 3.25, a C++20 compiler, Qt 6.8 or later
(base, private headers, Wayland), FreeRDP 3.32 or later, Wayland and
wayland-protocols; MinGW-w64 for the Windows helper; the Strata SDK for the
app; and to run, Python 3 and PyGObject (GLib, Gio).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
sudo cmake --install build
```

WingOS-LSW then appears in the app grid. The first time, it asks how you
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
lsw find-apps work           # sync its apps with Windows now
lsw delete work              # delete a Windows lsw installed, files and all
lsw setup-script > windows-setup.bat   # readies another Windows PC; run it there
lsw adopt-winapps            # use an existing WinApps setup, or:
lsw add office --kind docker --container WinApps --user me
lsw apps --import-winapps    # the apps WinApps knows about
lsw run notepad              # open a program
lsw open ~/Downloads/setup.exe   # install a Windows program that is in Linux
lsw update                   # install the newest WingOS-LSW; --check only says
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

Open an `.exe` or `.msi` from your file manager with **WingOS-LSW** (or run
`lsw open setup.exe`): it asks which Windows gets it, the default one chosen,
copies it there and opens it. Windows' own checks and permission prompts apply,
and what it installs appears in the app grid. To have a double click do this
instead of starting Wine or Bottles, switch on *Open .exe and .msi Files* in
Settings, the gear at the bottom left of WingOS-LSW. The copies are in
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
