# OS-9/68K on GoMvme147 (2026-11-30, s39-s53)

OS-9/68K V3.2 (os9_68k_sdk_v12, PORTS/MVME147) runs from the secondary ROM bank, with 147Bug kept in the primary bank. Validated: RomBug, NVRAM reconfiguration, ROM bootfile (lr), boot from the SCSI hard disk (hs) with a custom bootfile, shell, tick timer, RTC, RAM disk, RBF, SCSI hard disks h0 (512-byte sectors) and h1 (256-byte sector RBF image), LANCE network through slirp (ftp, DNS, telnetd, ftpd), SDK commands and SYS files on h0, network started by SYS/startup at boot, translated error messages.

## ROM image
- `PORTS/MVME147/CMDS/BOOTOBJS/ROMBUG/rombugger` (1 MB) = `booters` (128 KB: RomBug + boot drivers) + `bootfile` (896 KB: ROM bootfile, padded `BOOTFILES/rom.bf`). `NOBUG/rommer` is the variant that replaces 147Bug in the primary bank (not used).
- Secondary ROM bank of the 147: FFA00000-FFBFFFFF (not FFFA0000). RomBug entry: `G FFA00416`; ROMboot direct address FFA00400. ROM bootfile at FFA20000.
- Since s51 the file is loaded directly: `ROM_BANK2 <path>/ROMBUG/rombugger` in the OS-9 config (`ROM bank 2 (FFA00000): …, 1048576 bytes loaded` on stderr). Before s51 it was compiled in from Roms/os9_rombugger.h (`xxd -i`) and selected with `ROM2 OS9`.
- Sources of the boot menu and `rc` dialogue: `PORTS/MVME147/ROM_CBOOT/syscon.c`, `reconfig.c` (booter table; the line editing `rc_int`, `rc_btlist` and the SCSI polled driver `boot33c93` are in libraries, no source).

## Emulator changes
- s39 bus.c / system.c / system.h (replaced in s51): config line `ROM2 VXWORKS|OS9|NONE` (default VXWORKS = Roms/vxbbe2.h, the previous behaviour; forced to VXWORKS in TRACE_MODE; saved by Save Config). Slot 2 added to GetPtrMEM30NOMMU / ReadPtrMEM30NOMMU / RomPtrMEM30NOMMU (page cache, debugger).
- s40 vmechip.c / system.c / system.h: VMEchip SRESET (system controller register $2001 bit 1) now resets the board: `System.sysreset_req`, then after the current 1 ms slice Io_Reset() + System_Reset() (like the RESET switch, no power-up test, RAM and BRAM kept). Used by 147Bug RESET and by RomBug on its first start (NVRAM initialisation).
- s41 io.c / system.c / system.h: config line `RTC_BASE 1968|1900`, year base of the MK48T02 year register. 1968 (default) = NetBSD/mvme68k (2026 -> 58); 1900 = OS-9 (2026 -> 26, 00-69 read as 20xx). Forced to 1968 in TRACE_MODE.
- s42 ea30.h: "go to MSP stack" message removed (OS-9 uses the master stack, NetBSD does not).
- s43 net.h / net.c: `NET_SLIRP_EMU` (on by default) sets `cfg.enable_emu = true`: slirp rewrites the FTP PORT command, so active FTP works through the NAT (OS-9 ftp has no passive mode; `sendport` must stay on). Only for connections to port 21.
- s44 io.c: MK48T02 READ bit. The visible clock registers were refreshed lazily (on reads) and only while R (bit 6 of $7F8) is clear; OS-9 rtclock and NetBSD set R before every read and kept reading a stale time. Fix: on the R rising edge the registers are refreshed first, then frozen. Changed the reference trace (register hash only): reference regenerated.
- s45 build_options.h / system.c: `CONFIG_FILE_DEFAULT` (here `~/MVME/mvme147_OS9.config`) and `CONFIG_FILE_FALLBACK` (`./mvme147.config`). debugger.c: `hist save [file]` writes the instruction history as text (default `~/MVME/dbg_history.txt`; `hist on` first). (The s45 CTRLH change on pty input was reverted in s48.)
- s46 scsi.c: Select-and-Transfer ending disconnect. Datasheet: with EDI reset, 0x16 comes after Command Complete and "an additional interrupt will then occur when the SCSI bus goes to the Bus Free state" (0x85); with EDI set, 0x16 is deferred to the disconnect. IDI only gates the intermediate disconnect (Disconnect message, Command Phase 0x43). The emulator suppressed every 0x85 when IDI was reset: the RomBug hs booter (CONTROL = 00) waited forever after START UNIT. Now the IDI rule is applied when the intermediate disconnect is queued, and the ending 0x85 is always given when EDI is reset. NetBSD (EDI and IDI set) unchanged: reference trace conforming.
- s47 scsi.c: polled Select-and-Transfer receive (CONTROL.DM = 00): the chip acknowledges the next REQ (data, status, message) only when the host has read the previous byte from the Data register. With the 12-byte look-ahead, READ CAPACITY completed (0x16 pending) before the booter's polling loop had read the data; it took only the first byte, block size 0, divide-by-zero exception (vector $14) in the booter. NetBSD (DMA) unchanged: reference trace conforming.
- s48 terminal.c: the pty input is passed unchanged again (s45 swap reverted). CTRLH only concerns the SDL keyboard, whose Backspace key gives ^H: `CTRLH 1` turns it into DEL. With s45 + CTRLH 1 the pty was fine but the SDL window moved the cursor back without erasing.
- s49 scsi_disk.c: `scsi_disk_rbf_sector_size()`, called after loading an image (loadMmap and loadCopy). An image of 512-byte-block geometry whose LSN0 has DD_SYNC "Cruz" at $60 and DD_LSNSize = 256 at $68 is presented with 256-byte blocks (bytes_per_sector 256, nsectors and totalsectors doubled). rbvccs compares the READ CAPACITY block size with the descriptor sector size: without this, `dir /h1` gave #000:176 E$SectSize. Images formatted by OS-9 with 512-byte sectors (h0) and NetBSD images are not affected.
- s50 vmechip.h / vmechip.c: VMEchip register traces under `DEBUG_VMECHIP` (off). RomBug and OS-9 access the VMEchip often and flooded stderr.
- s51 bus.c / bus.h / system.c / system.h / main.c / build_options.h: ROM banks loaded from files. Config lines `ROM_BANK1` (FF800000-FF9FFFFF) and `ROM_BANK2` (FFA00000-FFBFFFFF): 2 MB buffer filled with FF, file loaded up to 2 MB; no line = empty bank reading FF; one stderr line per bank. The Roms/*.h ROM includes and `ROM2` are gone. Banks reloaded by System_Restart when their file changes (Load Config). TRACE_MODE: optional `TRACE_ROM_BANK1/2`.
- s53 net.c / net.h / ui.c / ui.h / main.c / io.c / system.c / debugger.c / bus.c: config lines `NET_SLIRP_HOSTNAME`, `NET_HOSTFWD_TCP`, `NET_HOSTFWD_UDP` (the guest address 10.0.2.15 stays fixed in net.h: it must match `ndbmod interface add` in SYS/startup); configuration UI reorganised by kind of setting, every config keyword except BRAM (see configuration-guide.md 1.1). The OS-9 config sets `RTC_BASE 1900` and the RomBug file in the Firmware window.

## Configuration (separate config file for OS-9)
- `ROM_BANK1 …/bug242_147.bin`, `ROM_BANK2 …/ROMBUG/rombugger`, `RTC_BASE 1900`, 147Bug autoboot off (`NOAB`) or ROMboot on (`RB`: R, N, FFA00400; 147Bug then prints "Searching for ROM Boot" and runs G FFA00416 itself).
- `CTRLH 1` (since s48): the SDL Backspace key then sends DEL, like the Mac terminal on the pty. DEL is what the RomBug `rc` dialogue erases with (it does not accept ^H) and what the OS-9 term descriptor uses after the patch (`bsp=7F`). Before s48 the advice was CTRLH 0; that only worked on the pty.
- LUN0 = an image of its own for OS-9 (here NetBSD2GO_OS9.hpi, 1992294400 bytes): check the `[SD] want to load` line before formatting.
- LUN1 = osk-freeware.dd (https://github.com/peacedudes/osk-freeware, 524288000 bytes, RBF with 256-byte sectors, 422 MB). Its size must be in the scsi_disk.c size tables with 512-byte geometry; s49 switches it to 256-byte blocks (`[SD] OS-9 RBF image with 256-byte sectors` on stderr).
- Keep a config file of its own: Save Config writes the BRAM, and the OS-9 NVRAM area (FFFE0000-FFFE00FF, with a checksum) would change the BRAM of the trace configuration.
- First start: RomBug resets the board once (SYSRESET), then "NVRAM was found corrupted - reconfiguration is forced": answer yes, board memory 0x02000000 (32 MB on-board), board ID 15, VME interrupt levels: Enter (default), booter priority list (booter numbers in the order of `reconfig.c`, e.g. 5 = lr, 3 = hs: list 53 gives a menu with lr, hs, rc, q).
- Boot: `RomBug: g`, then `lr` (ROM bootfile) or `hs` (bootfile on h0) in the boot menu.
- The disk image is only written when saved by hand in the emulator: save it before quitting or a hard reset. OS-9 RBF has no delayed write cache (no sync command): data is on disk when the file is closed.

## Bootable h0 (validated 2026-11-29)
- The SDK `BOOTFILES/h0.bf` (204 KB) has no SPF network modules, and its `dd` is the RAM disk descriptor (144 bytes, like dd_r0; VCCS/dd_h0 is 152 bytes).
- Network modules saved from the ROM bootfile in memory (lr boot): `makdir /h0/MODS; chd /h0/MODS; save sysmbuf pkman pkdvr pk pks spf spf_rx spip ip0 sptcp tcp0 spudp udp0 spraw raw0 spenet enet netdb inetdb sp147 sple0` (save stops at the first error: check `dir /h0/MODS`).
- `os9gen -e -b=512 /h0fmt <modules>` writes OS9Boot. `-b=` (KB) enlarges the buffer (default too small: "boot buffer overflowed"); `-e` is required above 64 KB; the raw device must be `/h0fmt`: `/h0` is format protected (#000:255 E$Format at the close of the raw path, TempBoot left behind).
- `hs` then prints "A valid OS-9 bootfile was found" and sysgo runs `SYS/startup` from the boot device (not `/h0/startup`).

### Custom bootfile (validated 2026-11-29)
- Modules collected one per file in `/h0/BOOT` (`save` from memory, or copied from `CMDS/BOOTOBJS`), listed in `/h0/BOOT/bootlist`: kernel, init, tk147, rtclock, sc147, scp147 and descriptors, the patched `term`, ram/r0, scsi147, rbvccs, `dd_h0` (VCCS/dd_h0: /dd = h0), h0, h0fmt, h1, h1fmt, sysgo (`/OS9/68000/CMDS/BOOTOBJS/sysgo`), mshell, csl, utilities, then the 21 network modules of /h0/MODS.
- `os9gen -e -b=512 -z=/h0/BOOT/bootlist /h0fmt` (from `/h0/BOOT`, or with full paths in bootlist).
- term patch: `moded -d/h0/SYS/moded.fields`, then edit the term module (backspace char `bsp` = $7F, page pause off), write it out, and `fixmod -u term` to update the CRC (otherwise "bad CRC" at boot and the module is ignored). `ident term` must show a good CRC.
- With /dd = h0, `/dd/SYS/errmsg` is found: shell `-e` (or `printerr`) prints error texts instead of numbers.

## Guest notes
- Sysgo (lr boot): "can't chx to 'CMDS'", "can't open 'SYS/startup'": normal, /dd = RAM disk r0 is empty at boot. Commands on h0 give #000:216 until `chx /h0/CMDS`.
- Modules in the ROM bootfile (mdir): kernel, tk147, rtclock, sc147, scp147, ram/r0, scsi147, rbvccs/h0/h0fmt, mshell, usual utilities (no copy, no editor, no os9gen), SoftStax (spf, spip, sptcp, spudp, sp147, sple0, ipstart, ndbmod, netstat, ftp, ftpd, telnet, telnetd). `datfffe4000` appears after the first SCSI access: static storage of the SCSI driver.
- Terminal: with the patched term descriptor, backspace (DEL) and no page pause work from boot on the console. Without the patch: `tmode bsp=7f nopause` on the current path (tmode fails in a script: stdin is the file); `xmode /term bsp=7f nopause` only changes paths opened later.
- ESC (0x1B) is the SCF end-of-file character: arrow keys or Esc make the login shell print `Use "logout" to logout.`
- umacs needs `setenv TERM vt100` (and /h0/SYS/termcap). setenv in startup does not reach the console mshell: type it, or use login/tsmon with a .login file.
- termcap vt100 entry (SYS/termcap), checked against the emulator's ANSI terminal: coherent (cm, cl, ce, cd, cs, sr, sc/rc, so/se, us/ue, am, xn; cursor keys `\EOA`… after `ks=\E[?1h\E=`). Points to adjust: `kb=^H` should be `kb=\177` (backspace sends DEL); `li#24` and `is=\E[1;24r\E[24;1H` assume 24 lines (match the window or edit li and the scroll region); `rf=/usr/lib/tabset/vt100` does not exist on OS-9 (ignored); padding values are harmless.
- Commands: `list` displays a text file (no type / cat); `pd` prints the data directory (no pwd; `pd -x` for the execution directory).
- osk-freeware on h1: one file name contains a hyphen (`uucp-blars`), invalid for RBF (#000:235 E$BPNam): an image problem, not the emulator.
- Large pastes through the pty lose characters: sc147 uses XON/XOFF and the emulator does not hold the input on XOFF. Workaround: XON/XOFF handled by screen (`Ctrl-A f`, `screen -f`, or `defflow on` in ~/.screenrc).
- Debugger: unload or switch off the NetBSD symbols (`sym off`) under OS-9, the names are meaningless. An idle OS-9 shows `STOP #$3000` woken by the tick interrupt (vector offset $120).

## SCSI hard disks
- The h0 / h0fmt descriptors (SCSI ID 0, driver rbvccs) work with the emulated WD33C93: `format /h0fmt` (512-byte sectors, 3891200 sectors), then `free /h0`: 1899.92 MB free. Options: `-nv` skips the verify pass, `-r` no confirmation, `-v=<name>` volume name.
- h1 / h1fmt (SCSI ID 1): descriptor sector size 0 (= from the device), so READ CAPACITY decides; with s49 the 256-byte RBF image is read directly. Never format h1 (osk-freeware contents to keep).
- `save` writes modules from memory into files of the current data directory. #000:218 = file already exists; #000:221 = module not found.
- The RomBug hs booter drives the WD33C93 in polled mode (CONTROL = 00): Reset, Select-and-Transfer START UNIT (1B), READ CAPACITY (25), then reads. See s46 / s47.

## Populating h0 from the Mac (FTP)
- Mac side: an FTP server on port 21. pyftpdlib does not expand wildcards in NLST (`mget *` gives 550): use `mget .`. Anonymous login: user `anonymous`.
- OS-9 ftp client options (`status`): `binary`, `prompt` (off), `overwrite` (off by default), recursion toggle, `sendport` (keep on).
- `/h0/CMDS` = SDK 68000 CMDS, then 68020 CMDS with overwrite; attributes arrive as `--e--ewr`. `/h0/SYS` = SDK SYS (errmsg, termcap, motd, password, moded.fields, umacs.hlp, startup examples, startspf, startspf.ndbmod).
- SDK text files have CR LF line ends; OS-9 uses CR only. Convert on the Mac before a binary transfer: `perl -pe 's/\r?\n/\r/' in > out`. Do not use FTP ascii mode.

## Network (slirp) and SYS/startup
Working /h0/SYS/startup (run by sysgo at an hs boot; with an lr boot run it by hand):
```
-t -np
chd /h0
chx /h0/CMDS
setime -s                          ;* battery-backed clock (MK48T02)
-nx
xmode /term bsp=7f nopause         ;* redundant with the patched term
-x
-nx
mbinstall                          ;* "already installed" with the h0 bootfile: harmless
-x
-nx
ndbmod create inetdb3 11 400 0 160 0 0 0 100 0 400 65 256
-x
ndbmod interface add enet0 address 10.0.2.15 netmask 255.255.255.0 binding /sple0/enet
ndbmod hostname mvme147
ndbmod host add 10.0.2.15 mvme147
ndbmod host add 10.0.2.2 mac
ndbmod route add Default 10.0.2.2
ipstart
ndbmod resolve local server 10.0.2.3
telnetd -f=mshell <>>>/nil &
ftpd -u <>>>/nil &
list SYS/motd
```
- Shell options (`-nx`, `-x`) on a line of their own.
- Based on SYS/startspf.ndbmod (database built with ndbmod at each boot, no inetdb file on disk).
- Order matters: `ndbmod resolve` after `ipstart`. With the DNS server declared before the stack is started, `ndbmod host add` for a name not known locally hangs.
- The ROM `inetdb` has no interface, route or hostname, and no room for them (#000:248 E$Full); only inetdb2-4 can be created (#000:231).
- `idbdump -m` dumps only `inetdb`. Without DNS configured, use `netstat -in`.
- Validated: ftp to ftp.NetBSD.org and to the Mac (10.0.2.2), name resolution through slirp DNS 10.0.2.3, telnetd through the host forward 2323 -> 23 (`NET_HOSTFWD_TCP 2323:23,2222:22`).

## Next steps
- login/tsmon with SYS/password and a .login (TERM=vt100).
- termcap: `kb=\177`, li to the window size.
- XON/XOFF on pty input (large pastes).
