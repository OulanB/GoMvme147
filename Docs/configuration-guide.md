# GoMvme147 + NetBSD 11.1: configuration guide (2026-11-27, updated 2026-12-22, s84)

A summary of the emulator and guest settings that give a stable, fast system. Measured on a Mac M4 (gcc 15.2 -O3 -flto), NetBSD 11.1 mvme68k, kernel O2S (GENERIC + `file-system PROCFS`, DDB). OS-9 specific settings: see os9-on-mvme147.md. Linux/m68k (mainline kernel, Debian ports root): see linux-on-mvme147.md. Framebuffer, keyboard, mouse and X11 on the framebuffer (kernel O2SFB, drivers, xorg.conf): see framebuffer.md.

## 1. Emulator configuration file

Plain text, one `KEYWORD value` per line, `#` starts a comment; the value ends at the first space (no spaces in paths or lists), except `LINUX_CMDLINE`, which takes the rest of the line (s82). Edited by hand, or from the configuration UI, which covers every keyword except BRAM (section 1.1; "Save Config" rewrites the whole file, including BRAM). The file loaded at start-up is `CONFIG_FILE_DEFAULT` of build_options.h (`~` expanded; `CONFIG_FILE_FALLBACK` if the expansion fails, s45), or the file named by the environment variable `MVME_CONFIG` (s84, takes precedence): keep one file per guest (NetBSD, OS-9, Linux, trace), since Save Config writes the BRAM.

| Keyword | Values | Recommended | Notes |
|---|---|---|---|
| `RAM` | KB | `32768` | On-board RAM (32 MB max on a 147S). |
| `RAML` | KB | `262144` | VME RAM above on-board RAM (UI: 0 to 512 MB, 1, 2, 3 GB). NetBSD sees all of it. A size change rewrites the BRAM through Io_Patch. |
| `FRAMEBUFFER` | `none`, `WxHxD` | `none` (`1024x768x8` with the MVME147_FB kernel) | Virtual framebuffer (s59): VRAM right after the RAM (ramMax rounded to 1 MB), invisible to 147Bug, seen on the bus like VME RAM; registers EMFB FFFE8000 and EMKM FFFE9000 (Em68030 compatible); window on F11. D = 8, 16 or 32. Changing it requires a RESET. Forced to none in TRACE_MODE. See framebuffer.md (mouse wheel since s68 / drv62: `ZAxisMapping "4 5 6 7"` in xorg.conf). |
| `CPUFREQ` | **Hz** | `33000000`…`400000000` | Nominal frequency: target of normal mode, and the floor of turbo mode (System.freq is in Hz; default 33000000). While 147Bug runs, the frequency is capped at `BUG_FREQ_MAX` (25 MHz, build_options.h, s66): see the 147Bug 2.43 note below. Without the cap, avoid roughly 76-95 MHz (see the 147Bug note below). |
| `NCPU` | 1 to 16 | `1` | s95. Number of 68030. 1 = standard MVME147. More: an SMP controller appears at FFFEA000 (bus error otherwise) and only CPU 0 runs until the guest starts the others, which needs a kernel written for it (netbsd-smp-port.md); the usual guests run unchanged. Applied at start-up and RESET. No line: 1. In the UI since s96 (Board window, "CPUs", arms a reset). How it works: smp.md. |
| `SMP_THREADS` | 0/1 | `0`; `1` for speed | s98. With NCPU > 1: 0 = the CPUs run in turn in one host thread (reproducible, no speed gain), 1 = one host thread per CPU (up to 3.4 times faster than one CPU on a parallel build with 8 CPUs). No effect with NCPU 1 nor in TRACE_MODE; the debugger goes back to the turns while it traces or has breakpoints. UI: Board window, "threads", applied on exit without a reset. See smp.md. |
| `TURBO` | 0/1 | `1` | Maximum speed; timers follow the effective frequency. F12 toggles it at run time. Forced off while 147Bug runs (PC in its ROM FF800000-FF83FFFF, or supervisor PC below $8000 where it runs code copied into RAM, since s36; the second rule is off once Linux is loaded, s80, its kernel text starts at $1000), while the UI is shown, and always with TRACE_MODE (F12 ignored). Since s78 the guest clock never runs more than 1 ms ahead of real time. |
| `FPU` | 68881/68882 | `68882` | Selects the FSAVE frame sizes (NetBSD identifies the model from them). Changing it requires a RESET. Default without the line: compile-time `MC68882` in fpu881.c. |
| `PUTEST` | 0/1 | `1` | Sets PCC PURESET at power-up and RESET: 147Bug runs its CPU/FPU/MMU confidence test. |
| `SERIAL_BAUD` | baud, 0 | `115200` (or `76800`) | Character timing for the 4 ports (default 19200). 0 = instantaneous. Independent of the speed the guest programs. Read at every character: a change made in the UI applies from the next character, no restart. `1200` (in the UI list since s58) lets the unpatched NetBSD 11.1 GENERIC boot at CPUFREQ 33 MHz (zsc race, see netbsd-11.1-zsc-race.md); raise it again once the kernel is up. Since s72 (exact character times) the unpatched GENERIC boots at 1200, 9600 and 19200 in normal and turbo mode, and crashes above. |
| `CTRLH` | 0/1 | `1` | SDL terminal keyboard only: the Backspace key gives ^H ($08); CTRLH 1 swaps ^H and DEL so that it gives DEL ($7F), like a host terminal on the pty (NetBSD erase `^?`, OS-9 `bsp=7F`, RomBug `rc`). The pty input is never changed (s48; the s45 swap on the pty was reverted). |
| `CLOCK` | 0/1 | `1` | Synchronise the MK48T02 with the host clock (written in UTC, see section 4). |
| `RTC_BASE` | year 1900..2099 | `1968` (NetBSD), `1970` (Linux), `1900` (OS-9) | Year base of the MK48T02 year register (s41; any year since s75): register = year - base, clamped to 0..99; 1900 keeps the OS-9 convention (year % 100, 00-69 read as 20xx). Linux (rtc-m48t59 on MVME147) counts from 1970: with 1968 it shows the year + 2. Out-of-range values are ignored (stderr). The UI button cycles 1968 / 1970 / 1900; another year from the file is shown as is. In TRACE_MODE taken from the configuration file since s84 (forced to 1968 before). |
| `RTC_FIXED_DATE` | seconds since 1970, or `YYYY-MM-DD` | (none) | s84. Start date of the clock in RTC_FIXED / TRACE_MODE builds only (00:00 UTC for a date), instead of `RTC_FIXED` of build_options.h (2026-11-25 12:00 UTC). For a reference whose disk holds files dated after RTC_FIXED: the Linux reference uses `2027-01-01` (the root password of the Debian disk was changed after 2026-11-25, `unix_chkpwd` refused the account). Ignored in normal builds; written back by Save Config only when set. |
| `ROM_BANK1` | path | `~/MVME/Roms/bug242_147.bin` | Image file of the first ROM bank FF800000-FF9FFFFF (147Bug socket), s51. Raw bytes in 68k order, at most 2 MB (larger: truncated). The bank is a 2 MB buffer filled with FF, then loaded. No line or unreadable file: empty bank, reads FF (the reset vectors are then FFFFFFFF: no boot). |
| `ROM_BANK2` | path | `~/MVME/Roms/vxbbe2.bin` (NetBSD), `…/ROMBUG/rombugger` (OS-9) | Same for the secondary bank FFA00000-FFBFFFFF (VxWorks boot ROM, OS-9 RomBug + ROM bootfile). Replaces `ROM2` (s39-s50, images compiled in from Roms/*.h). |
| `SERIAL_A`…`_D` | `PS[link]` | `10/Users/…/tty147_A` | P = pty (1/0), S = SDL window (1/0), then the optional pty symlink path. pty alone is faster than pty + SDL. |
| `SCSIBUS` | 7 digits | `1100023` | Device type per target 0-6: 0 none, 1 disk, 2 cdrom, 3 tape. |
| `SCSIMODE` | 7 digits | `0000000` | s65. One digit per target 0-6: 0 = image copied in RAM (written back only by Save in the UI), 1 = image mapped on its file (mmap): disk read / write (MAP_SHARED: every write of the guest goes to the file at once, no Save needed and no way back), CD-ROM read only. Ignored for tapes (always used through the file). Applied at the next load of the image (start, Load, Load Config). No line: 0 everywhere; forced to 0 in TRACE_MODE. RAM copy is also a safe mode for tests: the image file stays untouched if the guest or the emulator crashes. |
| `LUN0`…`LUN6` | path | | Image of each target. Since s65 the images are loaded after the whole file is read, so SCSIMODE may be anywhere. |
| `BRAM0`…`BRAMF` | hex | | 147Bug battery-backed RAM (written by Save Config). |
| `SYMBOLS` | path | `/…/netbsd-O2S.map` | GNU ld map file of the kernel, for the debugger (F10): symbols in the disassembly and expressions. No spaces in the path. Invalid file: refused, nothing loaded. Written by Save Config when set. See debugger.md. |
| `DUMP_CONSOLE` | path | (none) | Copy of everything the guest writes on the console (SCC1 A, Serial 0) into a text file, rewritten at each start (s54; was the compile-time TERMINAL_DUMP of terminal.c with a fixed path). No line: no dump. Can be changed from the UI (Debugger window) without restart. |
| `NET_SLIRP_HOSTNAME` | name | `mvme147` | Host name given to the guest by the slirp DHCP server (1-32 letters, digits, `-`, `.`). Default: `NET_SLIRP_HOSTNAME` of net.h. Applied at the next start (s53). |
| `NET_HOSTFWD_TCP` | `h:g[,h:g…]` or `none` | `2323:23,2222:22` | Host port h forwarded to guest port g on the fixed guest address 10.0.2.15; no spaces; at most 16. Default: `NET_HOSTFWD_TCP` of net.h. Applied at the next start (s53). A host port already taken (e.g. by a QEMU on the same Mac) gives `NET slirp: cannot forward` on stderr. |
| `NET_HOSTFWD_UDP` | same | `none` | Same for UDP. |
| `LINUX_BOOT` | 0/1 | `0` (`1` in the Linux config) | s82 (was `#define LINUX_DIRECT`, s80): 1 = at every reset Linux is staged and started directly, 147Bug never runs. No line: 0. Used in TRACE_MODE too since s84 (Linux reference; forced to 0 before); there the bootinfo random seed (BI_RNG_SEED) is fixed. Failure (kernel missing…): stderr, 147Bug starts. |
| `LINUX_KERNEL` | path | `~/MVME/Linux/vmlinuxfb` | Uncompressed ELF vmlinux (gzipped refused). No line: `LINUX_KERNEL` of build_options.h. Also used by the debugger command `linux [go]`. |
| `LINUX_INITRD` | path, `none` | `none` | initramfs (cpio.gz). No line: `LINUX_INITRD` of build_options.h. |
| `LINUX_CMDLINE` | rest of the line | `earlyprintk keep_bootcon console=tty0 lpj=48640 root=/dev/sda rw` | Kernel command line (255 characters max), spaces allowed (trailing spaces trimmed). No line: `LINUX_CMDLINE` of build_options.h. |
| `LINUX_MEM_MAX` | MB, 0 | `0` | Memory given to Linux: 0 = all the RAM, always capped at 3 GB. Was a byte value in build_options.h before s82. |
| `PASTE_RATE` | characters/s, 0 | `100` | s83: framebuffer paste (Ctrl+Shift+V) rate in characters per second of **guest** time (counted in CPU cycles, so the same in turbo and on any host), 0 = unlimited. No line or no file: 100. Under X11 (NetBSD or Linux) keep it below what the X client consumes: the X server queues the key events without limit (xterm ≈ 400 characters/s at turbo; 200 already jams after a while on an M4 Ultra, 100 is smooth; use less on slower hosts). Unlimited is fine on the text consoles (ttyE0, Linux tty1). |
| `KEYMAP` | `host`, `us`, `us-mac`, `fr`, `fr-mac` | the guest's layout | s85. Layout of the **guest** keyboard, used by the framebuffer paste and the symbolic typing: `host` (default) = the host layout, as before (the guest must use the same layout as the host); `us` / `us-mac` = US (ANSI, PC or Mac: same characters in the table), `fr` = French AZERTY PC (ISO, XKB `fr`), `fr-mac` = French AZERTY Apple (ISO), as the docs set it up (NetBSD wscons `fr` + `/etc/wscons.mac-fr`, Linux `fr(mac)` with AltGr+N = `~`). With a guest layout the paste works whatever the host layout, and ê ë â… are typed with the dead keys ^ / ¨. The guest must really use that layout. Keyboard window. |
| `KEY_INPUT` | `physical`, `symbolic` | `physical` | s85. Typing in the framebuffer window: `physical` = key positions (scancodes), the guest layout must match the physical keyboard; `symbolic` (needs a guest `KEYMAP`) = the characters typed on the host, host layout and host dead keys included, are typed again with the guest layout (e.g. a US host keyboard with an AZERTY guest). Shift and Alt are set by the table, Ctrl and Cmd stay physical and Ctrl/Cmd + a character key gives the guest key of that character (Ctrl+C stays Ctrl+C); keys without text (arrows, F1-F12, Return, Backspace, Tab, Esc, keypad) stay physical, with Shift when held. The guest key repeat is not used for characters (the host repeats them). |

ROM banks (s51): loaded at start-up after the config file, and again by every full reset (UI RESET, memory or FPU change, Load Config) for the banks whose file name changed. stderr shows one line per bank: `ROM bank 1 (FF800000): <path>, 262144 bytes loaded`, `ROM bank 2 (FFA00000): empty (reads FF)`, or `cannot open <path>, bank left empty`. To recreate the binaries from the former `xxd -i` headers:
`python3 -c "import re,sys;d=open(sys.argv[1]).read();d=d[d.index('{')+1:d.index('}')];open(sys.argv[2],'wb').write(bytes(int(x,16) for x in re.findall(r'0x[0-9a-fA-F]{2}',d)))" Roms/bug242_147.h bug242_147.bin`

### 1.1 Configuration UI (s53)

Right click opens it; the emulation keeps running at normal speed and the settings are applied on exit (emulation paused), or before Save Config. One window per kind of setting:

| Window | Settings | Applied |
|---|---|---|
| Board | CPUFREQ (list), TURBO, FPU, RAM and RAML (one row since s59), FRAMEBUFFER ("FB" row, list of modes, s59; 1152x722, 1280x720, 1728x1084 in 16 and 32 bpp added in s65), PUTEST, NCPU ("CPUs", s96), SMP_THREADS ("threads", s98) | on exit; RAM, VME RAM, FPU, FB and CPUs arm a reset; PUTEST at the next reset; threads at once |
| Firmware | ROM_BANK1, ROM_BANK2 (path, Load…, Clear, size loaded or "empty"), RTC_BASE (button cycling 1968 / 1970 / 1900, s75), CLOCK | ROM: reset armed (banks reloaded by System_Restart); RTC base on exit (clock rewritten if CLOCK 1) |
| SCSI | SCSIBUS type and LUNn image of each target; "mmap" checkbox per disk / CD-ROM target (SCSIMODE, s65; "mmap (S)" when it differs from the mode of the loaded image) | image on exit if the type is unchanged, type at the next start; mmap at the next load of the image (Load uses the checkbox at once) |
| Serial ports | SERIAL_BAUD, CTRLH, SERIAL_A…D (SDL, pty, link) | on exit |
| Network | fixed addresses shown for information (10.0.2.0/24, gateway, DNS, guest 10.0.2.15, slirp state), NET_SLIRP_HOSTNAME, NET_HOSTFWD_TCP, NET_HOSTFWD_UDP | next start of the emulator |
| Debugger | SYMBOLS (Map: path, Load…, Clear), DUMP_CONSOLE (Dump: path, File… save dialog, Clear), symbol count and dump state | on exit |
| Linux (s82, closed by default) | LINUX_KERNEL (path, Load…, Clear, line below: `ELF 68k, x MB, entry …` or the error), LINUX_INITRD (Load…, Clear), LINUX_CMDLINE, LINUX_MEM_MAX (list: all, 16 MB … 3 GB), LINUX_BOOT checkbox, "Boot now" (armed in red like RESET: reset on exit, then Linux once, the checkbox unchanged; not in TRACE_MODE) | on exit, used at the next reset |
| Keyboard (s83, closed by default) | PASTE_RATE (list: unlimited, 25, 50, 100, 200, 400, 800), guest keyboard layout (KEYMAP, s85), symbolic typing checkbox (KEY_INPUT, s85), paste in progress (bytes, %) and Cancel | on exit (also for a paste in progress) |
| Session | config file, Save Config, Save As, Load Config, Windows… (show / hide), RESET, ABORT, Lock layout, Default layout, status line | — |

Marks: (R) = applied by a reset, (S) = at the next start. Invalid values (host name, forward lists, map file) are refused, the previous value is kept and the reason is shown in the status line and on stderr. Windows can be moved, resized, scrolled and closed (Session excepted, Windows… reopens them; a window opened from Windows… comes over the others; Linux and Keyboard start closed and Default layout closes them again); Lock layout freezes positions and sizes. The layout is not saved: each start uses the default tiling of the 800x600 window (table `ui_win[]` at the top of ui.c, s54): Session | Board, SCSI, Serial ports | Network, Firmware | Debugger.

Runtime controls: right click = configuration UI (since s21 the serial view in use before the UI is restored), left click = next serial view (Serial 0 = channel A = console, shown as "Serial 0 (console)" in the title), F12 = turbo on/off, F10 = debugger window, F11 = framebuffer window (s59; in that window: keys and mouse go to the guest, Ctrl+Alt+G grabs / releases the mouse, Ctrl+Shift+V pastes the host clipboard at PASTE_RATE, the title shows `paste n % at r/s` while it runs, Ctrl+Shift+V again cancels). Disk images are only saved from the UI.

Serial ports: Serial 0-3 = zstty0-3 (/dev/ttyZ0-Z3 on NetBSD). Logins on Z1-Z3 work once enabled in `/etc/ttys`.

Connecting to a pty: `screen /Users/…/tty147_A 115200` (or `cu -l`, `minicom -p`). The link is recreated at each start.

### File paths (s56)
Every path accepts `~` or `~/...` (expanded with $HOME): config file, LUNn images (disk, CD-ROM, tape: load and save), ROM_BANKx, SYMBOLS (also the debugger `sym` command), DUMP_CONSOLE, pty links of SERIAL_x, `hist save`, and the compile-time / environment files (trace, reference, statistics, pcap). The name is stored as written (Save Config keeps `~`). Only a leading `~` is expanded: no `$VAR`, no wildcards, spaces kept (the former wordexp expansion split paths at spaces). Paths in the config file still cannot contain spaces (the value ends at the first space).

### Building on Linux (s56, Debian 12 arm64, gcc 12.2, libslirp 4.7.0)
- scsi_disk.c / scsi_cdrom.c: `#include <errno.h>` instead of `extern int errno;`.
- scsi.c: enums without a fixed underlying type (`enum x : uint8_t` needs C23; gcc 15 accepts it, gcc 12 does not). The enum types are never used for variables or fields, so nothing changes.
- net.c: `net_ssize_t` = `slirp_ssize_t` from libslirp 4.9.0 (macOS 4.9.x), `ssize_t` before (4.7.0 has no slirp_ssize_t); `slirp_pollfds_fill_socket` is used from 4.9.0, `slirp_pollfds_fill` before.
- main.c / system.c: no more `<wordexp.h>`.
- s59: one more source file, fb.c (add it to the project / Makefile).
- s74: one more source file, linux.c (Linux loader; always compiled since s82). s84: added to GoMvme147/Build/Makefile (it was missing, the command-line build failed), with `-lm` and a `regress` target. tools/regress.sh builds without these Makefiles.
- 2026-12-24: the five Makefiles of GoMvme147/Build (Makefile, -Linux, -Mac-gcc, -Mac-clang, -NetBSD) have the same, complete list of sources. A changed header recompiles everything, and cpu30_mt.o is rebuilt when a source of the CPU core changes (cpu30_mt.c includes them). `make` uses `-fwrapv -fno-strict-aliasing`, like `optim` and tools/regress.sh. Each one was built on Linux (gcc, clang, bmake for the NetBSD one); not yet on a NetBSD host.
- s94-s98: more source files, snapshot.c, smp.c, cpu30_mt.c (second compilation of the CPU core, smp.md); pthread is used.
- Serial flow control (s62): RTS/CTS towards the guest applies only while DTR is asserted (NetBSD with crtscts); 147Bug, which drives neither, is never blocked.
- Validated by the user (2026-12-01, s57): Debian (kernel 6.1, arm64, UTM on the Mac): build, NetBSD guest `make kern_tc.o`, pty reconnection with screen; Ubuntu 24.04 x86_64 (GNOME, Wayland): runs, remote X display (section 5); Debian x86_64 with a plain X server: remote X display worked as on the Mac.

### SCSI disk images
- Disk images (s65, scsi_disk.c `disk_geom[]`, one table for both modes): known sizes keep their geometry: 152119296 bytes (256-byte blocks, 63 x 1572 x 6), 304238592 (512, 42 x 1572 x 9; the mmap path used 256-byte sectors before s65, it never ran), 524288000 (512, 32 x 3200 x 10), 1992294400 (512, 32 x 7600 x 16), 3984588800 (3800 MB, 512, 32 x 7600 x 32). Any other size multiple of 512 bytes, from 1 MB up to 2^32 blocks (2 TB, READ CAPACITY 10 limit), is accepted with a generic geometry (16 heads, 32 sectors, informational only) and a stderr line `[SD] image of N bytes: generic geometry`.
- RAM copy: the file is read directly into the image buffer (before s65 it was first read into a temporary buffer, then copied: twice the memory). mmap: MAP_SHARED, the file is the disk; Save = msync. CD-ROM mmap: read only, MAP_PRIVATE.
- Sizes and offsets (s65): image sizes in uint64_t / size_t, offsets `(size_t)lba * bytes_per_sector`, cylinders in DWORD; READ / WRITE (6 and 10) beyond the end of the disk give CHECK CONDITION, ILLEGAL REQUEST, LBA out of range (21h) instead of reading outside the buffer. Images larger than 4 GB work on a 64-bit host (READ CAPACITY 10 up to 2 TB; MODE SENSE block descriptor clamped to FFFFFFh blocks).
- INQUIRY of the disk (fixed by the user, 2026-12-08): vendor / product / revision are left-justified and padded with spaces (`"SEAGATE "`, `"ST225N          "`, `"1.00"`); the right-justified product `"          ST225N"` made NetBSD show an empty name (`<SEAGATE, , >`).
- Page cache (mem30.h, `PC30_ENTRIES` 256 direct-mapped, 4 KB granule, read and write tables): hit rate measured above 99 % with the 3 GB / 8 KB-page kernel (PAGE_CACHE30_STATS), kept as is. With 8 KB MMU pages a page uses two entries (granule min(4096, page size)).
- Interrupt held while a received byte is unread (s66d, scsi.c `update_irq`): in polled I/O, as long as DBR is set with bytes in the FIFO, the pending WD33C93 interrupt is not raised; it is raised when the host reads the last byte (datasheet 33C93A 7.4.2 / 6.2.21: the host services DBR until the interrupt occurs). Before s66d, DBR and INT came together (ASR = 81). 147Bug 2.42 and NetBSD test DBR first and worked; 147Bug 2.43 tests INT first (wait loop FF82DB70), so it never read the status and message bytes of its first command (IDENTIFY C0, Transfer Info per phase), never saw Command Complete (command state `$CC` at offset $C4 of its control block, set by FUN_ff82e21a while reading bytes, or by the 16h handler), took the final 85h for an intermediate disconnect, enabled reselection and waited forever (loop FF828C68 on PCC DMA DONE / ASR INT). Validated by the user (2026-12-10): 147Bug 2.42, 2.43, 2.44 and 2.50 (the last release) boot NetBSD, `make` OK; OS-9 boots with all four versions. Note: in Transfer Info, STATUS and MSG IN bytes always go through the Data register, even in DMA mode (33C93A 7.5.6, 33C93B 3.1.4); an attempt to route them by DMA (s66, s66b, s66c) was wrong and reverted. scsi.c emulates a 33C93A (EAF reset gives 01); 33C93B-only features (RAF, microcode revision in CDB1, Queue Tag register 1A, FFE, CIP) are not emulated and none of the 147Bug versions above needs them.
- End of the program (SDL_AppQuit, s65): Scsi_Close writes back and unmaps the mapped disks (msync + munmap), frees the RAM copies (not saved: use Save), and closes the tapes (truncated at the end of data).
- MODE SENSE / MODE SELECT (s77): the 10-byte forms (5Ah / 55h, asked by Linux sd) share the pages of the 6-byte forms; page 0Ah (control, zeros) is returned only when asked by number, so the 3Fh answer seen by 147Bug, NetBSD and SysV/68 is unchanged (trace unchanged). The MODE SENSE(6) mode data length is one more than the SCSI definition, kept as is.
- s49: after loading, an OS-9 RBF image (LSN0 with DD_SYNC "Cruz" at $60 and DD_LSNSize = 256 at $68) is presented with 256-byte blocks (READ CAPACITY, MODE SENSE, reads and writes; nsectors and the sector count doubled, same image size). The OS-9 driver rbvccs compares the READ CAPACITY block size with its descriptor and fails with E$SectSize (176) otherwise. NetBSD images and RBF images formatted with 512-byte sectors are not affected; stderr shows `[SD] OS-9 RBF image with 256-byte sectors`.

### 147Bug "CPU running at N MHz" (analysed 2026-11-28)

147Bug counts loops (cache off) during one second of the MK48T02 and assumes a real MVME147 timing (13.2 cycles per `subq.l` + `bne`, DRAM wait states); the emulator counts 9.9. It therefore shows about 1.32 x CPUFREQ, keeps only two BCD digits (modulo 100), and stores the value in BRAM 0743; above 25 it also sets bit 4 of BRAM 076D. Measured (turbo on, same as normal mode since s36):

| CPUFREQ | 16 | 33 | 50 | 75 | 80 | 100 | 200 | 300 MHz |
|---|---|---|---|---|---|---|---|---|
| Shown | 21 | 43 | 66 | 99 | 5 | 31 | 63 | 95 |

Display only: NetBSD calibrates DELAY() itself and ignores 0743. **Avoid CPUFREQ around 76-95 MHz** (1.32 x f between 100 and 125: 147Bug shows 0-25 and does not set bit 4 of 076D, unlike every other frequency from 20 MHz up; same effect near 152-170 and 228-246 MHz). Since s66 the table only applies with `BUG_FREQ_MAX` commented out: with the cap, 147Bug always measures 25 MHz and shows 33 MHz for any CPUFREQ of 25 MHz or more.

### 147Bug 2.43: RTC check fails above about 31 MHz (analysed 2026-12-10)

147Bug 2.43 (2.42 does not) checks at start-up that the MK48T02 seconds advance, with a time-out counted in loops (or timer ticks) calibrated for a real board. The emulated CPU and the PCC timers follow emulated time (cycles), the MK48T02 follows host time. Above about 31 MHz the time-out expires in less than one real second: 147Bug concludes that the oscillator is stopped and stops it itself (`CLK secs <- 88`, ST bit set with DEBUG_CLOCK); the clock then stays frozen. Measured by the user: 25 MHz works (turbo included, since turbo is off in 147Bug), 31 MHz fails. Keeping the sub-second phase across the W bit (the MK48T02 divider is not reset by W) does not change anything.

Fix (s66): `BUG_FREQ_MAX` in build_options.h (25000000). While 147Bug runs (same test as the turbo cut: PC in FF800000-FF83FFFF, or supervisor PC below $8000), the emulation thread uses min(CPUFREQ, BUG_FREQ_MAX) for the slice length and the PCC time base; NetBSD and other code run at CPUFREQ. 147Bug then sees a 33 MHz 68030, consistent with a real MVME147. Not applied in TRACE_MODE (the reference hash was recorded at 200 MHz with 2.42). With the cap commented out, run 147Bug 2.43 with CPUFREQ at 30 MHz or less, or use 2.42.

Correction (s84): the time-out is calibrated for the CPU speed of a real board, so it also expires with RTC_FIXED, where the MK48T02 follows emulated time: 147Bug 2.50 at 200 MHz in TRACE_MODE reports "MK48T02 (RTC) not working properly" and "CPU running at 0 MHz" (any RTC_BASE, RAML or BRAM). The cause is the CPU / RTC speed ratio, not only host versus emulated time. Rule for the regression references: a reference that runs 147Bug 2.43 or later needs CPUFREQ ≤ 30 MHz in its configuration file (netbsd-bug250 runs at 25 MHz). A Linux direct-boot reference is not affected (147Bug never runs).

## 2. Compile-time options (all off by default)

Trace options, the frozen trace configuration and default file names are grouped in **build_options.h** (included by system.h, since s17/s18).

| Option | File | Purpose |
|---|---|---|
| `TRACE_MODE` | build_options.h | One switch for a deterministic run: enables TRACE_HASH, RTC_FIXED, NET_OFF, and forces what would make a run non-deterministic (System_TraceConfig, applied after every config load and in the UI): turbo off (F12 ignored), no framebuffer, disks in RAM copy (SCSIMODE 0), the 4 serial ports on SDL only. Since s84 everything else (CPUFREQ, RAM, RAML, ROM banks, RTC_BASE, SERIAL_BAUD, LINUX_*) comes from the configuration file of each reference, chosen with `MVME_CONFIG`; the overrides `TRACE_CPUFREQ`, `TRACE_RAM_KB`, `TRACE_RAML_KB`, `TRACE_RTC_BASE`, `TRACE_SERIAL_BAUD`, `TRACE_ROM_BANK1` / `_2` are commented out and only force a value when defined. The UI keeps the values of the loaded file. A "TRACE_MODE: …" line (frequency, RAM, VME RAM, baud, Linux boot) is printed on stderr and the title shows "(trace)". Console input only through `MVME_TRACE_SEND` (no keyboard). Regression runs: section 2.1. |
| `TRACE_HASH` | build_options.h | Deterministic CPU trace (code in system.c / cpu30_exec.c): since s84 the state (PC, SR, D0-A7, cycles) is mixed at every instruction into 4 independent FNV-1a lanes, two 32-bit values per 64-bit step, combined into `h=` only at check lines (one chain of 19 dependent multiplies cost about a third of the run time: 46 → 62-66 MIPS on the M4). A check line every 2^SHIFT passes: `n= cyc= pc= sr= h= x=`. Defaults `TRACE_FILE_DEFAULT`, `TRACE_REF_DEFAULT`, `TRACE_SHIFT_DEFAULT`; environment variables of section 2.1 take precedence. References recorded before s84 (ref5 and older) differ on `h=` only. Current references: section 2.1. |
| `RTC_FIXED` | build_options.h | Clock starts at a fixed date (1795608000 = 2026-11-25 12:00 UTC, or the `RTC_FIXED_DATE` line of the configuration file, s84) and follows emulated time. **Must be off in normal use** (otherwise the date is frozen at every boot). |
| `NET_OFF` | build_options.h | No libslirp engine: the wire is empty. |
| `BUG_FREQ_MAX` | build_options.h | **On by default** (s66, 25000000 Hz): frequency cap while 147Bug runs (section 1, 147Bug 2.43 note). Not applied in TRACE_MODE: references with 147Bug 2.43+ set CPUFREQ ≤ 30 MHz instead. Comment it out to run 147Bug at CPUFREQ. |
| `LINUX_KERNEL`, `LINUX_INITRD`, `LINUX_CMDLINE` | build_options.h | Since s82 only the defaults of the config lines of the same names (section 1); `LINUX_BOOT`, `LINUX_DIRECT` and `LINUX_MEM_MAX` are gone (config lines `LINUX_BOOT`, `LINUX_MEM_MAX`). The debugger command `linux [go]` (s74) is always available. See linux-on-mvme147.md. |
| `CONFIG_FILE_DEFAULT`, `CONFIG_FILE_FALLBACK` | build_options.h | Configuration file loaded at start-up (s45). |
| `PROFILE_OPS`, `PROFILE_POLL`, `PROFILE_DOOP` | cpu30_exec.c | Opcode statistics, wait-loop finder, out-of-line doOp30 for Instruments. Output files `OPSTATS_FILE_DEFAULT` / `POLLSTATS_FILE_DEFAULT` (build_options.h) or env `MVME_OPSTATS` / `MVME_POLLSTATS`. |
| `PAGE_CACHE30_STATS` | mem30.h | Page cache hit rate (disables the inline path). |
| `QF_FUSED` | cpu30_ops.h | Fused fast functions (on; comment out to use _QG_ only). |
| `MMU30_TRACE_*` | cpu30_int.h | MMU fault / PTEST / walk / register / ATC traces. |
| `SCSI_DEBUG` | scsi.h | WD33C93 trace: register accesses, commands, bus phases, interrupts (very verbose). |
| `DEBUG_CMD` | scsi_cdrom.c (and other SCSI devices) | Log of every SCSI command received by the device. |
| `DEBUG_VMECHIP` | vmechip.h | VMEchip register accesses on stderr (s50; before s50 always printed). "VME CHIP Initialized" and "SYSRESET demanded" are always shown. |
| `DEBUG_CLOCK` | io.c | MK48T02 register accesses. |
| `NET_SLIRP_*`, `NET_HOSTFWD_*`, `NET_PCAP_FILE` | net.h | slirp network 10.0.2.0/24 and guest address 10.0.2.15 (fixed), IPv6, TFTP, `NET_HOSTFWD_LOCALHOST_ONLY`, pcap capture. `NET_SLIRP_EMU` (on, s43): FTP PORT rewriting for active FTP. `NET_SLIRP_HOSTNAME` and `NET_HOSTFWD_TCP` / `_UDP` are only the defaults of the configuration lines of the same names (s53). |

### 2.1 Regression run (s84, D1 + D3)

`tools/regress.sh` (repository root, bash 3.2 and Linux, no `timeout` needed) builds the emulator with `-DTRACE_MODE` for each compiler (`-c "gcc clang"`, default `$CC` or `cc`; objects in `build/regress/<cc>/`, default `CFLAGS` `-O3 -fwrapv -fno-strict-aliasing`, SDL3 and libslirp through pkg-config or /usr/local), then replays every reference of `tools/regress.list` headless (SDL `dummy` video driver; `-w` shows the windows) and unpaced, and prints PASS / FAIL / TIMEOUT per reference; exit code 0 when all pass. `-R name` records `<ref>.new` (check it and its console dump, then rename it), `-B` skips the build, `-p` paces at real time. Logs and traces: `build/regress/logs/`. `make regress` in GoMvme147/Build runs it.

Environment variables of a TRACE_MODE / TRACE_HASH run (set by the script):

| Variable | Effect |
|---|---|
| `MVME_CONFIG` | configuration file of the run (also outside TRACE_MODE) |
| `MVME_TRACE_FILE`, `_REF`, `_SHIFT`, `_FROM`, `_TO` | output trace, reference (`/nonexistent` = no comparison), one check line every 2^SHIFT passes, per-instruction window |
| `MVME_TRACE_FAST=1` | no real-time pacing of the 1 ms slices. The time base is fixed and every device follows CPU cycles, so the trace is identical (checked against a paced run over 587 M passes); the run is only limited by the host |
| `MVME_TRACE_EXIT=1` | quit when the run is decided: end of the reference (exit 0), first divergence (1), `MVME_TRACE_STOP` reached before the end of the reference (1), or stop / until reached while recording (0). Summary line `TRACE_HASH: PASS after N passes, L lines compared, T s host time (M MIPS)` |
| `MVME_TRACE_STOP=N` | stop after N passes |
| `MVME_TRACE_UNTIL=text` | stop at the next check line once the text has been written on the console (SCC1 A); ignored while comparing (the reference's end decides) |
| `MVME_TRACE_SEND="expect\|send;…"` | scripted console input: each send is queued on the console input when its expect text has appeared, in order, from the emulation thread (deterministic). UNTIL is armed after the last send. Escapes in SEND and UNTIL: `\r \n \s \| \; \\` |

`tools/regress.list`: one reference per line, `name config ref until stop shift timeout send` (`-` for none). Current references (all files in `~/MVME/Ref`, validated 2026-12-22 with Apple clang 21 and gcc 15.2, identical traces):

| Name | Configuration | Until / send | Lines (shift 24) | Time on the M4 |
|---|---|---|---|---|
| netbsd-bug242 | mvme147_netbsd.config: 147Bug 2.42 + vxbbe2, 200 MHz, 32 MB, NetBSD2GO disks | stop 2063597568 (same end as ref5) | 123 (`mvme147_trace_hash_ref6.txt`) | 33 s, 66 MIPS |
| netbsd-bug250 | mvme147_bug250.config: 147Bug 2.50, 25 MHz, same disks | `login:` | 113 (`trace_bug250.txt`) | 31 s |
| os9 | mvme147_os9.config: RomBug in bank 2, 33 MHz, RTC_BASE 1900, NetBSD2GO_OS9.hpi | `RomBug:\|g\r;menu:\|hs\r`, then `$\s` | 5 (`trace_os9.txt`) | 2 s |
| linux | mvme147_linux.config: LINUX_BOOT 1, vmlinuxfbser4, 200 MHz, 288 MB, debian-buildessential.hpi, `console=ttyS0,38400`, `RTC_FIXED_DATE 2027-01-01` | `login:` (getty on ttyS0 added in /etc/inittab of the frozen disk) | 109 (`trace_linux.txt`) | 31 s |

ref6 was recorded from the code that passed ref5, and differs from ref5 on `h=` only (`diff` of the two files without the `h=` field is empty). Rules for a reference: frozen copies of the disks (loaded in RAM, never written; shut down cleanly before copying), a `DUMP_CONSOLE` in `~/MVME/Ref/*.console` to check the boot, CPUFREQ ≤ 30 MHz when 147Bug 2.43+ runs, a CPUFREQ high enough for the guest's own time-outs (the Linux reference at 25 MHz hit the udev varlink ping time-out), `RTC_FIXED_DATE` when the disk holds files dated after RTC_FIXED. Not yet integrated: test68k (guest program, `~/MVME/Ref/test68k_v4.c`, planned as a scripted NetBSD reference on a separate frozen disk) and the FPU unit tests.

## 3. NetBSD guest: console

Console = zstty0 (`constty`), wired to SERIAL_A.

- **Hardware flow control is mandatory.** Without `crtscts`, large pastes lose characters and syslog reports `zstty0: N ibuf floods`. In `/etc/ttys`:
  `console "/usr/libexec/getty std.76800" vt100 on secure rtscts`
  (or `stty crtscts` in `/root/.profile`). Note the spelling: `crtscts` for stty, `rtscts` in /etc/ttys.
- **Enlarge the tty output queue.** The default queue is 1024 bytes and its high-water mark is capped by the queue size: a line longer than ~1 KB blocks the writing process until the console drains. In `/etc/sysctl.conf`:
  `kern.tty.qsize=16384`
  Takes effect after a reboot, including on the console (`stty -a` then shows `queue = 16384`).
  Effect on `time make depend` (GENERIC, output on the console): 2026 s → **1199 s**, against 1175 s with output redirected to a file.
- `TERM=vt100` (SDL terminal, and `screen` on the pty since s20; `xterm` gives colours and function keys under `screen`). Set `stty rows 30 columns 120` to match the client window.
- **pty and control characters (fixed in s20, validated 2026-11-27):** bytes written on the master side of a pty go through the input processing of the slave line discipline, and `screen` leaves `iexten` set (`stty -f <slave> -a` showed `iexten`, `discard = ^O`). macOS then swallowed ^O (VDISCARD), which curses uses as SI with TERM=vt100 and TERM=screen: sysinst showed lowercase letters as line-drawing characters. pty.c now clears IEXTEN, FLUSHO and IXON through the master side before writing ^O, ^V, ^S or ^Q; `stty -f <slave> -a` then shows `-iexten` and sysinst displays correctly with TERM=vt100.
- The speed programmed by the guest (`std.76800`) only matters for the queue thresholds; the real rate is `SERIAL_BAUD`.
- **DDB:** compiled in the O2S kernel; the ABORT button (NMI, level 7) enters ddb on the console, `c` continues (validated 2026-11-27). It does not conflict with the emulator debugger (F10), which never patches guest memory.

## 4. NetBSD guest: system

- **Clock:** NetBSD expects the MK48T02 in UTC (the emulator writes it with `gmtime_r`). Set the zone with `ln -sf /usr/share/zoneinfo/Europe/Paris /etc/localtime`.
- **procfs:** the module in `/stand/mvme68k/11.1/modules` does not load with a custom kernel (mount fails with `Operation not supported by device`). Add `file-system PROCFS` to the kernel config, then `config`, `make depend`, `make`, and copy the kernel under the name 147Bug boots (`netbsd-O2S` here). After boot, `modload` is refused because securelevel is 1.
- **File systems:** `log,noatime` in `/etc/fstab` (WAPBL: fast recovery after RESET, fewer writes during builds).
- **Entropy:** seed once (see entropy(7)); it is then saved in `/var/db/entropy-file` and reloaded at each boot. Regenerate the ssh keys once: `/etc/rc.d/sshd keyregen`.
- **Services:** disable what is not used in `/etc/rc.conf` (`dhcpcd`, `inetd`, `cron`, `ntpd`); CLOCK 1 replaces ntpd. Keep `sshd` if the network is used (see section 5).
- **Kernel calibration:** the kernel measures the CPU at boot (e.g. "630 MHz, delay_divisor 13" in turbo). This is safe: when emulation is slower, `DELAY()` gets longer, never shorter.
- **CD-ROM:** `mount_cd9660 /dev/cd0a /mnt`. The "RRIP without PX field?" message is harmless. Check the size with `disklabel cd0` (total sectors = image size / 2048).

## 5. Network (libslirp)

- Guest network 10.0.2.0/24, gateway and host 10.0.2.2, DNS 10.0.2.3, guest 10.0.2.15 (DHCP).
- Host-to-guest forwarding: config lines `NET_HOSTFWD_TCP` / `NET_HOSTFWD_UDP` (s53; defaults in net.h), e.g. host 2222 -> guest 22: `ssh -p 2222 user@localhost`, `scp -P 2222 file user@localhost:dest`. The engine starts after the configuration is read (main.c, no longer in Io_Init); a change made by Load Config or in the UI waits for the next start (stderr: "NET settings changed: applied at the next start").
- Running next to QEMU (user-mode network) on the same Mac: no conflict, each process has its own private slirp network, both guests may use 10.0.2.15. The two guests cannot reach each other directly (slirp is a NAT to the host, not a shared wire); they talk through the host forwards: the MVME guest connects to 10.0.2.2:<port forwarded by QEMU>, the QEMU guest to 10.0.2.2:2323 etc. The host ports of the two emulators must differ. A shared Ethernet segment would need another engine (e.g. UDP multicast compatible with QEMU `-netdev socket,mcast=`), not done.
- Validated 2026-11-27: ssh and scp from the Mac, ftp from the guest to ftp.netbsd.org at ~400 KB/s.

### X11 display on the Mac (XQuartz, plain TCP, validated 2026-11-27)

Chosen solution: direct X11 over TCP, no ssh encryption (lighter for the emulated 68030; comfortable in turbo).

1. Guest: install the X sets (with sysinst from the CD-ROM, or `tar -xzpf xbase.tgz -C /` etc.).
2. Mac, once: let XQuartz listen on TCP, then restart XQuartz:
   `defaults write org.xquartz.X11 nolisten_tcp -bool false`
3. Mac, in an XQuartz xterm: allow the connections. `xhost +` was used; `xhost +localhost` should be enough and safer, because slirp opens the guest's connections from the Mac itself (to check).
4. Guest: `export DISPLAY=10.0.2.2:0` (10.0.2.2 = the Mac seen through slirp), e.g. in `~/.profile`, then `xterm &`.

### X11 display on a Linux host (validated 2026-12-01)

- **Plain X server (Xorg)**: same principle as XQuartz (TCP listening enabled, `xhost`), `DISPLAY=10.0.2.2:0` in the guest.
- **Wayland desktop (Ubuntu 24.04, GNOME 46, Xwayland)**: two obstacles.
  1. Xwayland refuses clients of the other byte order (the 68030 is big-endian): `Prohibited client endianess, see the Xserver man page`. Allow them once, then log out and back in (Xwayland restarts):
     `gsettings set org.gnome.mutter.wayland xwayland-allow-byteswapped-clients true`
     (check with `gsettings list-keys org.gnome.mutter.wayland`). ssh -X/-Y does not avoid this: the bytes are relayed unchanged.
  2. Xwayland does not listen on TCP. Relay port 6000 of the loopback to its Unix socket (slirp delivers the guest's connections to 10.0.2.2 on the host loopback, so the port is not exposed to the network):
     ```
     echo $DISPLAY                     # :0 -> /tmp/.X11-unix/X0
     xhost +SI:localuser:$(whoami)     # local connections of this user
     socat TCP-LISTEN:6000,bind=127.0.0.1,reuseaddr,fork UNIX-CONNECT:/tmp/.X11-unix/X0
     ```
  Guest: `export DISPLAY=10.0.2.2:0`, `xterm &`.
- Alternative without changing the session: nested server `Xephyr :1 -listen tcp -ac +byteswappedclients -screen 1280x800 &`, guest `DISPLAY=10.0.2.2:1` (no socat; `-ac` disables access control, keep the firewall on).

Notes:
- `xhost +` accepts X clients from any host that can reach port 6000 of the Mac: keep the Mac firewall on, or use `xhost +localhost`.
- The `xhost` setting is lost when XQuartz quits.
- Alternative with encryption (heavier): `X11Forwarding yes` in the guest's `/etc/ssh/sshd_config`, then `ssh -X -p 2222 user@localhost` from the Mac (needs `xauth` on the guest).

## 6. Known pitfalls

| Symptom | Cause | Fix |
|---|---|---|
| Lost characters on paste, `ibuf floods` | No hardware flow control | `crtscts` / `rtscts` (section 3) |
| Long lines print slowly, long builds wait a lot | tty queue of 1024 bytes | `kern.tty.qsize=16384` |
| sysinst garbled (lowercase as line drawing) on the pty | (fixed in s20) ^O swallowed by the host pty (`iexten` set by screen) | pty.c clears IEXTEN/FLUSHO/IXON; before s20: `TERM=xterm` |
| Backspace moves the cursor back in the SDL window but the character stays (OS-9: error on the command line) | SDL sends ^H, the guest erases with DEL | `CTRLH 1` |
| Linux: `screen <link>` works once; after quitting (C-a k) it cannot reconnect, even on /dev/pts/N (EBUSY) | (fixed in s57) screen sets TIOCEXCL on the slave and leaves it; on Linux the flag survives the last close while the master is open, and only root can bypass it | pty.c replaces the pty when the client leaves (Linux only) and re-points the link: connect through the link |
| X client: `Can't open display 10.0.2.2:0` | XQuartz not listening on TCP, or access not granted | `nolisten_tcp false` + restart XQuartz, `xhost` (section 5) |
| TRACE_MODE: emulator stuck at 0.0 MHz, "Timers 160Khz = 0" | (fixed in s21) TRACE_CPUFREQ applied as 50 Hz instead of 50 MHz | `System.freq = TRACE_CPUFREQ * 1000000` |
| Date frozen at 2026-11-25 at every boot | `RTC_FIXED` or `TRACE_MODE` left defined | Comment it out in build_options.h |
| Guest reads always the same time (OS-9 `setime -s`) | (fixed in s44) MK48T02 registers not latched on the READ bit | io.c refreshes them on the R rising edge |
| Linux guest shows the year + 2 (2028) | Linux counts the MK48T02 year from 1970 | `RTC_BASE 1970` in the Linux config (s75) |
| Config file settings ignored (50 MHz, 32 MB, no pty) | `TRACE_MODE` left defined | Comment it out in build_options.h |
| Time off by the UTC offset | `localtime_r` in io.c | `gmtime_r` + /etc/localtime |
| `mount_procfs: Operation not supported by device` | Module not usable with the custom kernel | `file-system PROCFS` in the kernel |
| Same kernel version string after a rebuild | Kernel not reconfigured or not copied under the booted name | `config`, rebuild, copy to `netbsd-O2S` |
| Unpatched GENERIC 11.1: `bad kernel read/write access at 0x14` while zsc1 attaches | Kernel race (autoconfiguration at IPL 0: zshard_shared calls zsc_intr_hard for a half-attached zsc1 when the console TxIP arrives); timing dependent, seen on real hardware too | Upstream SPL fix (next NetBSD release) or PR port-mvme68k/61075; or `SERIAL_BAUD` 19200 or lower during the boot (s72) |
| `HALT state` after RESET under NetBSD | (fixed in s14) devices kept NetBSD's state | Io_Reset resets PCC, VMEchip, SCC |
| CD-ROM: `fhtovp: bread error 22`, end of the disc unreadable, `disklabel cd0` shows 131073 sectors | (fixed in s19) READ DISC INFORMATION (0x51) refused: NetBSD's cd(4) then uses a wrong size. Only the end of the image was affected (sets readable, `installation/` not) | READ DISC INFORMATION and READ TRACK INFORMATION (0x52) implemented in scsi_cdrom.c |
| Polled SCSI software hangs after a Select-and-Transfer, or reads truncated data (OS-9 hs booter) | (fixed in s46 / s47) ending 0x85 suppressed when IDI = 0; 12-byte look-ahead in polled mode | scsi.c, see os9-on-mvme147.md |
| 147Bug "CPU running at N MHz" ≠ CPUFREQ (about 1.32 x, modulo 100) | Loop timing of a real board (DRAM wait states, cache off) not modelled; two BCD digits | Harmless, display only; avoid CPUFREQ around 76-95 MHz (section 1) |
| 147Bug 2.43: RTC check fails, clock stopped (`CLK secs <- 88` with DEBUG_CLOCK) | Time-out of the RTC check counted in emulated time, RTC in host time: expires before one second above about 31 MHz | (fixed in s66) `BUG_FREQ_MAX` 25 MHz; otherwise CPUFREQ ≤ 30 MHz or 147Bug 2.42 |
| 147Bug 2.43: autoboot ends, NetBSD never starts, CPU loops at FF828C68 (BTST #7 on FFFE1021 and FFFE4000) | (fixed in s66d) the WD33C93 raised INT together with DBR; 2.43 tests INT first and never read the status / message bytes, so it waited for a reselection | Interrupt held until the received byte is read (scsi.c) |
| Serial 1-3 in the SDL window: backspace sends the cursor to the start of the line and prints `13CK`, cursor keys ignored or `29D`; fine on the pty and on Serial 0 | (fixed in s67) the SDL terminals of ports B-D were created as ADM terminals (kind 2, from the CP/M emulator): no CSI parsing, ADM cursor codes | main.c creates the four terminals as TERM_VT100 |
| Nothing at power-up, CPU halted at once | ROM_BANK1 missing or file not found (bank reads FF) | Check the `ROM bank 1` line on stderr |
| NetBSD: `le0` cannot allocate its buffers with 1 GB of VME RAM (RAML) | NetBSD guest limit: the LANCE buffers must sit below 16 MB in its driver (the 147 hardware can reach 64 MB through the VMEchip slave base address register). Not an emulator problem | Use a smaller RAML (256 MB works), or the kernel patch of netbsd-3gb-8k-patch.md (VME RAM on the default free list, 8 KB pages, up to 3 GB with the network) |
| 147Bug value in turbo different from normal mode | (fixed in s36) the measurement runs in RAM, turbo was only cut in the ROM | Turbo also off for supervisor PC below $8000 |
| Framebuffer: bus error / kernel fault on the VRAM, registers readable | VME accesses forbidden by the VMEchip (master_addr_mod 0x80): the VRAM follows the VME RAM rule (s59) | Enable VME master access in the guest |
| No keyboard at the 147Bug prompt after `shutdown -h now` (SDL and pty) | (fixed in s62) NetBSD drops DTR and RTS when it halts; the RTS flow control blocked the reception for 147Bug, which drives neither | RTS honoured only while DTR is asserted (serial.c) |
| SDL terminal prints `6;1H`, `24;1HK`… (top, vi) while screen on the pty is fine | The VT100 terminal received `ESC [ ? 2 l` and switched to VT52 mode (sender not identified yet) | `printf '\033<'` in that terminal; see framebuffer.md section 4 |
| startx shows nothing, no Xorg.0.log | `/usr/X11R7/bin/X` is Xvfb in the mvme68k release | Install the Em68030 Xorg (framebuffer.md 2.4) |
| ttyE0 console without keyboard after X exits | X opened `/dev/wskbd0` directly, which detaches it from the keyboard mux | `/dev/wskbd` (link to wsmux1) in xorg.conf; `wsmuxctl -f /dev/wsmux1 -a wskbd0` |
| Console slow (a third of SERIAL_BAUD), FTP about 150 KB/s, CPU about 20 MHz in turbo | (fixed in s72 / s73) the turbo idle rule paced the CPU at nominal speed between interrupts; at that speed NetBSD could not refill the one-byte SCC buffer within a character time | Serial and LANCE activity count as I/O wait (`io_wait`), like SCSI: `cat` of 60 KB at 115200 in 5.4 s, FTP from the Mac at 1.16 MiB/s (10 Mbit/s line) |
| Paste into vi loses characters, bells (^G) | NetBSD (imaxbel: tty input queue full) does not deassert RTS in that case (no RTS change seen during the paste); the emulator side is lossless (`cat > file` gets everything) | Paste with `cat > file`, then edit |
| Framebuffer window dims after ~3 s without activity | (fixed in s62) macOS dims a window not presented for a while | fb.c presents at every pass |
| Turbo at rest: guest clock ~10x too fast (`sleep 10` in 1 s, fast key repeat and cursor blink under Linux), 60-70 MHz shown with 0 % load | (fixed in s78) one unread character in an SCC receive FIFO (Linux has no SCC tty driver) kept `Serials_Busy` true: slices ran back to back, each producing at least one PCC tick | serial.c: an unread FIFO counts only with the receive interrupt enabled (WR1 mode != 00); system.c: in turbo the emulation waits when the guest clock is more than 1 ms ahead of real time |
| Framebuffer paste cut at about 1 600 characters (`paste truncated … (event FIFO full)`) | (fixed in s79) the whole clipboard was pushed into the 4096-entry EMKM FIFO at once | fb.c feeds the paste as the guest drains the FIFO (no size limit; Ctrl+Shift+V again cancels) |
| Emulator quits during a long network transfer (apt), `signal 13` | (fixed in s81) SIGPIPE: libslirp wrote to a socket closed by the peer | main.c ignores SIGPIPE |
| X11 (NetBSD or Linux): a large framebuffer paste into xterm freezes X (pointer stuck), then `UVM: pid … (X) … killed: out of swap` (NetBSD) | The X server queues the key events for the client without limit; xterm consumes about 400 characters/s | (fixed in s83) `PASTE_RATE` (default 100 characters/s) |
| Linux X11: paste of 8 characters or more lost (`SYN_DROPPED` in evtest) | evdev client buffer of 64 events overflowed by the 255 events read per poll | em68030input: `MAX_EVENTS_PER_POLL 32`, keyboard `hint_events_per_packet = 64` |
| Linux guest: kernel Oops in `__generic_copy_from_user` (apt) | (fixed in s76) the format B bus error frame stacked the next PC at +$02 instead of the PC of the faulted instruction; Linux looks up that PC in its exception table. NetBSD and OS-9 did not depend on it | cpu30_exc.c; see linux-on-mvme147.md |
| TRACE_MODE with LINUX_BOOT 1: 147Bug starts instead of Linux | (fixed in s84) the direct boot in System_Reset was under `#ifndef TRACE_MODE` | system.c |
| Linux reference: divergence at line 1 on `h=` only (same n, cyc, pc, sr, x) | (fixed in s84) linux.c filled BI_RNG_SEED from the host time: the kernel's registers differed at every run | fixed seed in TRACE_MODE |
| TRACE_MODE, 147Bug 2.50: "MK48T02 (RTC) not working properly", "CPU running at 0 MHz" | RTC check time-out calibrated for a real CPU speed, BUG_FREQ_MAX off in TRACE_MODE | CPUFREQ ≤ 30 MHz in the reference's configuration (section 1, 147Bug 2.43 note) |
| Linux reference: `unix_chkpwd: account root has password changed in future`, no login | RTC_FIXED date (2026-11-25) earlier than the last password change of the disk | `RTC_FIXED_DATE 2027-01-01` in the reference's configuration |
| Linux reference: "Failed to issue io.systemd.service.Ping() varlink call: Timer expired" while waiting for /dev | CPUFREQ 25 MHz: udevd too slow in guest time | CPUFREQ 200 MHz (147Bug does not run in direct boot) |

## 7. Reference timings (turbo)

| Workload | Time |
|---|---|
| `make kern_tc.o` (warm) | 26.0-26.9 s real, ~590 MHz, ~100 MIPS (26.04 s after s76, 26.88 s after s80) |
| `make depend` GENERIC, console, queue 1024 | 2026 s |
| `make depend` GENERIC, console, queue 16384 | 1199 s (865 user, 306 sys) |
| `make depend` GENERIC, output to a file | 1175 s |
| `make` GENERIC (queue 1024) | 6772 s |
| Normal mode, 200 MHz, `kern_tc.o` | 69 s, 33 MIPS (turbo ≈ 500 MHz equivalent) |
| `make depend` GENERIC, from an xterm displayed on the Mac (X11 over slirp), s51 | 1200.57 s (867.89 user, 308.98 sys) |
| `make` GENERIC, same xterm, s51 | 6088.22 s (5314.45 user, 743.41 sys) |
| `make -j8` GENERIC, NCPU 8 with one thread per CPU, prototype s97b, M4 Max (2026-12-24) | **1011.21 s** (6230.05 user, 677.65 sys) |
| Same, `make -j12`, NCPU 12 | **717.08 s** (6582.66 user, 711.25 sys); final version s98b: **715.63 s** (6588.75 user, 707.96 sys) |
| `make -j12` of the SMP kernel O2SFB.MP by itself, NCPU 12, s98b (2026-12-24) | 735.42 s (7314.64 user, 776.11 sys) |
| `dd` of the CD-ROM | ~2.9 MB/s |
| `cat` of a 60 KB file on the SDL console at 115200 (s72) | 5.4 s (before: 15-20 s) |
| FTP get from the Mac (pyftpdlib on 10.0.2.2), 5.9 MB (s73) | 1.16 MiB/s, the 10 Mbit/s of the LANCE (before: 148 KB/s) |
| gdb 15.1 with Python, full build (2026-12-08, patched kernel: network + 3 GB RAM, 8 KB pages) | ~17 h 45 (QEMU virt68k: ~2 h 15); resulting binary (160 MB) identical to the QEMU build |
| `tools/regress.sh`, the four references, Apple clang 21 (s84, 2026-12-22) | about 1 min 40 including the build; 61-71 MIPS unpaced with the trace hash |

The 2026-11-30 run (s51) shows no performance drift; the remote X display costs almost nothing, so the LANCE emulation is efficient.
