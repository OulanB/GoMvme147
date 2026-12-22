# Linux/m68k on the emulated MVME147 (C1)

Status (2026-12-20, s74-s83, kernel patch 4): mainline Linux 7.4.0-rc7 boots a Debian m68k (debian-ports, sid)
root on sda (build steps: section "Building everything from scratch", updated 2026-12-20 with patch 4, the
framebuffer drivers and the full kernel config) with sysvinit, ssh login from the Mac; 2 GB of RAM (up to 3 GB), SCSI (wd33c93),
LANCE (eth0), m48t59 RTC with `RTC_BASE 1970`, framebuffer console and X11 (twm, xterm), the four SCC
serial ports as ttyS0-3 (kernel patch 4, pmac_zilog). Earlier stage: BusyBox initramfs (kept below).

## Emulator side: the `linux` debugger command (s74)

**Since s82 the settings are config file lines and a "Linux" UI window** (configuration-guide.md,
sections 1 and 1.1): `LINUX_BOOT 0/1` (replaces `LINUX_DIRECT`), `LINUX_KERNEL`, `LINUX_INITRD`
(`none`), `LINUX_CMDLINE` (rest of the line), `LINUX_MEM_MAX` (MB, 0 = all, 3 GB max). The
build_options.h defines below only give the defaults of KERNEL / INITRD / CMDLINE; LINUX_BOOT,
LINUX_DIRECT and LINUX_MEM_MAX are gone and linux.c is always compiled. "Boot now" in the Linux window
starts Linux once from any config (e.g. a NetBSD one). The s74-s80 text below is kept as history.

Files: `linux.c`, `linux.h` (new, add to the Xcode project), `debugger.c`, `build_options.h`.

```c
// #define LINUX_BOOT
#define LINUX_KERNEL   "~/MVME/Linux/vmlinux"            // uncompressed ELF (not vmlinux.gz)
#define LINUX_INITRD   "~/MVME/Linux/initramfs.cpio.gz"  // "" : none
#define LINUX_CMDLINE  "earlyprintk keep_bootcon lpj=48640"
// #define LINUX_MEM_MAX 0x10000000                      // optional: less memory than the RAM
```

Use: at the `147-Bug>` prompt, stop the emulation in the debugger and type `linux`; it prints
`G <relay>` to type at the prompt. `linux go` jumps directly.

Direct boot (s80, validated 2026-12-17): `#define LINUX_DIRECT` (with `LINUX_BOOT`). At every reset
(start of the emulator, UI RESET, SYSRESET) `System_Reset` calls `Linux_DirectBoot()` after the CPU
reset: it sets what 147Bug would have left and Linux needs (PCC interrupt vector base $40: the
MVME147 IRQ numbers assume it, reset value 0; SCC channel A WR4 44, WR3 C1, WR5 EA, WR1 00 for the
early console), stages Linux as `linux` does and sets the PC on the relay: 147Bug never runs.
VME master access is already allowed after reset (master_addr_mod 0), the LANCE address is in the
BBRAM. Failure (file missing...): message on stderr, 147Bug starts. Not in TRACE_MODE before s84 (since s84 it is, for the Linux regression reference). stderr:
`linux: kernel built for MVME147 (bootinfo version 00020000)` ... `linux: direct boot (no 147Bug),
relay at ...`; console: `ABCGHIJK` then `Linux version` without the Motorola banner.
Also s80: `System.linuxRunning` (set when Linux is staged, cleared by every reset) disables the
"supervisor PC below $8000 = 147Bug" rule (turbo off, BUG_FREQ_MAX), which also hit the Linux
kernel text ($1000-$8000). The bootinfo header is searched from the start of the image to the ELF
entry (7.4: header at $1000 = start of .text, entry $2000).

What it does (mimics vmelilo):
- 147Bug keeps its work area and stacks in low RAM (stacks around $5000-$6000, free from $8000),
  where the kernel must run (link address: first PT_LOAD at 0, `_stext` = entry = $2000).
  So everything is staged high in RAM; nothing below $8000 is touched before `G`.
- Layout from the top: initrd (8 KB aligned) / staged image (kernel PT_LOADs, bss zeroed,
  bootinfo at `_end`) / 48-byte 68k relay.
- Relay: `move #$2700,sr`; CACR = $0808 (clear + off); long-word copy of the image to its link
  address (forward, dst < src); SP = kernel start (or the relay if the kernel starts below $800);
  `jmp entry`.
- Bootinfo: MACHTYPE 6 (MVME147), CPU_68030, FPU_68881/68882 from the config (none without FPU),
  MMU_68030, BI_VME_TYPE $0147, MEMCHUNK {0, min(ramMax, LINUX_MEM_MAX if defined, 3 GB)} rounded down to 1 MB, RAMDISK, COMMAND_LINE
  (256 max), RNG_SEED (32 bytes), BI_LAST (size 4).
- Checks: refuses if the MMU is on (TC.E), warns if PC is not in 147Bug, warns if MACH_MVME147
  is missing from the kernel bootinfo header (searched at the ELF entry), rejects gzipped kernels.

## Building everything from scratch on a Debian 13 (trixie) VM (arm64 or amd64)

Everything below runs directly on the VM as root (no chroot). On Debian 12 (bookworm) the m68k
cross compiler only exists for amd64/i386: use a trixie chroot made with `debootstrap trixie`
(bind `/dev`, `/run`, mount `proc`, `sys`; `cp -L /etc/resolv.conf` into it), with the
qemu/binfmt part installed on the VM itself.

### 0. Clock and packages

```sh
timedatectl set-ntp true          # a late clock makes debootstrap fail: "Invalid Release signature"
apt install gcc-m68k-linux-gnu binutils-m68k-linux-gnu libc6-dev-m68k-cross \
            build-essential bc bison flex libssl-dev libelf-dev cpio git wget unzip \
            debootstrap debian-ports-archive-keyring qemu-user-static binfmt-support
```
(If `qemu-user-static` is a transitional package on your release, `qemu-user` + `qemu-user-binfmt`
do the same.) Check the m68k binfmt: `ls /proc/sys/fs/binfmt_misc/ | grep m68k`.
debian-ports signing keys change every year: keyring 2026.02.04 (or newer) is needed; if the
release package is older, take the latest `debian-ports-archive-keyring_*_all.deb` from
`http://deb.debian.org/debian/pool/main/d/debian-ports-archive-keyring/` and `dpkg -i` it.

### 1. Kernel (mainline, 7.4.0-rc7 used here)

Needed files: the kernel patches 1-3 (by hand, sections below), `0001-serial-pmac_zilog-mvme147.patch`
and `0002-serial-Kconfig-pmac_zilog-mvme147.patch` (patch 4, in `Docs/Linux7.4rc7/`), and the framebuffer / input drivers of
`Docs/Linux7.4rc7/em68030-gomvme147-drivers-linux2/` (with the evdev fix of 2026-12-18).
One git commit per patch keeps them ready for `git format-patch`; the
framebuffer drivers are not for upstream, so they come last, in a commit of their own.

```sh
git clone --depth 1 https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git
cd linux
git checkout -b mvme147
git config user.name "..." ; git config user.email "..."   # for the Signed-off-by

# patch 1 (arch/m68k/mm/init.c), patch 2 (arch/m68k/mm/motorola.c), patch 3
# (drivers/net/ethernet/amd/7990.c): edit by hand, one commit each
git commit -s -a -m "m68k: mvme147: limit ZONE_DMA to 16 MB for the 24-bit LANCE"   # after patch 1
git commit -s -a -m "m68k: mm: allocate top-down once all RAM is mapped"           # after patch 2
git commit -s -a -m "net: 7990: do not wake the TX queue while the ring is full"    # after patch 3

# patch 4 (serial ports)
patch -p1 < ~/0001-serial-pmac_zilog-mvme147.patch
patch -p1 < ~/0002-serial-Kconfig-pmac_zilog-mvme147.patch   # GNU patch: the Kconfig hunk has no exact line number
git commit -s -a -m "serial: pmac_zilog: support the MVME147 Z8530 SCCs"

# framebuffer / input drivers (GoMvme147 only)
sh <GoMvme147>/Docs/Linux7.4rc7/em68030-gomvme147-drivers-linux2/install-em68030-drivers.sh .
git add arch/m68k/mvme147 && git commit -s -m "m68k: mvme147: Em68030 framebuffer and input (GoMvme147, local)"

export ARCH=m68k CROSS_COMPILE=m68k-linux-gnu-
make mvme147_defconfig            # only on a fresh tree: it resets everything below
./scripts/config -e EARLY_PRINTK -e BLK_DEV_INITRD -e DEVTMPFS -e DEVTMPFS_MOUNT \
                 -e MVME147_SCSI -e MVME147_NET -e BLK_DEV_SD -e EXT4_FS -e UNIX98_PTYS \
                 -e VT -e VT_CONSOLE -e FB -e FB_SIMPLE -e FRAMEBUFFER_CONSOLE \
                 -e FONTS -e FONT_8x16 -e INPUT -e INPUT_EVDEV -e INPUT_MOUSEDEV \
                 -e SERIAL_PMACZILOG -e SERIAL_PMACZILOG_TTYS -e SERIAL_PMACZILOG_CONSOLE
make olddefconfig
grep -E "^CONFIG_(SERIAL_PMACZILOG|FB_SIMPLE|MVME147_NET|INPUT_EVDEV)=" .config   # 4 lines expected
make -j$(nproc) vmlinux
m68k-linux-gnu-readelf -h vmlinux | grep -E "Machine|Entry"   # MC68000, entry 0x2000
make savedefconfig && cp defconfig ~/mvme147-gomvme147_defconfig   # keep the working config
```
`vmlinux` (uncompressed ELF) is the file for `LINUX_KERNEL`. 4 KB pages only on the 030.
If `CONFIG_SERIAL_PMACZILOG` is missing after `olddefconfig`, the Kconfig part of patch 4 did not
apply (`grep -n -A3 "config SERIAL_PMACZILOG$" drivers/tty/serial/Kconfig`).
For the upstream mails, rebase the first four commits on the tree each maintainer takes
(m68k for-next, net, tty-next) and check them with `./scripts/checkpatch.pl --strict`.

### 2. Optional: BusyBox initramfs (first tests without a disk)

```sh
git clone --depth 1 https://git.busybox.net/busybox && cd busybox
make ARCH=m68k CROSS_COMPILE=m68k-linux-gnu- defconfig
sed -i 's/# CONFIG_STATIC is not set/CONFIG_STATIC=y/; s/^CONFIG_TC=y/# CONFIG_TC is not set/; s/^CONFIG_RPM=y/# CONFIG_RPM is not set/; s/^CONFIG_RPM2CPIO=y/# CONFIG_RPM2CPIO is not set/' .config
make ARCH=m68k CROSS_COMPILE=m68k-linux-gnu- oldconfig </dev/null
make ARCH=m68k CROSS_COMPILE=m68k-linux-gnu- -j$(nproc)
```
Then the `rootfs/` tree and `/init` of the initramfs section, and
`(cd rootfs && find . | cpio -o -H newc | gzip -9) > initramfs.cpio.gz`.

### 3. Debian m68k root disk `debian.hpi`

```sh
truncate -s 3984588800 debian.hpi          # 3800 MB, a known geometry of scsi_disk.c
mkfs.ext4 -F debian.hpi                    # whole disk, no partition table (root=/dev/sda)
mkdir -p /mnt/deb && mount -o loop debian.hpi /mnt/deb
debootstrap --arch=m68k --foreign --keyring=/usr/share/keyrings/debian-ports-archive-keyring.gpg \
    --include=sysvinit-core,openssh-server,ifupdown,net-tools,iputils-ping,debian-ports-archive-keyring,locales \
    unstable /mnt/deb http://ftp.ports.debian.org/debian-ports
chroot /mnt/deb /debootstrap/debootstrap --second-stage      # runs under qemu-m68k, ~15 min
```
Configuration (still on the VM, `chroot /mnt/deb`, commands run under qemu):
```sh
chroot /mnt/deb /bin/bash
passwd root
echo mvme147 > /etc/hostname
cat > /etc/network/interfaces <<'EOF'
auto lo eth0
iface lo inet loopback
iface eth0 inet static
    address 10.0.2.15
    netmask 255.255.255.0
    gateway 10.0.2.2
EOF
echo "nameserver 10.0.2.3" > /etc/resolv.conf
echo "/dev/sda / ext4 defaults,noatime 0 1" > /etc/fstab
sed -i 's/^\([2-6]:.*getty\)/#\1/' /etc/inittab        # keep getty on tty1 (framebuffer), drop tty2-6
cat >> /etc/inittab <<'EOF'
T0:23:respawn:/sbin/getty -L ttyS0 38400 vt100
T1:23:respawn:/sbin/getty -L ttyS1 38400 vt100
T2:23:respawn:/sbin/getty -L ttyS2 38400 vt100
T3:23:respawn:/sbin/getty -L ttyS3 38400 vt100
EOF
echo "PermitRootLogin yes" >> /etc/ssh/sshd_config      # host keys already made by the second stage
sed -i 's/^# *fr_FR.UTF-8/fr_FR.UTF-8/' /etc/locale.gen && locale-gen   # ssh from the Mac sends LANG
apt install bootlogd                                     # optional: boot messages in /var/log/boot
exit
umount /mnt/deb
```
If `debian-ports-archive-keyring` was not in `--include`, `apt update` in the guest fails with
`NO_PUBKEY`: `chroot /mnt/deb dpkg -i <keyring .deb>` fixes it.
Inside the emulator afterwards: keyboard (`console-setup keyboard-configuration`, Apple / French
(Macintosh), AltGr = Both Alt keys), time zone, gpm, X11: sections "Framebuffer console" and "X11"
below. Without a framebuffer (`FRAMEBUFFER none`) the tty1 getty respawns harmlessly (no tty0
device): comment it out if the messages bother you.

### 4. To the Mac and the emulator

Copy `vmlinux` and `debian.hpi` (and `initramfs.cpio.gz`) to `~/MVME/Linux/` on the Mac (scp).
Linux config file of the emulator: `LUN0 ~/MVME/Linux/debian.hpi` (`SCSIBUS` 1 for target 0,
`SCSIMODE` 0 = RAM copy while testing: the image file stays clean, Save to keep the changes),
`RTC_BASE 1970`, `NET_HOSTFWD_TCP 2323:23,2222:22`, `FRAMEBUFFER 1024x768x16` (or x32, or none),
and (s82):
```
LINUX_BOOT 1
LINUX_KERNEL ~/MVME/Linux/vmlinux
LINUX_INITRD none
LINUX_CMDLINE earlyprintk console=tty0 console=ttyS0,38400 lpj=48640 root=/dev/sda rw
LINUX_MEM_MAX 0
```
(`LINUX_INITRD ~/MVME/Linux/initramfs.cpio.gz` for step 2; a kernel without patch 4 needs
`earlyprintk keep_bootcon lpj=48640 root=/dev/sda rw` instead.) Linux then starts at every reset.
With `LINUX_BOOT 0`: at the `147-Bug>` prompt, debugger (F10), stop, `linux go` (or `linux`, then
`G <relay>` at the prompt), or "Boot now" in the Linux window. Login: Serial 0 (SDL window or pty),
the F11 framebuffer window, or from the Mac `ssh -p 2222 root@localhost`. Stop with `halt` in the guest
(the CPU then loops on a BRA), then Save the image if wanted.
On the Mac, `~/.ssh/config` with `Host mvme147 / HostName localhost / Port 2222 / User root`
(and `SetEnv LANG=C.UTF-8` if the French locale is not generated).

## initramfs `/init`

Only `/bin/busybox` and `/bin/sh` exist at start: call busybox explicitly until `--install`.
There is no console tty, so output goes to `/dev/kmsg` (printed by the boot console).

```sh
#!/bin/busybox sh
/bin/busybox mkdir -p /proc /sys /dev /sbin /usr/bin /usr/sbin /etc
/bin/busybox --install -s
mount -t devtmpfs dev /dev
exec >/dev/kmsg 2>&1 </dev/null
mount -t proc proc /proc
mount -t sysfs sys /sys
mkdir -p /dev/pts && mount -t devpts devpts /dev/pts
echo "init: busybox OK"
ifconfig lo 127.0.0.1 up
ifconfig eth0 10.0.2.15 netmask 255.255.255.0 up
route add default gw 10.0.2.2
echo "nameserver 10.0.2.3" > /etc/resolv.conf
telnetd -l /bin/sh
echo "init: telnetd started"
while true; do sleep 3600; done
```
Archive: `(cd rootfs && find . | cpio -o -H newc | gzip -9) > initramfs.cpio.gz`.
Access from the Mac: slirp forward host 2323 -> guest 23; macOS has no telnet client
(`brew install telnet`; `nc` works roughly, with double echo).

## Pitfalls found

| Symptom | Cause | Fix |
|---|---|---|
| Console stops after `printk: legacy console [tty0] enabled` / `bootconsole [debug0] disabled` | Dummy VT console replaces the boot console (kernel without patch 4) | `keep_bootcon` on the command line (and/or `-d VT`); with patch 4: `console=ttyS0,38400` |
| `Unknown kernel command line parameters "/dev/console=ttyS0,38400"` | Typo: the parameter is `console=`, not `/dev/console=` | `console=ttyS0,38400` |
| Nothing after `Run /init` | Script used applets before `busybox --install`; errors went nowhere | Script above |
| Network dead with 256 MB (works by luck at 18 MB, panic at 16 MB) | 7990 LANCE has 24-bit addresses; on m68k ZONE_DMA covered all RAM, so `__get_dma_pages` could return memory above 16 MB | ZONE_DMA patch below |
| Network dead at 2 GB (works at 1 GB) with the ZONE_DMA patch | `mem_map` (struct page, ~32 bytes per 4 KB page) is allocated bottom-up by memblock: 16 MB at 2 GB, it fills ZONE_DMA and the LANCE `GFP_DMA` allocation fails | memblock patch below (same idea as the NetBSD patch: tables in high memory) |
| BogoMIPS 160 / "Clocking 640 MHz" in turbo | Delay loop calibrated while the turbo is boosting; later `udelay()` up to ~19x too long at nominal speed | `lpj=48640` on the command line (value measured with turbo 0) |
| BogoMIPS 9.72 / "Clocking 38.9 MHz" with turbo 0 | Linux assumes 8 cycles per delay loop (030); the emulator charges ~6.85 (real 030 at 33 MHz: ~8.3 BogoMIPS) | Cosmetic; `udelay()` slightly short |
| `NETDEV WATCHDOG: transmit queue 0 timed out` + `lance_tx_timeout`, session frozen a few seconds (easy to trigger with `dmesg` in telnet) | 7990.c bug: with 2 TX descriptors, an RX interrupt while a frame is still being sent wakes the queue (`TX_BUFFS_AVAIL >= 0` is always true); the next `lance_start_xmit` finds the ring full, drops the frame and returns with the queue stopped and `tx_full` clear: nothing wakes it until the 5 s watchdog | Kernel patch 3 below (validated) |
| `no bootinfo header` warning | Header searched at 0 instead of the ELF entry ($2000) | Fixed in linux.c (warning only) |
| RTC shows 2028 | Linux counts the m48t59 year from 1970, 147Bug/NetBSD from 1968 | `RTC_BASE 1970` in the Linux config (s75: any year 1900..2099 accepted; UI button cycles 1968 / 1970 / 1900) |
| debootstrap: `E: Invalid Release signature` | VM clock one day late: the debian-ports InRelease (re-signed several times a day) was "not yet valid" | `timedatectl set-ntp true` on the VM; keyring 2026.02.04~deb13u1 is fine |
| chroot cannot resolve names, the VM can | `/etc/resolv.conf` of the VM is a symlink into `/run` (not mounted in the chroot) | `cp -L /etc/resolv.conf <chroot>/etc/`, or bind-mount `/run` |
| `apt update`: `NO_PUBKEY C6894E6BB25B9C99` | debian-ports keyring not installed in the target by debootstrap | `chroot /mnt/deb dpkg -i debian-ports-archive-keyring_2026.02.04~deb13u1_all.deb` on the VM (image kept clean: disks in RAM-copy mode) |
| Kernel Oops `Unable to handle kernel access` in `__generic_copy_from_user` (PC on the `move.l` after `moves.l`, ssw 0141), `apt` killed | Emulator: format B bus error frame had the next PC at +$02; Linux looks up +$02 in its exception table (atomic user copy, page faults disabled) and found no fixup. NetBSD (pcb_onfault) and OS-9 never noticed | (fixed in s76, cpu30_exc.c) +$02 = PC of the faulted instruction; next PC kept in the internal field +$1C for an RTE without rerun |
| Nothing on the console after `re-mounted ... r/w`, CPU idle (kernel without patch 4) | sysvinit and rc scripts write to /dev/console = dummy tty0; only kernel messages reach earlyprintk | Patch 4 + `console=ttyS0`; or ssh, and `bootlogd` to keep the boot messages in /var/log/boot |
| `MODE_SENSE_10 unhandled`, then `mode sense page 0a unhandled` on stderr | sd tries MODE SENSE(10) first (fell back to 6), then asks the control mode page | (fixed in s77, scsi_disk.c) MODE SENSE(10) / MODE SELECT(10), page 0Ah (zeros) when asked by number; the 3Fh sweep is unchanged |
| Emulator quits during apt, `signal 13` | SIGPIPE from libslirp | (fixed in s81) main.c ignores SIGPIPE |
| `sda:sysV68: sda(s4294967295)` | Motorola volume ID in block 0 parsed as a SysV68 label | Harmless |

### Kernel patch 1: ZONE_DMA limited to 16 MB on MVME147

`arch/m68k/mm/init.c`:
```c
void __init arch_zone_limits_init(unsigned long *max_zone_pfns)
{
        max_zone_pfns[ZONE_DMA] = PFN_DOWN(memblock_end_of_DRAM());
#ifdef CONFIG_MVME147
        if (MACH_IS_MVME147) {          /* 7990 LANCE: 24-bit DMA addresses */
                max_zone_pfns[ZONE_NORMAL] = max_zone_pfns[ZONE_DMA];
                max_zone_pfns[ZONE_DMA] = min(max_zone_pfns[ZONE_DMA], PFN_DOWN(SZ_16M));
        }
#endif
}
```
Boot shows `DMA [mem 0-0x00ffffff]`, `Normal [mem 0x01000000-...]`.

### Kernel patch 2: memblock top-down once all RAM is mapped (validated with 2 GB)

`arch/m68k/mm/motorola.c`, `paging_init()`: memblock is set bottom-up because head.S maps only
the start of RAM; switch back to top-down after the `map_node()` loop so that `mem_map` and other
early tables leave the low 16 MB to 24-bit DMA:
```c
	memblock_set_bottom_up(true);
	for (i = 0; i < m68k_num_memory; i++) {
		m68k_setup_node(i);
		map_node(i);
	}
	memblock_set_bottom_up(false);
```
2 GB boot: `Normal [mem 0x01000000-0x7fffffff]`, 27016K reserved, ping OK. 3 GB (0xC0000000) also OK.

Upper bound: RAM is mapped 1:1 (PAGE_OFFSET 0); vmalloc lives between the end of RAM + 8 MB and
KMAP_START (0xD0000000), and the MVME147 transparent translation covers 0xE0000000-0xFFFFFFFF
(I/O, PROM). So 3 GB is about the practical maximum (~248 MB left for vmalloc).

### Kernel patch 3: 7990.c TX queue wake-up (validated)

`drivers/net/ethernet/amd/7990.c`:
```c
/* lance_interrupt(): wake the queue only if a TX slot is really free */
	if (lp->tx_full && netif_queue_stopped(dev) && (TX_BUFFS_AVAIL > 0)) {   /* was >= 0 */
		lp->tx_full = 0;
		netif_wake_queue(dev);
	}

/* lance_start_xmit(): ring full on entry -> let the interrupt wake the queue */
	netif_stop_queue(dev);
	if (!TX_BUFFS_AVAIL) {
		lp->tx_full = 1;                                   /* added */
		dev_consume_skb_any(skb);
		return NETDEV_TX_OK;
	}
```
Generic 7990 bug (also on real hardware); the emulator makes it frequent because the send to
slirp completes quickly and replies come back while the CPU is still in `lance_start_xmit`.

### Kernel patch 4: serial ports (Z8530 SCC) through pmac_zilog (validated 2026-12-18)

Files (`Docs/Linux7.4rc7/0001-serial-pmac_zilog-mvme147.patch`,
`Docs/Linux7.4rc7/0002-serial-Kconfig-pmac_zilog-mvme147.patch`), `patch -p1` from the kernel tree:
- `arch/m68k/include/asm/mvme147hw.h`: `PCC_IRQ_SERIAL (IRQ_USER+3)` enabled (was commented out),
  `PCC_SERIAL_PCC_VEC 0x10` added (serial_cntrl bit: the PCC supplies the vector).
- `arch/m68k/mvme147/config.c`: four global "scc" platform devices `mvme147_scc_pdev[4]`, each with
  the control register (resource 0), the data register = control + 1 (resource 1) and IRQ
  `PCC_IRQ_SERIAL`: ttyS0 = SCC1 A $FFFE3002 (console, Serial 0), ttyS1 = SCC1 B $FFFE3000,
  ttyS2/3 = SCC2 A/B $FFFE3802/$FFFE3800. `mvme147_platform_init` registers them and sets
  `serial_cntrl = PCC_INT_ENAB | PCC_SERIAL_PCC_VEC | PCC_LEVEL_SERIAL` (one IRQ for both chips,
  vector base + 3, as NetBSD does; the old vme_scc used per-source SCC vectors, the unused
  `MVME147_IRQ_SCCx_*`).
- `drivers/tty/serial/pmac_zilog.c/.h` (m68k, non-OpenFirmware path): data register from the second
  memory resource when present (Mac: control + 4); on MVME147 `uartclk = M147_SCC_PCLK` (5 MHz) and
  new flags `PMACZILOG_FLAG_BRG_PCLK` (BRG from PCLK, `BRSRC`, baud capped at 76800) and
  `PMACZILOG_FLAG_CTS_DIRECT` (CTS not inverted, helper `pmz_cts()`); `pmz_probe()` takes the four
  MVME147 ports when `MACH_IS_MVME147`, the Mac branch is under `#ifdef CONFIG_MAC`. Mac behaviour
  unchanged.
- `drivers/tty/serial/Kconfig`: `depends on (M68K && (MAC || MVME147)) || PPC_PMAC`.

Kernel: `-e SERIAL_PMACZILOG -e SERIAL_PMACZILOG_TTYS -e SERIAL_PMACZILOG_CONSOLE` (on top of the
other `scripts/config` lines; `make mvme147_defconfig` would reset them). Boot log:
`scc.0: ttyS0 MMIO:0xfffe3002 (irq = 11, base_baud = 312500) is a Z85c30 ESCC - Serial port` (x4).
Command line `earlyprintk console=tty0 console=ttyS0,38400 lpj=48640 root=/dev/sda rw`
(`keep_bootcon` no longer needed; the last `console=` is /dev/console: sysvinit messages on
ttyS0; put `console=tty0` last to keep them on the framebuffer). The debug0 boot console hands
over to ttyS0 (`printk: legacy console [ttyS0] enabled` appears twice on Serial 0 only: printed by
both consoles at the switch). `/etc/inittab`: `T0:23:respawn:/sbin/getty -L ttyS0 38400 vt100`
(T1-T3 for ttyS1-3; the speed is nominal, the emulator uses SERIAL_BAUD). Validated: login on the
four ports (SDL and pty), large paste into `cat - > file` exact, `top` and shells on several ports at
once (shared IRQ).
Debian sid prints OSC 3008 sequences (`ESC ] 3008;...`, systemd shell context, in
`/etc/profile.d/`) and bracketed-paste switches (`ESC [ ? 2004 h`) around each prompt; they show in
DUMP_CONSOLE (raw bytes), not in the SDL terminal nor in screen.

Old kernels had `mach_max_dma_address = 0x01000000` in `config_mvme147()`: patches 1 and 2 restore
that behaviour. Also relevant for a real MVME147 with VME RAM, or a 32 MB board: candidates for
upstream (maintainers from `scripts/get_maintainer.pl`).

Page size: the boot log gives it (`Mount-cache ... (order: 0, 4096 bytes)` at 256 MB), or TC.PS in
the debugger (C = 4 KB, D = 8 KB). Linux on the 030 uses 4 KB pages (8 KB is Sun3/ColdFire);
NetBSD here runs with 8 KB pages.

## Framebuffer console, keyboard and mouse (validated 2026-12-17)

Built-in drivers (`Docs/Linux7.4rc7/em68030-gomvme147-drivers-linux2/`): `arch/m68k/mvme147/em68030fb.c` and
`em68030input.c`, adapted from Em68030-Guest-Linux (hha0x617, GPL-2.0-only): built in (no modules),
MVME147 only, EMFB / EMKM probed with `hwreg_present()` (no framebuffer: they stay silent instead of
oopsing on the bus error), 8 bpp refused (palette mode here; simplefb has no such format), 32 bpp as
`x8r8g8b8`, wheel (EMKM type 4) as REL_WHEEL (-value) / REL_HWHEEL on the mouse device.
`install-em68030-drivers.sh /path/to/linux` copies them and appends to arch/m68k/mvme147/Makefile
(`obj-y += em68030fb.o`, `em68030input.o` if CONFIG_INPUT=y).

- Kernel: `-e VT -e VT_CONSOLE -e FB -e FB_SIMPLE -e FRAMEBUFFER_CONSOLE -e FONTS -e FONT_8x16
  -e INPUT -e INPUT_EVDEV` (and `-e INPUT_MOUSEDEV` for `/dev/input/mice`).
- Emulator: `FRAMEBUFFER 1024x768x16` (or x32). Command line (with patch 4):
  `earlyprintk console=tty0 console=ttyS0,38400 lpj=48640 root=/dev/sda rw`. Boot log: `em68030fb: 1024x768
  16bpp stride=2048 @ 0x82000000`, `simple-framebuffer ... format=r5g6b5`, `Console: switching to colour
  frame buffer device 128x48`, `em68030input: keyboard + tablet + mouse registered`.
- `/etc/inittab`: getty on tty1 enabled -> interactive login in the F11 window.
- Keyboard: `apt install console-setup keyboard-configuration`; Apple / French (Macintosh), AltGr =
  **Both Alt keys** (otherwise the paste, which types Option as right Alt, gives `^[` + letter for
  `{ } [ ] | \ ~`). Remaining differences of the Linux fr(mac) map with macOS (`~` = Option+Shift+n,
  `` ` `` dead): optional overrides in `/etc/console-setup/remap.inc`
  (`altgr keycode 49 = asciitilde`, `keycode 43 = grave sterling`), then `setupcon`.
- gpm: no `/dev/input/mice` without CONFIG_INPUT_MOUSEDEV; `/etc/gpm.conf`: `device=/dev/input/event2`,
  `type=evdev` (event2 = "Em68030 Virtual Mouse").
- Time zone: `dpkg-reconfigure tzdata` (MK48T02 stays in UTC).
- Paste of sbic.c (60 KB) with `cat - > file`: exact, about 5x faster than on the NetBSD ttyE0 console
  (with `PASTE_RATE 0`; the default 100 characters/s is meant for X11).
- Emulator fixes found here: s78 (guest clock ran ahead in turbo at rest: unread SCC character kept
  `Serials_Busy`), s79 (progressive framebuffer paste).

## X11 on the framebuffer (validated 2026-12-18)

- `apt install xorg twm xterm` (fbdev driver on /dev/fb0, input through evdev). `startx` from tty1.
- Keyboard: X does not read the console keymap. `/etc/X11/xorg.conf.d/00-keyboard.conf`:
  ```
  Section "InputClass"
      Identifier "keyboard"
      MatchIsKeyboard "on"
      Option "XkbLayout" "fr"
      Option "XkbVariant" "mac"
  EndSection
  ```
  (optionally `Option "XkbOptions" "lv3:ralt_switch"` so that the right Alt, used by the paste for
  Option, is AltGr).
- twm: the focus follows the pointer, so keep the pointer over the xterm during a paste, and do not
  move it while a paste runs.
- Paste (Ctrl+Shift+V): first lost as soon as the text had 8 characters or more (`SYN_DROPPED`, the
  evdev client buffer holds 64 events). Fixed in em68030input: `MAX_EVENTS_PER_POLL 32` and
  `hint_events_per_packet = 64` on the keyboard. Then a large paste (60 000 characters) made the X
  server queue events without limit for xterm (≈ 400 characters/s): same on NetBSD, where X was killed
  (`out of swap`). Fixed in s83 by `PASTE_RATE` (default 100 characters/s of guest time, Keyboard
  window; progress in the framebuffer window title).
- X is usable but slow (software rendering on the emulated 68030).

## Measurements (turbo, ~500-600 MHz, 2026-12-17)

| Workload | Linux 7.4 + Debian sid | NetBSD 11.1 |
|---|---|---|
| CoreMark 1.0, -O2, 6000 iterations | 382.4 / 387.6 it/s (GCC 16.2.0) | 402.9 / 402.3 it/s (GCC 12.5.0) |
| Network, single transfer | 1039 kB/s (apt from ftp.ports.debian.org) | 1.16 MiB/s (FTP from the Mac) |
| `apt install build-essential git` | 135 MB fetched in 3 min 16 s (691 kB/s average, 134 packages), ~500 MB installed at ~500 MHz, 100 % load, no error | — |

Same CoreMark CRCs on both systems (validated runs). The ~4 % gap includes the compiler (four major
versions apart) and the turbo variation; a fixed-CPUFREQ run would compare the systems more exactly.

## Background

- Debian never supported the MVME147 with its stock kernels (potato only had mvme16x install files);
  historical loaders: vmelilo (disk, boot block id `Linux68kMOTOROLA`), tftplilo (via sboot/netboot
  on the 147), or Richard Hirst's trick: raw image on a disk, read with 147Bug, then `GO`.
- Mainline had no SCC tty driver for the 147 any more (old `vme_scc.c`, 2.x era), only the
  write-only early console: kernel patch 4 reuses pmac_zilog (the Mac 68k Z8530 driver) for it.
- Em68030-Guest-Linux's `mvme147-uart-16550.patch` (16550 at $FFFE2000) is not usable here: $FFFE2000
  is the VMEchip. Their "LANCE on 7.0" known issue is the one fixed by kernel patches 1-3.

## Next steps

- Rebuild from scratch on a fresh Debian 13.8 arm64 VM with the steps above (in progress
  2026-12-20), to validate the procedure and the patch series before sending it.
- Submit kernel patches 1-4 upstream. Patch 4 still to confirm on a real
  MVME147 (PCLK BRG rates, CTS polarity, SCC recovery time: pmac_zilog has no access delay).
- Comparison with NetBSD at fixed CPUFREQ (`make` timings, CoreMark).
