MoeRain C-KT600L — QEMU `kt600` v0.1.0
========================================

First public snapshot of the VIA **KT600 + VT8237** Socket A machine
(MoeRain C-KT600L), targeting 32-bit Linux and Windows XP/2000.

Update 2026-12-05
-----------------
- AC'97: report the VIA VT1612A codec IDs (`1106:1612`), subsystem
  `1106:4552`, revision `0x60`; implement byte-lane access to the AC'97
  command register so the VIA WDM driver's 8/16-bit accesses work.
  `VIAUDIO.INF` now matches and installs.
- SATA (VT6420): expose BAR 5 (SStatus/SError/SControl) as a 256-byte
  **I/O** window instead of MMIO.  The Windows `viamraid` driver reads the
  SCRs with `ScsiPortReadPortUlong` (`IN`); with an MMIO BAR5 those reads
  hit an unassigned port and return `0xff`, so the driver saw `DET=0xf` on
  every channel and failed `HwInitialize` with Code 10.  The controller now
  initialises correctly.  Also allow the guest to write `PCI_CLASS_PROG`
  (`viamraid` writes `0x01048f06`, prog-if `0x80` -> `0x8f`) and expose
  subsystem `1106:3149`.
- Runtime: every install/start script now passes `-audio sdl`; bundled QEMU
  executable refreshed to include the fixes above.
- `hayes-modem`: new ISA Hayes-compatible modem (`-device hayes-modem,attach=COM2`;
  `attach=COM1..COM4`, default COM2).  Implements a 16550-style serial port,
  standard AT commands, dial (`ATDT0`, `ATDT0.0.0.0`, ...), and PPP with
  LCP/IPCP and no authentication.  Each instance has its own Slirp network
  (`10.0.3.0/24`: host `10.0.3.2`, guest `10.0.3.15`, DNS `10.0.3.3`).
  Runtime scripts now pass `-serial null` and the modem.
- Machine option `mc97`: `-M kt600,mc97=off` hides the VT8237 MC'97
  modem codec (PCI function 6, `1106:3068`).  It is only a placeholder
  (no Windows driver, and Linux `via82xx_modem` needs full codec
  emulation), so it can be removed from the device tree.  Default is
  `mc97=on`, matching real hardware.

Tested
------
- Windows XP SP3 (Simplified Chinese) installs and boots from PATA.
- Alpine Linux 6.6 (32-bit) boots to login over serial.
- 3× UHCI + 1× EHCI (VT8237 topology), RTL8139, PS/2 keyboard/mouse,
  2× serial, parallel, floppy.
- ACPI: VIA PM + 4-bit PIRQ links at 10/10/11/11, no errors.
- VT8237 AC'97: VIA WDM driver (`VIAUDIO.INF`) installs and programs the
  codec; runtime scripts use `-audio sdl`.
- VT6420 SATA: the Windows `viamraid` driver initialises, stays enabled and
  polls SStatus; Device Manager shows “VIA RAID Controller - 3149” with no
  error, both with and without a disk.  A disk attached to `sata.0` is
  enumerated.
- Modem: Windows 2000 + “Standard 33600 bps Modem” on COM2; dialing `0`
  gives `ATDT0` -> `CONNECT` -> LCP/IPCP -> PPP adapter `10.0.3.15`.
  `ping 10.0.3.2`, `ping 10.0.3.3` and `ping 8.8.8.8` all succeed.
  Linux (Alpine + pppd) on the same `kt600` machine also connects and
  browses via `wget`/DNS.

Assets
------
- `qemu-kt600.patch` — apply to QEMU **v11.2.0-rc3** (`f210851c08`).
- `qemu-voodoo3.patch` — optional 3dfx Voodoo3/Banshee PCI device
  (ported from 86Box, GPL-2.0-or-later). Adds `voodoo3` and `voodoo3-vga`.
- `seaawardbios-kt600.patch` — apply to [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS).
- `bios.bin` — prebuilt SeaAwardBIOS firmware (262144 bytes).

Runtime package (Windows x64)
-----------------------------
`kt600-runtime-win64.zip` (≈ 67 MB) is a self-contained portable build:
QEMU exe + DLLs + `pc-bios` + `bios.bin` + `drivers.iso` + install/start scripts.

Extract anywhere, then:
- `install-xp.bat "D:\ISOs\winxp.iso"` — create disk and boot XP setup
- `install-2000.bat "D:\ISOs\win2000.iso"` — same for Windows 2000
- `start-xp.bat` / `start-2000.bat` — boot an installed system

Optional 3dfx Voodoo3 as the primary display (supply your own Voodoo3 BIOS;
none is bundled):
- `install-xp-voodoo3.bat "D:\ISOs\winxp.iso" [voodoo3.rom]`
- `start-xp-voodoo3.bat [voodoo3.rom]`
- or directly: `-device voodoo3-vga,romfile=D:\path\3k12sd.rom`
  (no `-vga` needed; `voodoo3-vga` is detected as the only primary VGA).

On first boot press a key at the CD prompt; on the post-copy reboot press
nothing so it continues from the hard disk.

Runtime includes `SDL2.dll` (the bundled QEMU links SDL2; `SDL3.dll` is also
present for builds that need it).

SHA-256: `553e0f6f11c068466a86f1276ede30712c98968bd71c66a0354a240f63356a1c`

Build
-----
See `README.md` in the repository.

Known approximations
--------------------
- KT600 northbridge is an i440fx subclass (PCI ID `1106:3189`, PAM 0x59).
- VT82C686B PM reused for the VT8237.
- VT6420 SATA register layout.
- The real H-KT600L BIOS (`Hkt600lv140.bin`) is a compressed Award image and
  does **not** boot in QEMU — it needs the real KT600 shadow path. See
  `docs/real-bios-notes.md`.

Provenance
----------
This is a **personal** project, **not** QEMU upstream. It was developed with
AI assistance. Do **not** submit these patches to QEMU. See `NOTICE.md`.
