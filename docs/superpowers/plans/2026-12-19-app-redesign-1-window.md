# New window (release 1 of 4) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans. Steps use checkbox (`- [ ]`) syntax.

**Goal:** The start page and a machine's pages, holding everything the app does today.

**Architecture:** `cli/lsw-app` becomes a starter for the package `cli/lsw_app/`. Logic stays in `cli/lsw`; the package only draws and calls it. Setup keeps today's dialogs until release 2; Resources and the live details come with release 3, so that page isn't there yet.

**Tech Stack:** Python 3, GTK 4, libadwaita (all installed already).

**Spec:** docs/superpowers/specs/2026-12-19-app-redesign-design.md

## Global Constraints

- No new dependency, no web view; GNOME's widgets and accent colour, light and dark.
- Everything the app can do now stays reachable. Every number shown is real.
- `label` is the shown name only; the real name stays for containers, keyring and entries.
- Old machines.json files work unchanged.

## Review Focus

- An app whose machine was forgotten: gone from Recently used, no crash.
- Docker or virsh slow or missing: the window stays usable, the state says why.
- A machine with no apps: Find Apps in Windows is offered on Overview and Apps.
- A very long app or machine name: shortened, never widening the window (360 px works).
- Isolate on: overruled switches are greyed with the reason, and keep their saved value.

## Tasks

### Task 1: Recent, pinned and shown names in `cli/lsw`
- Produces: `note_opened(name, app_id)`, `recent_apps(data, limit=8) -> [(name, app)]` newest first, `set_pinned(name, app_id, on) -> machine`, `set_label(name, text) -> machine`, `label(name, m) -> str`.
- [ ] Tests: newest first and at most 8; pin saved and taken back; empty label gives the real name back; an app entry without the new fields works; `run(..., app=app)` notes the app.
- [ ] Implement, run `python3 -m unittest -b cli/test_lsw.py`, commit.

### Task 2: The package and its pages
- Files: `cli/lsw_app/{__init__,core,setup,home,machine,window}.py`, `pc.svg`; `cli/lsw-app` the starter; `CMakeLists.txt` installs the package to `share/lsw/lsw_app`.
- Produces: `core.SWITCH_PAGES: {page: [(key, title, subtitle)]}`, `core.OVERRULED: set` (what Isolate overrules).
- [ ] Tests: every key of `lsw.SWITCHES` except `share_home` is on exactly one page; `OVERRULED` leaves out sound, start_at_login, pause_idle, bridge and isolated; every source of apps is listed.
- [ ] Implement; pictures of each page, light and dark, at 360, 700 and 1180 px.
- [ ] Commit.

### Task 3: Release
- [ ] Package, check it starts from the installed layout, parity table, push.
