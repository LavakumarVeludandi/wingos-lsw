# How lsw works on different Linux desktops

Proposal of 2026-12-17. One app for every Wayland desktop, in three layers.

1. **Shared standards do the work.** Everything that matters uses something most
   desktops already have. No desktop's name is checked.
2. **Ask what the desktop can do, not which one it is.** Where a feature is
   missing, lsw still works and the app says what is missing and how to get it.
3. **Small optional add-ons** where no standard exists, such as remembering
   window positions. lsw never needs one.

| Need | Standard used | Where it falls short |
|---|---|---|
| Windows, menus, resizing | Wayland xdg-shell | Apps cannot choose or read their position |
| Own icon per window | Shortcut file; xdg-toplevel-icon | GNOME only uses the shortcut |
| Dark mode, accent colour | Settings portal | Needs a portal installed (small compositors) |
| Tray | StatusNotifierItem with a menu | GNOME needs the AppIndicator extension |
| Notifications | org.freedesktop.Notifications | |
| App list, "Open With" | Shortcut files and MIME types | |
| Password | Secret Service | Needs a keyring running |
| Copy and paste, drag and drop | Wayland, text/uri-list | A copy is seen once an lsw window has focus |

## Order of support

1. **GNOME and KDE Plasma**: tested for every release.
2. **wlroots and Smithay compositors** (Sway, Hyprland, niri, COSMIC): run in
   automatic tests where they can run without a screen; fixed when reported.
3. **Desktops that still default to X11**: out of scope until they run on Wayland.

The app (`lsw-app`) stays one GTK program: it runs on all of them and looks like
a GNOME app. The `lsw` command does everything it does, so a KDE-style front end
can be added later without touching the rest.

## Tested so far (2026-12-18, with a real Windows 11)

| | GNOME (Mutter 51) | KDE (KWin 6.8) | Sway 1.12 |
|---|---|---|---|
| Windows as windows | Yes | Yes | Yes |
| Files, both ways; drop | Yes | Yes | Not until you type or click in an lsw window |
| Formatted text, pictures | Yes | Yes | Same |
| Tray icons, menus, messages | Yes | Yes | Yes |

Sway, like every wlroots compositor, gives the clipboard only to an app that
has had a key press or click from you. In real use that is the copy itself, so
it should work, but the automatic tests send no keys into Windows and cannot
show it. If it falls short, the fix is the data-control protocol, which KWin
and Sway have and GNOME does not: lsw could then copy without your input.

Tests ran on each desktop's own window system, started in a throwaway
container, against the same Windows.

## To do

- Make the KWin and Sway test runs part of the test scripts in the project.

Done: `lsw doctor` (portal, tray, keyring, notifications, disks and each machine,
with what to do), and a switch for tray icons for each machine.
