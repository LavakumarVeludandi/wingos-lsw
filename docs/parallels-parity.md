# The target: Parallels' Coherence, on Linux

What Parallels Desktop does between Windows and macOS, from its own user guide
(version 27, read 2026-12-17), and where lsw stands. This list is the target for lsw.

"Helper" means it needs `lsw-bridge`, our small program inside Windows.
The rest can be done from the Linux side over RDP.

## Windows and launching

| Parallels on a Mac | On GNOME | lsw today | Needs |
|---|---|---|---|
| Windows apps sit beside Mac apps, no Windows desktop | The same, as Wayland windows | Works | |
| Each app has its own Dock icon and can be kept there | Dash, pin to dash | Works | |
| All Windows apps found by Spotlight and in a Dock folder; new installs appear by themselves | Activities search, app grid folder | Works: the helper sends the Start menu; new apps get an entry (in a "Windows" folder on GNOME) and a notification, uninstalled ones go. Store apps too, by their id | |
| Opening an app starts or resumes Windows first | The same | Works: a stopped machine is started, a paused one resumed | |
| Windows tray icons in the Mac menu bar | Top bar | Works, with their menus and messages; a switch for each machine (Windows' Tray Icons, on by default) | |
| Windows Start menu from the menu bar icon | Top bar icon with the apps used most | Works while connected: pinned and last used apps, at most six, and the way to all of them | |
| Dock icon bounces when an app wants attention | "Window is ready" / urgent mark | Works: a window Windows flashes is marked in GNOME ("… is ready") | |
| Force quit a frozen app | From the dash menu | Works: Force Quit in each app's dash menu; a window that closed here but not in Windows has its program ended too | |
| Move windows between Spaces | Workspaces | Works: the app goes on running, and doesn't pull you back | |
| The mouse pointer is the host's own | Yes, by what its users report | Works for Windows' 14 standard pointers; one an app draws itself is shown as it is | |
| Presentations on two screens | Yes | Works: slides on one screen, presenter view on the other, and swapping them; confirmed by the user in PowerPoint | |
| Full-screen apps go full screen | The same | Works, on any monitor | |
| Apps follow each screen's scale | The same | Works, also in the middle of a drag, with a fade once Windows has drawn the app anew; measured on GNOME with 100%, 125%, 150% and 200% | An app that does not support it is scaled by Windows and looks soft |

## Moving things between the two

| Parallels on a Mac | On GNOME | lsw today | Needs |
|---|---|---|---|
| Copy and paste files, both ways | The same | Works, over the encrypted fast lane (Podman). Into Windows: 512 MB in 4.8 s, 3 s of that Explorer starting; 16.6 s without it. Into Linux: 256 MB in 0.7 s; 4.6 s without it. Files that live only in an app (Outlook attachments) come over the Remote Desktop connection | Many small files into Windows take as long as before, mostly in Explorer |
| Copy and paste pictures | The same | Works | |
| Copy and paste formatted text | The same | RTF (office apps) works; HTML (browsers) works both ways with `lsw-bridge` running in Windows | Helper installed by hand for now |
| Drag files onto a Windows app | The same | A true drop at the point, as from Explorer, through lsw-bridge: pictures, videos, any file or folder, linked not copied, and on the whole Windows desktop too. Onto Explorer and the desktop, Explorer copies straight from Linux over the encrypted fast lane with its own progress window (Podman: 512 MB in 1.4 s, 2,000 small files in 24 s, most of it Explorer's own work). Other apps need a path: large videos are copied into Windows over the fast lane first (512 MB in 1 s), and all else is read over the Remote Desktop connection (2 to 9 MB/s measured), so that what an app saves reaches the file in Linux. So is every drop when there is no fast lane. On the fast lane, links in a dropped folder to other folders, or out of it, are left out. Without the helper, a paste into the window | |
| Drag files out of a Windows app | The same | Works through lsw-bridge: real files and files that live only in the app (Outlook attachments); copied to Linux while the drag goes on, real files over the fast lane (Podman: 256 MB and 2,000 small files together in 0.4 s). Tested to the Linux drag on a hidden screen | |

## Files and links

| Parallels on a Mac | On GNOME | lsw today | Needs |
|---|---|---|---|
| "Open With" a Windows app; make it the default for a type | Files, "Open With" | Works for every app: the helper says which files each one opens. A file outside the shared folders has its folder lent until Windows next connects, said in a notification. Never takes a type from the app that opens it now. Store apps too (tested: Photos, Paint, Media Player), through the helper | |
| Double-click an .exe or .msi to install it in Windows | The same, in the Windows you choose | Works: copied in and opened there, permission prompts included. Opt-in as the default, so Wine or Bottles keep it until then. |
| Share chosen folders, read-only if wanted | The same | Works: any folders (`lsw share`, or + in the app); read-only with `--read-only` or the lock button, through a read-only view (fuse-overlayfs). Windows is told a delete worked though nothing changed | |
| Desktop, Documents, Pictures, Downloads are the same folders on both sides | The same | Built, a switch (Same Folders as Linux, off by default): Windows' Documents, Pictures, Music and Videos point at the Linux ones after their files move over; off points them back. Downloads and Desktop stay Windows' own, so downloads keep Windows' internet mark. All of a folder moves or nothing does | |
| Windows' disks in Finder | In Files' sidebar | Works while connected (Windows' Disks in Files, on by default except for remote PCs): Windows' own file sharing, carried by the helper, so nothing is opened to the network. With Podman and Docker over an encrypted connection of its own (about 50-125 MB/s both ways); otherwise, or when that fails, through the Remote Desktop connection (about 30 MB/s in, 3-5 out). Needs an administrator account in Windows, and gvfs (gvfs-smb). Every other program and file manager finds them in /run/user/<uid>/windows-disks, links that go when Windows disconnects (gvfs-fuse) | |
| "Open on Mac" / "Show in Finder" inside Windows | "Open in Linux" / "Show in Files" | Works: Explorer's menu (under "Show more options" on Windows 11); a Windows-only file is copied over first. Programs and scripts are never opened | |
| Mac apps listed in Windows' Start menu and "Open With" | Linux apps there | Works: a "Linux" folder in the Start menu, and each Linux app under "Open with" for its file types (Linux Apps in Windows, on by default); only apps Linux lists start, and files as Open in Linux takes them | |
| Links and mail open on the side you choose | The same | Works: Links Open in Linux (on by default) sends every start of Edge to Linux, so Outlook's and Teams' links too; Edge stays closed meanwhile. Mail links once "Linux browser (WingOS)" is chosen in Windows' Default apps. Needs an administrator account in Windows | |

## Living together

| Parallels on a Mac | On GNOME | lsw today | Needs |
|---|---|---|---|
| Sound | The same | On by default; Windows sees the device (not listened to yet) | |
| Microphone, webcam, Mac printers in Windows | The same | Microphone (off by default) and printers work; cameras work too (a Cameras switch, off by default): lsw carries FreeRDP's camera channel (MS-RDPECAM), which Fedora's FreeRDP lacks, and Windows sees each camera as "(redirected)" | |
| Pause Windows when no app is open; start it at login | The same | Pause works (a switch, off by default; waits for WinApps connections too); Start at Login is a switch too | |
| Clock kept in step | Time zone and clock | Works: Windows shows Linux's time zone (from the connection after the helper first runs); the clock is the computer's own | |
| One switch to isolate Windows from the Mac | Per machine | Works: Isolate from Linux (off by default): sound only; no folders, clipboard, printers, microphone, drops, drags out or links, and Windows' folders become its own again | |

Not in the guide pages read, but part of feeling native: Windows notifications
in GNOME (works: tray icons' messages, and Windows' notifications through
the helper, which reads Windows' notification database; Windows' own popup
is then not shown), and
dark mode following GNOME (works: Light or Dark as Linux, on by default).

## What lsw does that Parallels does not aim at

Docker and Podman machines, and remote PCs, next to local VMs. Because of
those, everything goes through the RDP connection and nothing may depend on
the machine being on this computer. Pausing is the exception: a remote PC
can't be paused.

## Limits

- Dropping files on a window pastes them where the app's cursor or selected
  folder is, not under the pointer, and only works in apps that accept pasted
  files. RDP has no drag and drop of its own.
- Some parts are GNOME's: the tray needs the AppIndicator extension.

## Order

1. Done: formatted text except HTML, tray icons, the top bar menu.
2. (Done: webcam, read-only folders, start at login, sound, microphone, printers, chosen folders, pause when idle.)
3. `lsw-bridge` in Windows: app list kept current, attention and notifications,
   "Open in Linux", links, shared Desktop and Documents, true drag and drop,
   dark mode.
4. (Done: installing Windows by itself, in a virtual machine, Podman or
   Docker, from a first-start screen that also takes remote PCs.)
5. (Done: several machines at once; text and files copied in one paste in the other.)

Source: https://docs.parallels.com/landing/pdfm-ug/parallels-desktop-for-mac-27-users-guide
