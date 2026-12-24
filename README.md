# GoMvme147: Motorola MVME147 emulator

An emulator of the Motorola MVME147 VME board, built from an old (~10 years old) code base with Claude's help. It runs the board's firmware, 147Bug, and from it NetBSD 11.1, Linux 7.4 with Debian sid, OS-9/68K and System V/68.

![NetBSD on GoMvme147](Docs/Example01.jpg)

**Documentation: [quick start](Docs/quickstart.md) · [index of all docs](Docs/index.md) · [wiki](https://github.com/OulanB/GoMvme147/wiki) (step-by-step guest installations)**

## What is emulated

- 68030, optimized with Claude's help: up to 500-600 MHz equivalent in turbo on an M4 Max. No real cache (some 147Bug cache tests fail).
- Several 68030 (up to 16, option): one host thread per CPU, for a NetBSD kernel with MULTIPROCESSOR. With 12 CPUs on an M4 Max, NetBSD builds its GENERIC kernel in 12 minutes. With one CPU (default) the board is a standard MVME147. See [several CPUs](Docs/smp.md).
- 68881 / 68882 FPU in exact extended precision (transcendental functions through host doubles).
- MMU with table walks, ATC and transparent translation.
- PCC (timers, interrupts, SCSI DMA), VMEchip (partial). VME RAM up to 3 GB, cached so there is no penalty for NetBSD.
- Two Z85C30 SCCs: four serial ports, each on an SDL VT100 terminal and / or a pty (connect with `screen`); the console can be dumped to a file.
- WD33C93A SCSI: disks (any size multiple of 512 bytes, loaded in RAM or mapped on the file; don't forget to save RAM copies), CD-ROM, tape (SIMH .tap format, the file is modified in real time).
- MK48T02 RTC and BRAM, synchronised with the host clock (year base for NetBSD, Linux or OS-9).
- Am7990 LANCE Ethernet on libslirp, configured like QEMU's user network: `ssh -p 2222 user@localhost`, `scp -P 2222 …` from the host, remote X display.
- Virtual framebuffer, keyboard and mouse, compatible with [Em68030](https://github.com/hha0x617/Em68030-Guest-NetBSD) (NetBSD wscons / X11, Linux fbcon / X11).
- Built-in debugger: breakpoints, watchpoints, kernel symbols, I/O, MMU and FPU views; snapshots of the whole machine.
- Deterministic regression run: `tools/regress.sh` replays reference boots (NetBSD, OS-9, Linux) headless and compares a per-instruction trace hash.

## Building

You need SDL3 (3.4 or later) and libslirp. On macOS, SDL3 is provided as a framework for the Xcode project, and libslirp can be compiled yourself into `/usr/local`. From the command line (macOS, Linux, NetBSD): `cd GoMvme147/Build && make`. Details: [quick start](Docs/quickstart.md).

You also need a 147Bug ROM image (2.42, 2.43, 2.44 or 2.50), not included.

## Using it

- Left click: next serial terminal (0 (console) -> 1 -> 2 -> 3 -> 0 …)
- Right click: configuration UI
- F10: debugger window
- F11: framebuffer window (Ctrl+Shift+V pastes the host clipboard on wscons or X11)
- F12: turbo on / off

Configuration files: one per guest, examples in [Docs/configs](Docs/configs/); the file is chosen with the environment variable `MVME_CONFIG` or `CONFIG_FILE_DEFAULT` in `build_options.h`. All keywords: [configuration guide](Docs/configuration-guide.md).

## NetBSD 11.1 mvme68k

Guide: [Docs/Netbsd11.1/Install.txt](Docs/Netbsd11.1/Install.txt), the wiki, and the [configuration guide](Docs/configuration-guide.md).

- Patch the BOOTST file in TAPEIMAGE (change 0x30 at offset 0x19C to 0x38) so that the whole install kernel is loaded (PR port-mvme68k/61074).
- Build the tape with [mktape.py](Docs/mktape.py) with an 8192-byte block size, or use the ready-made boot tape ([LINK](https://drive.google.com/file/d/1aQ6Qcu8-FypZ0qqRlF8g4QusZuZ5owLC/view?usp=sharing)).
- The 11.1 GENERIC kernel has a race in the serial driver at boot (fixed upstream for the next release): boot it with the serial ports at 1200 baud (`SERIAL_BAUD 1200`), or use a patched kernel.
- RAM: up to 768 MB with 4 KB pages, 1536 MB with 8 KB pages (kernel change), 3 GB and more with the [kernel patch](Docs/netbsd-3gb-8k-patch.md) (otherwise the LANCE buffers cannot be allocated).
- Kernel patches for the framebuffer, mouse and keyboard as a classic wscons: [Docs/Netbsd11.1/FrameBufferPatches](Docs/Netbsd11.1/FrameBufferPatches/); X11R7 with the framebuffer: [framebuffer guide](Docs/framebuffer.md).
- Patched kernels ([LINK](https://drive.google.com/file/d/1htGGnGbQGTyjnjATQKfy1WrrTLyJd5Lz/view?usp=sharing)): serial patch (all serial speeds), framebuffer patch, 4 KB or 8 KB pages, and the SMP kernel (O2SFB.MP).
- SMP kernel: [port of NetBSD MULTIPROCESSOR to mvme68k](Docs/netbsd-smp-port.md), based on [virt68k-smp](https://github.com/MelkhiorVintageComputing/virt68k-smp) by Romain Dolbeau; example configuration: [netbsdSMP.config](Docs/configs/netbsdSMP.config).
- Configuration file for the install given in [Docs/Netbsd11.1](Docs/Netbsd11.1/) (create a 300 MB disk image for a minimal install).
- For the wscons console add `wscons=YES` in /etc/rc.conf, see etc_ttys.txt for the ttys configuration.
- For copy / paste through the pty, add `kern.tty.qsize=16384` in /etc/sysctl.conf and hardware flow control (`rtscts`) on the console.

## Linux 7.4rc7

Guide: [Docs/linux-on-mvme147.md](Docs/linux-on-mvme147.md). Linux starts directly at reset, without 147Bug (`LINUX_BOOT 1`).

- Kernel patches for high memory (ZONE_DMA and memblock: the 24-bit LANCE needs its buffers in the low 16 MB).
- Fix of the Lance network driver (7990 TX queue wake-up).
- Serial support, all four ports (pmac_zilog): [Docs/Linux7.4rc7](Docs/Linux7.4rc7/).
- Framebuffer, keyboard and mouse drivers: [Docs/Linux7.4rc7/em68030-gomvme147-drivers-linux2](Docs/Linux7.4rc7/em68030-gomvme147-drivers-linux2/).
- Patched kernels ([LINK](https://drive.google.com/file/d/1htGGnGbQGTyjnjATQKfy1WrrTLyJd5Lz/view?usp=sharing)).

## OS-9/68K

Guide: [Docs/os9-on-mvme147.md](Docs/os9-on-mvme147.md). Uses the os9_68k_sdk_v12 files (find them yourself…): RomBug and its ROM bootfile in the secondary ROM bank, 147Bug kept. It boots from ROM or from disk, with the network (SoftStax); less tested than NetBSD.

## System V/68 R3V7

Guide: [Docs/sysv68-on-mvme147.md](Docs/sysv68-on-mvme147.md). Boots and installs the basic tape, then boots from disk to the login (network not tested).
