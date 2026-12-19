# Windows Apps: new start page, setup and machine pages

Status: waiting for approval. Mockup: `docs/mockups/windows-apps.html` (layout A).

## Why

The app works but reads as one long list: settings, folders and 100+ apps on a
single page, and setup is a small dialog. The user wants a better start page, a
proper setup for remote or local (virtual machine, Docker, Podman), and each
machine shown like Windows 11's Settings: its details, what it uses, and its
settings sorted into pages.

## Goals

- Opening an app is one click from the start page.
- Setup asks one thing at a time and needs no knowledge of containers.
- Every setting and detail has one obvious page.
- Every number shown is real. What can't be read isn't shown.

Not now: light Windows, save and wake, GPU, several machines connected at once,
a KDE version, changing Windows' edition after installing.

Failure would be: pages that look good but hide what works today. Everything the
app can do now stays reachable.

## Approaches

- **A. Sidebar of pages per machine, like Windows Settings. Chosen.** Tidy as
  features are added; one more click between machines.
- B. Tabs on top: quick between machines, crowded with seven pages.
- C. Apps first: quickest for apps, hides the details asked for.

Built in what we have: Python, GTK 4 and libadwaita, GNOME's own widgets and
accent colour, dark and light. No web view and no new dependency.

## Screens

**Start page.** Recently used apps (up to 8), search over every machine's apps,
a card per machine (picture, kind, state, apps open), Add Windows. With no
machine yet, the app opens on First start instead.

**Setup** fills the window; Back always works.
1. *First start:* On this computer / On another PC / Windows already here
   (WinApps, containers and virtual machines lsw finds).
2. *How should it run?* Three cards with what each is for, the recommended one
   marked, and whether this computer is ready. Missing packages: Install It.
   Docker is never installed for the user, as today.
3. *How much may it use?* Memory, cores, disk, beside what the computer has.
   Windows version and account sit under "Change". A choice larger than the
   memory free right now gets a plain warning: a test ran this computer out of
   memory on 2026-12-19.
4. *Installing:* the five steps, percent where there is one. Time left only for
   the download, which is measured; the rest says "usually about 15 minutes".
   Cancel deletes the unfinished Windows, after asking.
   *Another PC:* prepare that PC (save the setup file), its address, the account.

**A machine** has a sidebar: All machines, its name and state, then:

| Page | Holds |
|---|---|
| Overview | Picture, state, Open Desktop, Pause/Start/Shut Down; processor, memory, disk; pinned apps; what needs attention, each with its fix |
| Apps | Search (also opens a typed program), pinned, all apps. An app's menu: pin, show in app grid, force quit. Find Apps in Windows |
| Resources | Processor over the last minute, memory, disk, the programs using the most, limits |
| Sharing | Isolate, Same Folders, Windows' disks, shared folders and read-only, links, Linux apps in Windows |
| Devices | Sound, microphone, cameras, printers |
| Behaviour | Start at login, pause when idle, light or dark, the helper, default machine |
| About | Windows edition, version, activation, updates; what it runs in and its size; account; log; reinstall helper; disconnect; forget or delete |

While Isolate is on, the switches it overrules are greyed out and say why.

**Needs attention** (Overview): not activated; a restart waiting for updates;
Windows' disk nearly full; helper missing or old; installation stopped; machine
does not answer. Nothing there when all is well.

## Where the numbers come from

| | While connected | Otherwise |
|---|---|---|
| Processor | Windows, through the helper | Podman/Docker/libvirt's figure; none for a remote PC |
| Memory used in Windows, heaviest programs | Helper | Last value, with its time |
| Memory set aside here | Podman/Docker/libvirt | The same |
| Disk | Helper (used in Windows) | Last value, with its time |
| Edition, version, activation, updates | Helper, once per connection | Last value, with its time |

Checked: Podman reports the memory set aside (4.4 GB, constant), not Windows'
use, so the two are named apart. Activation takes 2 s to ask, so it is asked
once per connection. Windows 11's registry calls itself "Windows 10 Pro": the
build number decides.

**The helper (version 32)** gets one message each way: the client asks for
details; the helper answers with JSON: facts once, and usage every 2 s only
while someone looks at Overview or Resources. The client keeps the last facts
in `~/.local/state/lsw/details-NAME.json`, private to the user. Program names
only, never window titles or file names.

**Limits.** Only for a Windows lsw installed, and they apply on its next start.
Container: made again with the new size on the same disk, as the end of an
installation does already; the old container is kept until the new one runs.
Virtual machine: its definition is changed. The disk can't be made smaller and
isn't offered. WinApps' and other machines' limits are shown, not changed.

**Activation.** The button opens Windows' own activation settings. lsw never
sees or stores a product key.

**New in machines.json:** `label` (the shown name; the real name stays, as
containers, the keyring and app entries use it), and per app `pinned` and
`last_used`. Older files work unchanged.

## Building it

`cli/lsw-app` is one file of 880 lines and would triple. It becomes a package,
`cli/lsw_app/`: `window`, `home`, `setup`, `machine` and `widgets`, with
`cli/lsw-app` left as the starter. Logic stays in `cli/lsw`.

Order, each step usable and released on its own:
1. The new window: start page, machine pages with all of today's settings.
2. Setup screens.
3. Details and usage from the helper: Resources, About, needs attention.
4. Changing limits.

Checks: unit tests for the new logic in `lsw` (recent and pinned apps, limits
with a failed step put back, details parsing, old machines.json); a test that
every switch has a page; pictures of each page in light and dark at 360, 700
and 1180 px wide; a live run on a test machine. Never on the user's Windows.

## My calls, to check

- "Show notifications here" in the mockup is left out: no such switch exists.
- Renaming changes the shown name only.
- The heaviest programs are read only while that page is open.
- The start page is always first, even with a single machine.
