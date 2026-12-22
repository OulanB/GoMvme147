# MVME147: LANCE Am7990 emulation and host network (libslirp)

Written 2026-11-22 (first DHCP lease), translated from French and brought up to date on 2026-12-22. Configuration lines: configuration-guide.md sections 1 and 5.

## State
- NetBSD 11.1 (le0), OS-9 SoftStax (sple0) and Linux 7.4 (7990 driver, eth0) use the network: DHCP or static 10.0.2.15, DNS, ssh / scp / telnet through host forwards, active FTP, remote X11 display.
- Throughput: 1.16 MiB/s for an FTP get from the Mac (s73), the 10 Mbit/s of the LANCE; about 1 MB/s for apt under Linux.
- NAT only (slirp): two emulators, or the emulator and QEMU, cannot share an Ethernet segment; they talk through the host forwards.

## Files
- `lance.c / lance.h`: Am7990, from MAME am7990.cpp, without bit fields (masks CSR0_*, MODE_*).
- `net.c / net.h`: network engine on libslirp, everything in the emulation thread.

## MVME147 wiring
- RDP at FFFE1800, RAP at FFFE1802 (16 bits, repeated up to FFFE1FFF). Accesses handled as whole words before the byte loop of Io_Write / Io_Read.
- Interrupt: PCC register 0x28 (IO_INT_LANCE, vector base | 4). Bit 7 (intstat) mirrors the INTR pin = INTR && INEA.
- DMA: the LANCE is master of the local bus, 24-bit address + LANA24 / LANA25 (bits 6-7 of PCC 0x2B). Outside the RAM, or a write to ROM: MERR, TXON / RXON switched off.
- NetBSD programs CSR3 = BSWP: data in natural order, descriptors as big-endian words.
- Ethernet address 08:00:3E:2x:xx:xx; the bytes 2x xx xx are in the BBRAM at FFFE0778-077A (147Bug command `lsad`).
- The 24-bit DMA address matters for the guests with a lot of RAM: the buffers must be in the low 16 MB (on-board RAM). NetBSD needs the kernel patch of netbsd-3gb-8k-patch.md above about 1 GB of VME RAM; Linux needs kernel patches 1 and 2 of linux-on-mvme147.md.

## 7990 specifics (appendix B of the Am79C90 data sheet)
- STOP clears the whole of CSR0 even if STOP was already 1; CSR1 / CSR2 are not kept.
- INEA cannot be set while STOP = 1.
- BCNT on 12 bits, 0 means 4096 (TX and RX). No ADD_FCS nor EMBA (option `LANCE_C` for a 79C90).

## Fixes to the original code
- Ring masks `(1 << n) - 1`.
- Multicast filter: index `(~crc32(addr)) >> 26` on 64 bits (`1ULL`).
- `unsigned` bit fields of 4 bytes that misaligned the union csr[] / csr0 / csr3.
- BSWP byte order reversed; timings expressed in cycles (cycles160k of the PCC).
- `Lance_Reset()` is called by System_Reset (the probe used to read 0x0000 instead of 0x0004).

## Network engine
- Net_Poll about every emulated millisecond (poll() with a zero timeout); receive queue of 128 frames, delivered by Net_RxPump when the receiver is free.
- Host frames have no FCS: padded to 60 bytes and FCS added on receive, FCS removed on transmit.
- Virtual network 10.0.2.0/24 (gateway and host 10.0.2.2, DNS 10.0.2.3, guest 10.0.2.15, fixed in net.h).
- Configuration lines (s53): `NET_SLIRP_HOSTNAME`, `NET_HOSTFWD_TCP`, `NET_HOSTFWD_UDP` (host:guest pairs or none), applied at the next start; the defaults of the same names in net.h. `NET_PCAP_FILE` (net.h) captures the traffic.
- `NET_SLIRP_EMU` (on, s43): slirp rewrites the FTP PORT command, so active FTP works through the NAT (OS-9 ftp has no passive mode).
- libslirp 4.9: `slirp_pollfds_fill_socket` and `slirp_ssize_t`; 4.7 (Debian 12): `slirp_pollfds_fill` and `ssize_t` (s56). SlirpConfig version 4.
- s73: a frame being sent or received, or host frames queued, keep the turbo running (`Lance_Busy`): before, the turbo idle rule paced the CPU at nominal speed between interrupts and transfers were limited to about 150 KB/s.
- s81: SIGPIPE ignored (libslirp writes to sockets closed by the peer; the emulator quit during long apt transfers).
- `NET_OFF` (build_options.h, set by TRACE_MODE): no engine, the wire is empty.

## Guest-side note
- Linux 7990.c had a TX queue wake-up bug (queue stopped with the ring full and nothing to wake it until the 5 s watchdog), frequent in the emulator because slirp answers quickly: kernel patch 3 of linux-on-mvme147.md.

## Still to do
- Windows engine; possibly a vmnet (macOS) / tap (Linux) bridge or a UDP multicast engine compatible with QEMU `-netdev socket,mcast=` for a shared segment.
