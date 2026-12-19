# Light Windows: what we know (on hold since 2026-12-19)

On hold until the Parallels features are done. Measured on one laptop (Ryzen 7
PRO 250, Podman, 4 GB for Windows), one or two runs each.

| | As installed | Trimmed |
|---|---|---|
| Memory used, idle | 1.9 GB | 1.5 GB |
| Disk used in Windows | 19.5 GB | 13.0 GB |
| Processes | 139 | 79 |
| Boot until ready | 16 s | 11-13 s |
| Wake from disk until ready | - | 2.4 s |

- **Not a ready image:** Microsoft's Windows 11 terms (2c) forbid publishing or
  copying it. lsw ships a recipe; each computer builds from Microsoft's ISO.
  Activation stays untouched. Wine was considered and turned down.
- **Worth it:** DISM `/StartComponentCleanup /ResetBase` and reserved storage off
  (5.7 GB, 30 s); Store apps, OneDrive, widgets and telemetry off;
  `SvcHostSplitThresholdInKB` at its highest. **Not worth it:** CompactOS (11
  minutes, nothing saved). Defender, updates and WebView2 stay.
- **Save and wake:** QEMU `migrate file:` to disk (2 s, 1.2 GB), then start with
  `-incoming defer`, `migrate_incoming`, `cont`. The processor needs
  `migratable=on,-invtsc` and named `hv-*` flags in place of dockur's
  `hv_passthrough` (`HV=N`, `CPU_FLAGS`). dockur ends a QEMU that prints no boot
  message in 30 s (`waitForBoot` in power.sh), so this needs our own image. The
  file holds Windows' memory: private, and deleted once woken.
- **GPU:** virtio-gpu with Venus shares it with Linux. The Windows drivers
  (Venera, yttrium, vgpu3d) are young, need test signing and no Secure Boot, and
  nobody reports them working in a Remote Desktop session. Not tried.
- `DWMFRAMEINTERVAL` = 15 lifts Remote Desktop's limit from 30 to 60 frames.
