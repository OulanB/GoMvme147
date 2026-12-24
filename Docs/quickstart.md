# GoMvme147 quick start

GoMvme147 emulates a Motorola MVME147 VME board (68030, 68881/68882, PCC, two Z85C30, WD33C93A SCSI, Am7990 LANCE, MK48T02, VMEchip) well enough to run the board's own firmware, 147Bug, and from it NetBSD, Linux, OS-9 and System V/68. It runs on macOS (main host) and Linux.

## 1. Build

Requirements: a C compiler (clang or gcc), **SDL3 3.4 or later**, **libslirp** (4.7 or later) and zlib.

- **macOS, Xcode**: open `GoMvme147.xcodeproj` and build (SDL3 comes as `SDL3.xcframework` in the repository; libslirp from `/usr/local`, e.g. built from source).
- **Command line (macOS, Linux, NetBSD)**: `cd GoMvme147/Build && make`. The Makefile expects SDL3 and libslirp under `/usr/local`; variants: `make -f Makefile-Linux`, `-Mac-gcc`, `-Mac-clang`, `-NetBSD` (`/usr/pkg`). `make optim` gives a faster binary, `optimized` (-flto). The result is `GoMvme147/Build/GoMvme147`.
- Linux: Debian 12 and Ubuntu 24.04 work; take libslirp from the distribution (`libslirp-dev`) and build SDL3 3.4 from source if the distribution has an older one (`SDL_SetDefaultTextureScaleMode` is a 3.4 function).
- The Makefiles compile with `-fwrapv -fno-strict-aliasing` (as QEMU does; needed with gcc, see netbsd-11.1-zsc-race.md, "Guest GCC miscompiling").

## 2. ROM

The emulator does not include Motorola's firmware. You need a **147Bug** image (versions 2.42, 2.43, 2.44 and 2.50 work): a raw 256 KB file, bytes in 68k order. Put it in `~/MVME/Roms/`, e.g. `~/MVME/Roms/bank1_147bug242.bin`, and name it in the configuration with `ROM_BANK1`. The secondary bank (`ROM_BANK2`) is optional: VxWorks boot ROM, or the OS-9 RomBug image.

## 3. Configuration file

Copy one of the [example files](configs/) to `~/MVME/` and adjust the paths: [netbsd.config](configs/netbsd.config), [netbsdSMP.config](configs/netbsdSMP.config) (several CPUs), [linux.config](configs/linux.config), [os9.config](configs/os9.config), [sysv68.config](configs/sysv68.config). Every keyword is described in [configuration-guide.md](configuration-guide.md) section 1.

The emulator loads the file named by the environment variable `MVME_CONFIG`, otherwise `CONFIG_FILE_DEFAULT` of `GoMvme147/build_options.h` (change it to your own path, or start it with the variable):

```sh
MVME_CONFIG=~/MVME/netbsd.config ./GoMvme147
```

Keep one file per guest: "Save Config" in the UI also writes the 147Bug battery-backed RAM (BRAM lines), where each guest keeps its own boot settings.

## 4. First start

The main window shows the console (Serial 0, SCC1 channel A) as an SDL VT100 terminal. With `PUTEST 1` 147Bug runs its confidence test, then prints the `147-Bug>` prompt.

| Control | Action |
|---|---|
| Right click | configuration UI (applied when you leave it) |
| Left click | next serial port view (Serial 0 = console, 1-3) |
| F10 | debugger window |
| F11 | framebuffer window (with a `FRAMEBUFFER` mode) |
| F12 | turbo on / off |

On a Mac keyboard the F keys may need `fn`, unless "Use F1, F2, etc. keys as standard function keys" is on in the keyboard settings.

The serial ports are also available as pty links (`SERIAL_A 11~/MVME/tty147_A`): `screen ~/MVME/tty147_A 115200` from a host terminal gives a faster console with the host's copy and paste.

Useful 147Bug commands:

| Command | Use |
|---|---|
| `env;d` | reset the board settings to their defaults (answer Y to update the NVRAM, then reset) |
| `iot;t` | scan the SCSI bus and align the logical units on the SCSI addresses (do it once) |
| `bo 0` / `bo 0,,b:` | boot from the disk at SCSI target 0 (partition a:, or b:) |
| `bo 5,0` | boot from the tape at target 5 |
| `ab` / `noab` | set / clear the autoboot |
| `reset` | board reset (answer Y to reset the SCSI bus) |

## 5. Choose a guest

| Guest | Where to start |
|---|---|
| NetBSD 11.1 | wiki page "NetBSD installation", [Netbsd11.1/Install.txt](Netbsd11.1/Install.txt), then [configuration-guide.md](configuration-guide.md) sections 3-5 for a comfortable system (flow control, tty queue, network, X11) |
| Linux 7.4 + Debian sid | [linux-on-mvme147.md](linux-on-mvme147.md): patched kernel (or the prebuilt kernels linked in the README) and a Debian disk made with debootstrap; Linux starts directly, without 147Bug (`LINUX_BOOT 1`) |
| OS-9/68K V3.2 | [os9-on-mvme147.md](os9-on-mvme147.md): RomBug from the OS-9 SDK in the secondary ROM bank |
| System V/68 R3V7 | [sysv68-on-mvme147.md](sysv68-on-mvme147.md): install from tape |

Disk images are plain files. Any size multiple of 512 bytes is accepted; a few sizes keep a real drive geometry (configuration-guide.md, "SCSI disk images"). Create an empty one with `truncate -s 300M ~/MVME/Images/netbsd.hpi`. `SCSIMODE` chooses between a RAM copy (save it from the UI) and a file mapped in memory (every guest write goes to the file).

## 6. Network, display, debugging

- Network: the LANCE is connected to a private slirp network (guest 10.0.2.15, host 10.0.2.2, DNS 10.0.2.3). Host ports are forwarded with `NET_HOSTFWD_TCP`, e.g. `ssh -p 2222 root@localhost`. Remote X11 display on the host: configuration-guide.md section 5.
- Framebuffer, keyboard and mouse: [framebuffer.md](framebuffer.md) (NetBSD) and [linux-on-mvme147.md](linux-on-mvme147.md) (Linux).
- Debugger, snapshots of the machine: [debugger.md](debugger.md).
- Several CPUs, with a NetBSD kernel made for it: [smp.md](smp.md).
- Regression run for developers: `tools/regress.sh` (configuration-guide.md section 2.1).

## 7. When something goes wrong

| Symptom | Fix |
|---|---|
| Nothing at power-up, CPU halted | ROM_BANK1 missing or wrong path: check the `ROM bank 1` line on stderr |
| Configuration settings ignored, date frozen at 2026-11-25 | `TRACE_MODE` (or `RTC_FIXED`) left defined in build_options.h |
| NetBSD 11.1 GENERIC panics while zsc1 attaches | kernel race, fixed upstream: `SERIAL_BAUD 1200` during the boot, or a patched kernel (netbsd-11.1-zsc-race.md) |
| Characters lost when pasting into NetBSD | hardware flow control: `rtscts` in /etc/ttys (configuration-guide.md section 3) |
| Linux shows the year + 2 | `RTC_BASE 1970` |
| 147Bug 2.43+ reports the RTC as not working | keep `BUG_FREQ_MAX` defined in build_options.h (default), or CPUFREQ at 30 MHz or less |

More in configuration-guide.md section 6.
