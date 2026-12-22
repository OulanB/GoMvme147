# Motorola System V/68 R3V7 on GoMvme147 (2026-12-15, s69)

System V/68 Release R3V7 (M68030 version 911111, BOS FE03.70) installed from a tape image and booted from the SCSI disk. Validated by the author on 2026-12-15: tape boot, BOS installation (disk format, root and usr file systems), disk boot to `Console Login:` with 64 MB of RAM.

## How SysV/68 drives the hardware
- SysV/68 does not program the WD33C93 itself: its disk and tape drivers call the **147Bug SCSI firmware** (MVME147FW) through the BBRAM entry points (FUNNEL command entry, interrupt entry…). The firmware code is in the 147Bug ROM, so the SCSI behaviour depends on the emulated disk / tape answering like the real drives the firmware was written for.
- Console messages `Command Byte: xx  Status Byte 1: yy` come from dinit and report a firmware packet: xx = firmware function ($78 new attach, $10 format…), yy = firmware status ($15 script mismatch, $0B command error, $2x = sense key x of a CHECK CONDITION, e.g. $25 ILLEGAL REQUEST). Reference: MVME147 SCSI Firmware User's Manual (MVME147FW/D), chapter 3 (packet return status) and appendix A (attach / format sequences).
- Disk type chosen at install: `m147cdcIV` (Seagate/CDC WREN IV 94171, 300 MB). The firmware treats it as a synchronous CCS disk. Reference for the emulated answers: WREN IV 94171-344 product specification 77765338-A (1988).

## Emulator changes (s69)
| File | Change | Why |
|---|---|---|
| scsi_disk.c | MODE SENSE page 38h (Seagate / CDC cache control, 14 bytes, WREN IV defaults: cache off, prefetch threshold FF, max prefetch 34h) | asked by the firmware attach; was CHECK CONDITION ILLEGAL REQUEST (dinit status $25) |
| scsi_disk.c | MODE SELECT takes its parameter list in DATA OUT (then ignores it) | the target went straight to STATUS while the host had programmed the transfer of the list |
| scsi_disk.c | Extended message after IDENTIFY answered: SDTR -> SDTR reply with offset 0 (asynchronous), other extended messages -> MESSAGE REJECT | the firmware sends IDENTIFY + SDTR (01 03 01 32 04) on the first attach of a synchronous CCS disk; without a MESSAGE IN answer it reports $15 "script mismatch" |
| scsi_disk.c | MODE SENSE with PC = 1 returns the changeable-values mask (WREN IV: page 1 flags and retry count, page 3 tracks per zone / alternate sectors per zone / alternate tracks per volume, page 38h CE; everything else 0) | before a format the firmware writes the packet values through this mask; current values returned as a mask made a value "not fit": dinit status $0B, "format error" |
| scsi_disk.c | Page 3 current values: tracks per zone 1 (was cylinders x heads), interleave 1 (was 0) | WREN IV defaults; not used by NetBSD |
| scsi_disk.c | FORMAT UNIT with FMTDATA takes the 4-byte defect list header in DATA OUT (a following list is not supported); the image is not erased | format sequence of the firmware |
| bus.c | (author) write to an unpopulated address below FF800000 raises a bus error, like the read already did | SysV/68 sizes memory with writes: without the bus error it found memory that does not exist |
| scsi.c / scsi.h | `SCSI_DBG` traces start at the first selection of `SCSI_DEBUG_TARGET` (0 = hard disk), `do_debug` flag | the tape load before the disk format took far too long with stderr traces |

## Notes
- Disk image (user, 2026-12-15): 342614016 bytes = 1549 cylinders x 9 heads x 48 sectors x 512 bytes, the 330 MB of a WREN IV formatted with 512-byte sectors and no spares (`disk_geom[]`; the first install used 312311808 bytes, 48 x 1412 x 9). An image with 1549 cylinders answers INQUIRY as the real drive (spec table 14.1.1-8): vendor `CDC     `, product `94171-9         ` (byte 22 = number of heads), revision `1.00`, response data format 1 (CCS), additional length 31, byte 5 = 12h. Other disks answer `SEAGATE ` / `ST225N          ` (left-justified, padded with spaces). The slice table of the installer (597 699 blocks) is in 512-byte sectors; "1 Kbyte logical blocks" is the file system block size, not the sector size.
- The format step does not erase the image; mkfs rewrites what is needed.
- Boot output: `VME Disk IPL Version 52.2`, `Real mem = 67108864`, fsck of /dev/root and /dev/usr, `Console Login:`. First login: `setup`.
- Stopping the system: as root, `shutdown -y -g0 -i0` (System V R3: `-y` no confirmation, `-g` grace period in seconds, `-i0` firmware state), then reset or quit once the system says it can be powered off.

## Console
The R3 defaults are teletype ones: erase `#`, kill `@`, intr DEL, so the Backspace key (DEL with CTRLH 1 or on the pty) interrupts the line. In `/.profile` (and each user's .profile) set `CERASE="^?"`, `CKILL="^U"`, `CINTR="^C"` (the `normal` function of TermFuncs passes them to stty). For the current session: `stty intr '^C'` then `stty erase '^?' kill '^U'`. `sh` has no line editing: arrow keys only work in programs such as vi.

## Checks
- NetBSD 11.1 with the s69 scsi_disk.c and bus.c: boots, `make kern_tc.o` OK (validated by the author, 2026-12-15).
- OS-9 with the s69 files: hard disk boot, network (ftp to ftp.netbsd.org) OK (validated by the author, 2026-12-15).

## To check
- TRACE_MODE hash (the bus.c write fault and page 3 values may change it).
- Network (`netspec "tcpip" not set up`): SysV/68 networking on the LANCE not tried yet.
