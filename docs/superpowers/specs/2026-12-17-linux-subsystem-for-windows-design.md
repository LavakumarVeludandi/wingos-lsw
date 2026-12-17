# Linux Subsystem for Windows (`lsw`): design

Status: approved 2026-12-17. Rust (with IronRDP) was tried the same day and dropped; back to the C++ fork.

"Decided" means the project owner chose it. "Proposed" is a call made while writing this, open to change.

## Why

Windows apps should open on a Wayland desktop as ordinary windows, the way WSL makes Linux feel built in on Windows.
WinApps no longer does this reliably on Fedora with GNOME Wayland: only the full remote desktop works.
WildOS has a Wayland-native client that does work, but it ships only as part of WildOS.

## Goals

- Windows apps open in their own native Wayland windows. No XWayland.
- A standalone app for existing desktops. GNOME on Fedora comes first.
- One command, `lsw`, plus normal launchers in the app grid.
- Linux files open in Windows apps.

## Non-goals for version 1

GPU passthrough, USB passthrough, pausing or saving Windows to disk, Windows Home, games, a settings GUI, distro packages other than Fedora.

## What would make it a failure

- It needs KDE, WildOS or Debian.
- It falls back to showing the whole Windows desktop when an app was asked for.
- It hides errors. (WinApps sends the client's output to `/dev/null`.)
- It loses or changes a user's documents.

## Constraints

- **Licence:** derived from WildOS, so GPL-3.0-or-later, keeping WildOS's copyright notices. The WildOS name and logo are removed.
- **Windows:** Windows 11 Pro, with the user's own licence. Windows allows one remote session per account, so all apps share one connection.
- **GNOME:** an app cannot learn or set its own window position.

## Approaches considered

| | Approach | Trade-off |
|---|---|---|
| **A (decided)** | Fork `wildos-rdp` (C++), then replace it module by module | Apps open early and existing fixes are kept |
| B (tried, dropped) | Rust with IronRDP | IronRDP connected and launched Notepad, but no app window reached the screen; too much to build on |
| C | Port all of Windows mode | Most features, but tied to Debian, libvirt and WildOS |

## What the test showed (2026-12-17)

Run on Fedora 45, GNOME 51, Qt 6.12, FreeRDP 3.34, against the existing `WinApps` container.

- The client builds after one CMake fix (`find_package` must name `GuiPrivate`).
- Notepad and PowerPoint opened, with Qt forced to its Wayland backend. Typing reached Notepad.
- First connection after boot: about 7 s to Notepad's window. Later connections: PowerPoint's window in about 1.5 s, with PowerPoint already running in the last run.

Problems found:

1. **Scale is a race on GNOME.** Two of three runs used 1.0 instead of the real 1.5, which would make apps small or blurry.
2. **Reconnecting brings back every open window**, including an administrator PowerShell window from the WinApps setup.
3. **No way to start a second app** in a running client. WildOS uses a helper inside Windows.

Not tested: menus and pop-ups by hand, dragging, resizing, snapping, moving between monitors, clipboard, sound, opening files.

## Design

### Parts

| Part | Language | Job |
|---|---|---|
| `lsw` | Python, standard library where possible (proposed) | Commands, config, launchers, container control |
| `lsw-client` | C++20 / Qt 6 (from `wildos-rdp`) | The one connection, and a Wayland window per Windows window |
| Windows backend | Container, `dockur/windows` (proposed) | Runs Windows; an existing WinApps container can be adopted |

### Commands

```
lsw install             set up Windows, or adopt an existing WinApps container
lsw run APP [ARGS]      open an app
lsw open FILE           open a Linux file in its Windows app
lsw apps [--sync]       list apps; add them to the app grid
lsw desktop             the whole Windows desktop, for maintenance
lsw status | stop | logs | doctor
```

### Opening an app

1. `lsw run` asks a running `lsw-client` over D-Bus to launch the app.
2. If none is running, `lsw` starts the container if needed, waits for RDP to answer, then starts the client. The loading window shows straight away.
3. The client launches the app with RemoteApp's own execute command (`ClientExecute`). **This is unproven for a second app and is tested first.** If it fails, the fallback is a small helper inside Windows, as in WildOS.

### Files

The home folder is shared through RDP's drive channel, as WinApps does now, so existing `\\tsclient\home\...` recent files keep working. `lsw open` turns Linux paths into Windows ones and refuses files outside shared folders with a clear message.

### Changes to the client

- Remove: KWin scripts, the KDE output protocol, KDE Frameworks, WildOS names, logo and D-Bus ids.
- Fix: take the scale only once the compositor has reported it, per monitor.
- Add: `Launch` over D-Bus, and a filter that keeps background consoles hidden.
- Keep, then rewrite in stages: window tracking, input, clipboard, pop-ups.

### Security

- The Windows password lives in the desktop keyring, not in a plain text file. When adopting WinApps it is read once from `winapps.conf`.
- It reaches the client on standard input only, never on a command line or in a log.
- RDP listens on `127.0.0.1` only. The certificate is remembered on first use and a change is refused.
- Adopting a container never recreates or deletes it or its disk.
- Everything the Windows side sends is untrusted: surface sizes are checked against the real buffer, and strings are read only within their fixed length. (Both were flagged in `wildos-rdp`'s C++.)
- Window titles and file names stay out of normal logs; they appear only with debug logging on.

### Errors

Every failure names its cause and the next step. Client logs are kept and shown by `lsw logs`. `lsw doctor` checks KVM, the container, the RDP port, sign-in and RemoteApp in order.

### Testing

- Unit tests: path conversion, launcher files, config adoption, monitor layout (the existing test is kept).
- Live test: open a throwaway app, check that its window was drawn. **Tests never type into an app that can restore a user's document.**
- By hand on GNOME: menus, drag, resize, snap, two monitors, clipboard, sound.

## Order of work

1. **Client on its own:** fork, de-KDE, scale fix, second-app launch proven.
2. **Daily use:** `run`, `open`, `status`, `stop`, `logs`, adopting the WinApps container.
3. **Desktop integration:** `apps --sync`, icons, file types, keyring.
4. **For other people:** `install` from nothing, `doctor`, a Fedora package.
5. **Later:** finish the rewrite, other desktops, pause and save.

## Known limits on GNOME

- Windows apps won't reopen where they were last placed, unless a GNOME extension is added later.
- Apps that position several of their own windows may look different from Windows.
- Different scales on different monitors may be approximate at first.

## Left to the builder

Module layout, D-Bus names, config format, and the order of rewrites inside the client.
