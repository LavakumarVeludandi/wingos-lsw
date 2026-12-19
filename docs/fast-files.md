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
- **Docker must not get the lane before its traffic is encrypted** (AES-GCM,
  with keys made from the secret and both sides' random numbers): other
  containers can share its bridge, and the greeting alone doesn't protect what
  follows it.
