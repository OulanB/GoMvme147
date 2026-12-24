# GoMvme147 documentation

Start with the [quick start](quickstart.md). Step-by-step guest installations are on the [wiki](https://github.com/OulanB/GoMvme147/wiki).

The notes below were written along the development and keep its history: `sNN` marks a development step (s1 to s98b, November-December 2026), dates are those of the change or of its validation.

## Using the emulator

| Document | Content |
|---|---|
| [quickstart.md](quickstart.md) | Build, ROM, first start, 147Bug basics, choosing a guest |
| [configuration-guide.md](configuration-guide.md) | Every configuration keyword, the configuration UI, compile-time options, the regression run (section 2.1), NetBSD guest settings, network and remote X11, known pitfalls, reference timings |
| [smp.md](smp.md) | Several CPUs (up to 16): `NCPU` and `SMP_THREADS`, what the guest sees, one host thread per CPU or CPUs in turn, debugger and snapshots, speed |
| [user-interface.md](user-interface.md) | Configuration UI windows, layout, ABORT and RESET |
| [debugger.md](debugger.md) | 68030 debugger (F10): breakpoints, watchpoints, vector stops, history, kernel symbols, I/O, MMU and FPU views, several CPUs, snapshots of the whole machine |
| [framebuffer.md](framebuffer.md) | Virtual framebuffer, keyboard and mouse (F11), NetBSD drivers, wscons and X11 setup |
| [configs/](configs/) | Example configuration files: NetBSD, NetBSD with several CPUs, Linux, OS-9, System V/68 |

## Guests

| Document | Content |
|---|---|
| [Netbsd11.1/](Netbsd11.1/) | NetBSD 11.1 install session (Install.txt), install configuration, kernel patches (framebuffer, zs), /etc/ttys |
| [netbsd-11.1-zsc-race.md](netbsd-11.1-zsc-race.md) | NetBSD 11.1 boot panic in zsc1 (kernel race, fixed upstream), bootst tape limit, older NetBSD releases, cross compilation |
| [netbsd-3gb-8k-patch.md](netbsd-3gb-8k-patch.md) | NetBSD kernel patch for 8 KB pages and up to 3 GB of VME RAM with the network |
| [netbsd-smp-port.md](netbsd-smp-port.md) | NetBSD 11.1 kernel with MULTIPROCESSOR: what was written for mvme68k, bugs found, build, tests |
| [virt68k-smp-68030-fixes/](virt68k-smp-68030-fixes/) | Three 68030 fixes for the NetBSD series of [virt68k-smp](https://github.com/MelkhiorVintageComputing/virt68k-smp), the base of the SMP port |
| [linux-on-mvme147.md](linux-on-mvme147.md) | Linux 7.4 + Debian sid: loader, building the kernel and the Debian disk, kernel patches 1-4, framebuffer console, X11 |
| [Linux7.4rc7/](Linux7.4rc7/) | Linux serial patch, kernel config, Em68030 framebuffer / input drivers |
| [os9-on-mvme147.md](os9-on-mvme147.md) | OS-9/68K V3.2: RomBug in the secondary ROM bank, bootable disk, custom bootfile, network |
| [sysv68-on-mvme147.md](sysv68-on-mvme147.md) | Motorola System V/68 R3V7: SCSI firmware, emulator changes, console |
| [mktape.py](mktape.py) | Writes files to a SIMH .tap tape image (install tapes) |

## Technical notes

| Document | Content |
|---|---|
| [emulation-thread-turbo.md](emulation-thread-turbo.md) | Emulation thread, turbo, serial scheduler, deterministic regression traces, optimisation history and measurements, one CPU structure per 68030 (SMP step 1), source layout |
| [cpu30-decoding-audit.md](cpu30-decoding-audit.md) | Audit of the 68030 disassembler and decoder (CMP2 / CHK2, CAS2, FPU / PMMU encodings) |
| [fpu-68881-emulation.md](fpu-68881-emulation.md) | 68881 / 68882 emulation in exact extended precision, exceptions, FSAVE / FRESTORE, denormals |
| [lance-7990-network.md](lance-7990-network.md) | Am7990 LANCE emulation and the libslirp network engine |
