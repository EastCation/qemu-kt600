MoeRain C-KT600L — QEMU `kt600` v0.1.0
========================================

First public snapshot of the VIA **KT600 + VT8237** Socket A machine
(MoeRain C-KT600L), targeting 32-bit Linux and Windows XP/2000.

Tested
------
- Windows XP SP3 (Simplified Chinese) installs and boots from PATA.
- Alpine Linux 6.6 (32-bit) boots to login over serial.
- 3× UHCI + 1× EHCI (VT8237 topology), VT6420 SATA (`sata_via`),
  VT8237 AC'97, RTL8139, PS/2 keyboard/mouse, 2× serial, parallel, floppy.
- ACPI: VIA PM + 4-bit PIRQ links at 10/10/11/11, no errors.

Assets
------
- `qemu-kt600.patch` — apply to QEMU **v11.2.0-rc3** (`f210851c08`).
- `seaawardbios-kt600.patch` — apply to [SeaAwardBIOS](https://github.com/EastCation/SeaAwardBIOS).
- `bios.bin` — prebuilt SeaAwardBIOS firmware (262144 bytes).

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
