# Fast files between Windows and Linux on one computer (measured 2026-12-19)

Today everything goes through the Remote Desktop connection: about 5 MB/s out
of Windows, 30 MB/s in. Measured on a Podman Windows, 1 GB each, memory to memory:

| Route out of Windows | MB/s |
|---|---|
| Remote Desktop channel (today) | 5 |
| Virtual network, 1,500-byte packets | 113 |
| The same through a relay and `podman exec` | 25-134 |
| Virtual network, 65,520-byte packets (`MTU=65520`), to inside the container | 519 |
| **The same, lsw listening in the container's network itself** | **1,225 and 1,261** |

- **Route:** the helper connects out of Windows to its gateway. lsw opens the
  receiving socket inside the container's network (`nsenter`) and takes it over
  by descriptor, so nothing is copied in between. No open port, no change to
  Windows' firewall. The connection must prove itself with a secret sent over
  the Remote Desktop connection first.
- **Open:** one run in four never connected. Docker's network is root's, so
  lsw can't enter it; there the helper could reach a socket on Docker's bridge.
  lsw's virtual machines block Windows from this computer on purpose and need a
  way of their own. Remote PCs keep the channel, which can be made faster too.
- Files Linux lends to Windows (`\\tsclient`) go the same slow way today.

## Since then

- The lane is built for Podman and carries Windows' disks. 256 MB copied as
  Files does: 79-93 MB/s out, 24-27 in. `smbclient`, which sends many blocks at
  once, gets 245-255 in over the same lane: GNOME's gvfs waits for each block.
- Next: files moved by lsw's own two ends, many blocks at a time, shown in Linux
  as a folder.
- Everything on the lane is now sealed with AES-256-GCM, with keys of each
  connection's own, made from the secret and both sides' random numbers
  (`client/src/lanecipher.h`). A frame that was changed, repeated, left out or
  moved ends the connection, and the lane isn't used again in that session.
- 256 MB as Files copies it, encrypted: 84-85 MB/s in, 90-96 out.
- When Windows can't reach the lane, the same copy goes through the Remote
  Desktop connection, encrypted too: 28 in, 3 out. Tested by breaking the lane.
- Docker, on its default bridge, encrypted, 256 MB as Files copies it: 48-75 MB/s
  in, 51-125 out. 300 files of 10 KB: 4.8 s in, 1.4 s out. Not tried yet: a
  container on a network of its own (compose).
- Windows' own file sharing gives C$ only where `LocalAccountTokenFilterPolicy`
  is set, which lsw does for Windows it installs, since 19 December. An older
  one answers "access denied", with the lane or without. Files moved by the
  helper itself, as the signed-in user, won't need it.
