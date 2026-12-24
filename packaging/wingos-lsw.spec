Name:           wingos-lsw
Version:        0.1.0
Release:        72%{?dist}
Summary:        Windows apps as windows on a Linux Wayland desktop
License:        GPL-3.0-or-later AND Apache-2.0%{?strata_prefix: AND OFL-1.1 AND ISC}
URL:            https://github.com/LavakumarVeludandi/wingos-lsw
Source0:        %{name}-%{version}.tar.gz

# lsw-ui, the app's screens, is built only where the Strata SDK is given, compiled
# (packaging/build-rpm.sh with STRATA_SRC): --define 'strata_prefix %{_libdir}/wingos-lsw/strata'.
# Strata is private to lsw there, not offered to other packages.
%global __provides_exclude_from ^%{_libdir}/wingos-lsw/.*$
%global __requires_exclude ^libstrata\\.so.*$

BuildRequires:  cmake
BuildRequires:  gcc-c++
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  freerdp-devel >= 3.32
BuildRequires:  libwinpr-devel
BuildRequires:  libusb1-devel
BuildRequires:  wayland-devel
BuildRequires:  openssl-devel
BuildRequires:  wayland-protocols-devel
BuildRequires:  mingw64-gcc-c++
BuildRequires:  mingw64-winpthreads-static
BuildRequires:  desktop-file-utils

# Qt's private headers tie the client (and Strata) to this exact Qt.
%{?_qt6_version:Requires: qt6-qtbase%{?_isa} = %{_qt6_version}}
%if %{defined strata_prefix}
BuildRequires:  qt6-qtdeclarative-devel
%{?_qt6_version:Requires: qt6-qtdeclarative%{?_isa} = %{_qt6_version}}
%endif
Requires:       qt6-qtwayland%{?_isa}
# (Qt's reader for Fedora's own wallpaper, a .jxl: the window is layered over it)
Requires:       kf6-kimageformats%{?_isa}
Requires:       freerdp-libs%{?_isa} >= 3.32
Requires:       python3
Requires:       python3-gobject
# gdbus, busctl and ss
Requires:       glib2
Requires:       systemd
Requires:       iproute
# Read-only shared folders.
Recommends:     fuse-overlayfs
# Windows passwords are kept in the keyring.
Requires:       libsecret
# Running Windows here: a container, or a virtual machine.
Recommends:     podman
Recommends:     gvfs-smb
Recommends:     gvfs-fuse
Suggests:       libvirt-daemon-driver-qemu
Suggests:       libvirt-client
Suggests:       swtpm
Suggests:       passt
Suggests:       xorriso

%description
WingOS – Linux Subsystem for Windows runs Windows apps as ordinary windows on
a Wayland desktop: each in its own window, in the dock and the app grid, with
copy and paste, files and tray icons shared. Windows runs in a Docker or
Podman container, a libvirt virtual machine or on another PC; lsw connects to
it over RDP (RemoteApp). Includes lsw-bridge.exe, a small helper lsw installs
in Windows for formatted copy and paste.

%prep
%autosetup

%build
%cmake %{?strata_prefix:-DLSW_UI=ON -DCMAKE_PREFIX_PATH=%{strata_prefix}}
%cmake_build

%install
%cmake_install
%if %{defined strata_prefix}
# Strata's library and plugin find each other by rpath; its harmless extra /usr/lib64 is allowed.
export QA_RPATHS=$(( 0x0001 ))
mkdir -p %{buildroot}%{strata_prefix}/%{_lib}
cp -a %{strata_prefix}/%{_lib}/libstrata.so* %{strata_prefix}/%{_lib}/qml %{buildroot}%{strata_prefix}/%{_lib}/
cp -a %{strata_prefix}/licenses %{buildroot}%{strata_prefix}/
%endif

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/*.desktop
QT_QPA_PLATFORM=offscreen %ctest

%files
%license LICENSE NOTICE
%if %{defined strata_prefix}
%license ui/LICENSE.exception
%{_libdir}/wingos-lsw/
%endif
%doc README.md docs/desktops.md docs/parallels-parity.md
%{_bindir}/lsw
%{_bindir}/lsw-app
%{_libexecdir}/lsw/
%{_datadir}/lsw/
%{_datadir}/applications/org.wingos.lsw.App.desktop
%{_datadir}/applications/lsw.desktop
%{_datadir}/icons/hicolor/scalable/apps/org.wingos.lsw.App.svg

%changelog
* Thu Dec 24 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-72
- Dragging the title bar moves the window: no phone pull-down menu at its top edge

* Thu Dec 24 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-71
- The window has no shadow or grey haze around it: its edge is its edge

* Thu Dec 24 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-70
- Fix: the app froze (an endless layout) on a machine page at some window sizes

* Thu Dec 24 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-69
- System look follows the desktop's dark style (the portal's color-scheme)
- Pages kept and shown at once; a machine's app grid no longer rebuilt at each showing
- A taller title bar, the menu button in line, a band when scrolled under; one menu
- The window's shadow drawn directly; smoother maximise and restore
- The loading window in lsw-ui's look

* Thu Dec 24 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-68
- The old GTK app removed: programs open in lsw-ui's Open in Windows page
- Escape closes menus and popups; pages opened in a popup keep Close
- Choices are menus by their row; Logs in a card, with Copy
- A machine's apps without helpers; its card says what is being done
- Tooltips inside the window; nothing cut short at medium width

* Wed Dec 23 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-67
- Scrolling glides and springs back at the ends, on a touchpad and a wheel
- A machine's page opens about five times faster; opening an app no longer
  rebuilds the Apps page
- One physics for everything that moves
- A machine's controls in its card; its facts as rows under About; the title
  bar has the title alone
- The GTK app removed: programs open in the new app's Open in Windows page;
  one window; no GTK 4 or libadwaita needed

* Wed Dec 23 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-66
- A machine's page: the machine beside its apps, a launcher with a search
  bar, Recent and all apps A to Z; narrower, the machine as one card above them
- One look, light and dark: no material choice; Reduce transparency is solid
- The page's actions in the title bar; the sidebar hides, and slides in over
  a narrow window; the window no smaller than a phone's screen
- A machine's settings on one page

* Tue Dec 22 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-65
- The Apps page as a launcher: pinned apps in your order, one tile per app,
  Windows' own tools in a folder, a dot on open apps, a spinner while starting
- Settings, a machine's settings and logs as popup pages; Add Windows, About,
  updates and the licences in the new app
- Settings › Style as in Wing OS: Look, Material (Glass, Frosted, Solid) and
  Legibility; the window is layered over the desktop's picture
- Requires kf6-kimageformats (Fedora's own wallpaper is a .jxl)

* Tue Dec 22 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-64
- The new app on Strata (lsw-ui): apps first, the machines beside them; its
  own title bar with the page's title and actions on GNOME and KDE
- The Apps list leaves out Windows' and Office's helper parts and WinApps'
  duplicate package entries
* Tue Dec 22 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-63
- Fast Pictures removed: every picture comes over Remote Desktop again
- Windows tuned for its apps over Remote Desktop: animations off, sixty
  pictures a second, high-performance power plan, unneeded services off
- Ordinary windows tell the desktop they are solid (opaque region)

* Tue Dec 22 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-62
- Fast Pictures: no app left on an old picture; maximised windows too

* Tue Dec 22 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-61
- Fast Pictures: an even pace, as many pictures as Remote Desktop for DirectX
  windows, and sixty a second once allowed

* Mon Dec 21 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-60
- Fast Pictures: the mouse pointer shows again

* Mon Dec 21 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-59
- Menus without a black frame: rounded corners and their shadow
- Fast Pictures (a test, off unless switched on): Windows' pictures straight
  from Windows over lsw's own fast lane, about twice as many a second;
  Remote Desktop's stay as the backup

* Mon Dec 21 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-58
- Windows apps without the black border: square corners, no dark frame

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-57
- Sync Apps works while Windows is connected too
- The open window shows newly synced apps by itself

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-56
- Updates from GitHub, in Settings and with lsw update

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-55
- Packages for Ubuntu 26.04 and later, and Debian testing
- The project's new address
- The name WingOS-LSW in notifications too
- An answered permission prompt no longer stays on screen
- The README shows how it looks and works

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-54
- The app is called WingOS-LSW; searching for Windows Apps still finds it

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-53
- A line break in the name of a Windows program can't add options to the connection
- Every file copied with a program is marked as from outside, read-only ones too; without the mark it isn't opened

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-52
- Windows programs and installers (.exe, .msi) open from Linux, in the Windows you choose; lsw open does the same
- Settings for lsw itself: the default Windows, .exe and .msi files, new apps in the app grid, pausing, light or dark, a check for problems
- A permission prompt takes the place of the app's loading window instead of opening behind it
- .msi files open in Windows again when Linux has an app for them, such as Bottles

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-51
- Windows are drawn whole: no more missing strips after resizing, snapping, restoring or opening
- Resizing shows finished pictures only; maximising and restoring no longer show black
- Windows draws sixty pictures a second instead of thirty, once it has been restarted
- The loading window stays until the app has something to show; permission prompts no longer black out the screen

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-50
- The tray menu is short: pinned and last used apps with their icons, all apps, the desktop, settings and disconnecting

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-49
- The folder with Windows' disks is in $XDG_RUNTIME_DIR/windows-disks, not in the home folder: a Windows that was shown the home folder could reach the disks of another one through it
- First beta

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-48
- Windows' disks for every file manager and program, in the folder Windows Disks while Windows is connected
- lsw doctor says what this desktop and each machine lack, and what to do about it
- A switch for Windows' tray icons, for each machine

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-47
- Store apps such as Photos, Paint and Media Player open files, and are in "Open With" for the types they take

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-46
- Windows can connect only once for the files copied in it, and a list from before the last copy isn't read

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-45
- Files copied in Windows are pasted in Linux over the encrypted fast lane

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-44
- Once something else is copied, Windows can only finish a paste it is in the middle of; it can't ask which files there are any more

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-43
- Files copied in Linux are pasted in Windows over the encrypted fast lane, in app windows and on the whole desktop

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-42
- Files are only dropped on the window they were meant for, also when getting them ready took a while or the fast lane failed

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-41
- Drops on the window with the whole Windows desktop use the fast lane too
- Large videos dropped on PowerPoint and other apps are copied into Windows over the fast lane first
- A drop in the first seconds of a connection no longer misses the fast lane

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-40
- A dropped folder's links to other folders are no longer gone through, which could have read the whole disk first

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-39
- Only files lsw accepted for a drop are offered to Windows over the fast lane, and links in a dropped folder that lead out of it are left out
- Drops on the window with the whole Windows desktop don't use the fast lane yet

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-38
- Files dropped on Explorer or the Windows desktop, and files dragged out of Windows, are copied over the encrypted fast lane
- A drop on a window that has just opened waits until Windows has that window in its place

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-37
- Presentations on two screens: the slide show and presenter view each fill the screen Windows has them on, also when they are swapped

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-36
- Windows apps are resized from all their edges and corners, with the resize pointer, and are drawn anew while they are

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-35
- The mouse pointer over Windows apps and the whole desktop is Linux's own; a pointer an app draws itself has the right size on scaled screens
- Windows apps fade smoothly into their new size when moved to a screen at another scale, maximised, restored or snapped

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-34
- Windows apps and the whole desktop are drawn at each screen's own scale, and change over as they are moved between screens
- A window keeps its size when it is maximised and restored; it used to shrink a little each time

* Sun Dec 20 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-33
- Files dropped on Windows apps land where they were let go on scaled screens and on a second screen
- Files can be dropped on the whole Windows desktop too, and a notice says so when a drop didn't work
- One press of Back leads from a Windows to the app's start page

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-32
- Copying from and to Windows' disks in Files is much faster with Podman and Docker: a connection of its own, encrypted, with the old way behind it (for Windows installed by lsw 0.1.0-25 or later: others may refuse their disks)
- Opening an app soon after Windows started no longer ends with nothing open

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-31
- Open With lists every Windows app for the files it knows, and opens files from any folder; it never replaces the app you use now
- Same Folders works for Videos, and moves a folder wholly or not at all
- Files with a comma in their name open as the first app too
- Several Windows machines at once, with copying between them; a notice when starting another leaves little memory

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-30
- The compose file refuses to start without a password, instead of using the image's own

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-29
- Windows' "do you want to allow this?" shows up as a window in Windows that lsw installs; containers ask now too, instead of allowing everything
- Elsewhere a notification says when Windows waits for an answer on a screen of its own
- Links Open in Linux works where the Windows account isn't an administrator all the time
- The helper's update no longer fails right after Windows starts
- Containers show how far the download is
- The container is built here from a recipe of its own, at a fixed version; 'lsw compose' writes it as a compose file
- The app's picture is its own

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-28
- A new installation no longer says it was interrupted while it runs
- The app keeps its pages up to date while another window is in front

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-27
- Setting up Windows is new: where, how and how large, one question at a time, with the progress step by step
- An installation can be cancelled; what it left behind is deleted
- A warning before giving Windows more memory than is free
- A new Windows can be connected to where a deleted one used to be
- Resources: what Windows uses right now, and its memory and cores to change
- About shows Windows' real version and whether it is activated; Overview lists what needs attention

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-26
- The app is new: a start page with the apps used last, a search and every machine, and pages for each machine as in Windows' Settings
- Apps can be pinned, and machines given a name of your own
- An installation cut short before Windows' first screen goes on by itself
- A virtual machine whose network ended gets it back by itself
- Virtual machines find names on the internet where this computer has a DNS service of its own

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-25
- Windows' disks in Files, through the connection itself
- The helper no longer loses messages from Linux that arrive while it sends, and is always brought up to date

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-24
- A new Windows has its apps listed as soon as it is installed; "Find Apps in Windows" lists them for any machine
- The app window shows every app of the Start menu, not only those from WinApps

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-23
- Installs Windows by itself: a virtual machine, or a Podman or Docker container, with lsw's helper already in it
- The first start asks how to run Windows: here, on another PC, or one you have
- Waits until Windows itself answers, not just its container's port

* Sat Dec 19 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-22
- Cameras in Windows: a Cameras switch, with FreeRDP's camera channel built in
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-21
- Windows notifications appear as GNOME notifications
- Stricter read-only folders: no links leaving writable shares or climbing out; drops from them go through the read-only view
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-20
- A folder can't be read-only while a writable share overlaps it or a link in it leads outside
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-19
- Read-only shared folders (lsw share --read-only, or the lock button in the app)
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-18
- Open with a Linux app only for file types the app itself opens; terminal programs aren't offered to Windows
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-17
- Isolate from Linux: one switch that gives Windows nothing of Linux's
- Linux apps in Windows' Start menu and "Open with"
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-16
- Windows apps that want attention are marked in GNOME
- Force Quit in each Windows app's dash menu
- Windows follows GNOME's light or dark mode and Linux's time zone
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-15
- When Edge opens as usual (no helper in that session), only msedge.exe itself is started
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-14
- Links Open in Linux runs a copy under Program Files that only administrators can change; Edge opens as usual for users without the helper
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-13
- Links Open in Linux (on by default): every link in Windows, Outlook's and Edge's too, opens in Linux
- Same Folders: Documents moves over now (Windows' hidden links in it stopped the move)
- Settings reach the helper after it upgrades itself
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-12
- Open in Linux refuses Office files with macros; mail addresses from Windows are checked after decoding
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-11
- Open in Linux opens only documents, pictures, sound, video, text and archives; mail links from Windows lose any attachment request
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-10
- "Open in Linux" and "Show in Linux Files" in Windows' Explorer menu
- Links from Windows apps open in Linux, once "Linux browser (WingOS)" is the default browser in Windows
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-9
- Same Folders shares only its folders with Windows, not the whole home folder
- Same Folders leaves Downloads and Desktop in Windows, so downloads keep their internet warnings
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-8
- Same Folders as Linux: Windows' Desktop, Documents, Downloads, Pictures, Music and Videos become the Linux ones (a switch, off by default)
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-7
- Drag files out of Windows apps onto the Linux desktop, Files or any app
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-6
- Files dropped on a Windows app are truly dropped where the pointer is, as from Explorer
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-5
- A loading window closes when its program hands over to another and ends (Internet Explorer opening Edge)
- The Windows helper updates over an old one that hangs on its way out
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-4
- Windows' Start menu apps appear in the app grid by themselves, in a Windows folder
- Start at Login: Windows is started or woken when you log in
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-3
- The whole Windows desktop in one window: lsw desktop, Open Desktop, the top bar menu
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-2
- lsw uses the client installed with it, and says so when the client stops at once
* Fri Dec 18 2026 veludandi <42834442+LavakumarVeludandi@users.noreply.github.com> - 0.1.0-1
- First package
