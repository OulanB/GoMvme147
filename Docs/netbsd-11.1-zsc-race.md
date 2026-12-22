# NetBSD 11.1 / MVME147: panic "bad kernel read/write access at 0x14" (zsc1)

(Translated to English and updated 2026-12-02 with the serial timing measurements; updated 2026-12-16 with the upstream fix.)

## Symptom
Panic while zsc1 attaches, PC 0x19A214 (casl in atomic_cas_ulong), address 0x14:
`zsc1 at pcc0 offset 0x2800 ipl 4trap: bad kernel read/write access at 0x14`.

## Cause (confirmed 2026-11-20)
- The console (SCC1 channel A) has TxIE set (WR1 = 0x13 after zsc0 attaches); zstty_txint (11.1) only issues RESET_TXINT, so every printf ends with a TxIP about one character time after its last character.
- mvme68k autoconfigures at IPL 0 (locore Lenab3 `movw #PSL_LOWIPL,%sr`, no splhigh in cpu_configure).
- zs_config fills zsc_cs[0] and then calls config_found before filling zsc_cs[1].
- zshard_shared (shared MVME147 handler) calls zsc_intr_hard for every unit, including a half-attached zsc1; zsc_intr_hard locks cs1 unconditionally -> mutex at NULL+0x14.
- 0x14 holds a 147Bug vector (0xFF8112C4, bit0 = 0) -> adaptive mutex path -> turnstile -> CAS on the read-only page 0 -> bus error.
- The IEI/IEO priority chain of the Z85C30s plays no part: the PCC supplies the vector (PCC_ZSEXTERN), the chain is transparent outside INTACK, and zshard_shared walks every unit whichever chip interrupts.

## Upstream fix (port-mvme68k, December 2026) and conclusion
- The crash was also reported on a real MVME147 on the NetBSD mailing list: the emulator is faithful, the race is a kernel bug.
- The fix that went upstream addresses the root cause, autoconfiguration at IPL 0: locore.s no longer lowers the SPL before `main()` (the `movw #PSL_LOWIPL,%sr` after `machine_init` is removed), and `cpu_configure()` calls `spl0()` once `config_rootfound("mainbus")` has returned. Devices therefore attach with interrupts masked (IPL 7), and the console TxIP can no longer reach a half-attached zsc1.
  ```
  arch/mvme68k/mvme68k/autoconf.c, cpu_configure():
  	if (config_rootfound("mainbus", NULL) == NULL)
  		panic("autoconfig failed, no root");
  +
  +	spl0();
  }

  arch/mvme68k/mvme68k/locore.s, after jbsr _C_LABEL(machine_init):
  	addql	#4,%sp
  -	movw	#PSL_LOWIPL,%sr		| lower SPL
  	jra	_C_LABEL(main)		| main() (never returns)
  ```
- With the s72 serial scheduler (exact character times, TxIP at the write) the unpatched GENERIC boots at SERIAL_BAUD 1200, 9600 and 19200 (normal and turbo) and crashes above (2026-12-16): the phase of the TxIP changed again, the outcome is still timing dependent.
- Expected in the next NetBSD release (GENERIC kernels). Nothing changes in the emulator; for unpatched 11.1 kernels the advice stays: `SERIAL_BAUD 1200` during the boot, or a kernel with one of the fixes.

## Serial timing and the race (measured 2026-12-02, CPUFREQ 33 MHz, unpatched GENERIC)
- During autoconfiguration the console is written by polling (zscnputc at high IPL): each character write clears TxIP before the IPL comes down, so the TxIPs raised in the middle of a message are never taken (trace: line up, line down 26-40 cycles later).
- Only the TxIP of the **last character of a message** can be taken at IPL 0. The crash happens when it arrives while zsc1 is half attached (cs[] NULL); in the failing trace no SCC2 register had been written yet.
- In the emulator, the delay C between that last write and its TxIP is one character time rounded up to the service period of the channel: `Serials_Do` runs every 1000 cycles and serves one of the 4 channels per call, so each channel is served every 4000 cycles (character time = f x 10 / SERIAL_BAUD, programmed SCC rate ignored).
- Results (C = measured delay between console TxIPs):

| Setting | C (cycles) | Result |
|---|---|---|
| Serials_Do every 1000 cycles, SERIAL_BAUD 115200 | 4 000 | crash |
| Serials_Do every 8000 | 32 000 | crash |
| Serials_Do every 10000 | 40 000 | crash |
| Serials_Do every 16000 | 64 000 | boots |
| SERIAL_BAUD 2400 (period 1000) | 140 000 | fails (see below) |
| SERIAL_BAUD 1800 | 184 000 | boots |
| SERIAL_BAUD 1200 | 276 000 | boots |

- The outcome is not monotonic in C: it depends on where the TxIP falls relative to the half-attached window, i.e. on phase as well as on delay. A baud setting that boots is a workaround that happens to work for this kernel at this frequency, not a fix. The 2400 run shows no SCC2 access and no shared interrupt after zsc0; its console text was not examined (to check whether it is the same panic).
- A real MVME147 programs 9600 baud at this point (WR12 = 0x0E, WR13 = 0, WR4 = 0x46 x16 clock, BRG on PCLK): about 34 000 cycles per character at 33 MHz, in the range that crashes in the emulator. The race is therefore expected on real hardware as well, which the mailing list report confirmed.

## Ways to boot the unpatched GENERIC 11.1
1. Kernel fix: the upstream SPL fix above (root cause), or PR port-mvme68k/61075 (below, guard in zshard_shared). Both are valid on real hardware and in the emulator.
2. Emulator setting: `SERIAL_BAUD 1200` (also in the UI list since s58) at CPUFREQ 33 MHz. Slow console. SERIAL_BAUD is read at every character, so it can be raised again from the UI (Serial ports window, applied when leaving the UI) once zsc1 has attached, without a restart.
3. Former emulator workaround HACK_ZSC_HALF_ATTACHED: at PC 0x9D58 / 0xA010 (zsc_intr_hard of GENERIC 11.1), if cpu->SR.S and zsc_cs[1] (arg+8) == NULL: D0 = 0, simulated RTS. Kernel specific; not needed with a fixed kernel.

## NetBSD fix — VALIDATED 2026-11-24 — PR port-mvme68k/61075
sys/arch/mvme68k/dev/zs.c, zshard_shared():

```c
		zsc = device_lookup_private(&zsc_cd, unit);
		if (zsc == NULL ||
		    zsc->zsc_cs[0] == NULL || zsc->zsc_cs[1] == NULL)
			continue;
		if (zsc_intr_hard(zsc)) {
```

Validation: GENERIC and VME147O2S 11.1 + fix, cross-built (build.sh, Debian 12 arm64 VM on a Mac M4), booted without HACK_ZSC_HALF_ATTACHED: zsc1/zstty2/zstty3 attached, init, multi-user, login and clean shutdown. (The upstream fix of December 2026 takes the SPL route instead; see above.)

## Install tape: bootst hackload_blocks — PR port-mvme68k/61074
- sys/arch/mvme68k/stand/bootst/dev_tape.c: `#define hackload_blocks 0x3000 /* 3Mb worth */` (256-byte blocks loaded at 0x080000) is too small for the 11.x install ramdisk kernel (~3.5 MB) -> 0x3800 (3 670 016 bytes, buffer end at 0x400000: maximum for a 4 MB board). Previous change: 0x2000 -> 0x3000 in rev. 1.11.
- The author had patched bootst directly in the tape image for the initial bootstrap.
- Same limit on the NetBSD 9.5 boot tape: with bootst patched the same way, 9.5 boots in the emulator unchanged (2026-12-02).

## Other NetBSD releases (2026-12-02)
- 9.5: boots (bootst patched as above).
- 1.6.2: the SCCs attach, then the boot stops during the SCSI probe: after a normal probe of target 0 (TEST UNIT READY, INQUIRY ST225N, START UNIT, MODE SENSE page 4, READ CAPACITY) the kernel sends TEST UNIT READY to LUN 1 (CDB `00 20 00 00 00 00`), the emulated disk answers CHECK CONDITION (LUN not supported, SCSI-2 behaviour added 2026-11-20), and no further SCSI command follows (no REQUEST SENSE, target 1 never probed). Probably the old sbic/wdsc driver expects another WD33C93 sequence after a non-GOOD status, or a SCSI-1 answer. Not investigated further (would need SCSI_DEBUG and the 1.6.2 map).

## Boot: "boot device: <unknown>" then root/dump/fs/init questions
- Lead: PR port-mvme68k/57004 (open): bootdevlun passed by the ROM = (SCSI target << 4) | LUN, but autoconf.c:device_register() compares it raw with periph_target -> the boot disk is only recognised at target 0 / LUN 0. Fix proposed in the PR (MVME_BOOTDEV/MVME_BOOTLUN).
- Workarounds: system disk at SCSI target 0, or a kernel with `config netbsd root on sd0a type ffs`, or apply the PR 57004 patch.

## Guest GCC miscompiling — SOLVED and VALIDATED 2026-11-24: signed overflow in mc68k.c
- Symptoms (native compile in the guest): deterministic GCC ICE in uvm_bio.c (VRP, set_range_info_raw, tree-ssanames.cc:356); tc_windup() built with th_scale = 0 (clock stuck at 1.0000030); `exec /sbin/init: error 22`.
- Only with the emulator built by native gcc 15.2 on arm at -O3 (with or without -flto), not with Xcode/clang. Gone with -fwrapv OR -fno-strict-aliasing (mere perturbation of the optimisation). Bisection by file: mc68k.c.
- Cause: `_OP_cmp` (CMP.L) computed `result.sl = ead.data.sl - eas.data.sl` in signed int32. Undefined signed overflow -> gcc -O3 simplified the V computation: V = 0 wrongly for d<0, s>0 with overflow (e.g. cmp.l #1 with 0x80000000). Signed branches (N^V) went wrong on comparisons with INT_MIN/INT_MAX, sentinels of the GCC VRP code. Reproduced on x86 with gcc 13 -O3 on the isolated function.
- Fix (mc68k_ub.diff): CMP.L, NEG.L, NEGX.L, address computations (.sl +=, offset.sl <<= sc, d8, bit fields), LINK/UNLK, ADD/SUB/CMP/ADDX/SUBX macros of the quick functions in unsigned arithmetic; guards DIVS.W INT32_MIN/-1 and DIVS.L 64 INT64_MIN/-1 -> V = 1; `((int64_t)x) << 32` unsigned.
- Validation: gcc 15 -O3 without -fwrapv or -fno-strict-aliasing -> kern_tc.o with 2 calls to __udivdi3, uvm_bio.c without ICE, test68k 111/111 (including cmp.l with overflow, neg.l 80000000, C comparisons with INT_MIN).
- Full validation (2026-11-25): GENERIC + zs fix built natively in the guest (fixed emulator, turbo) compared with the cross build: identical .text for all 599 .o (objcopy -O binary -j .text, no object missing). Linked kernels: same .text size (2026576); .rodata +226 bytes on the cross side (longer __FILE__ strings, vers.c) -> .data/.bss shifted by 256 bytes, hence absolute addresses differ from byte 39 of locore. Byte-for-byte comparison of linked kernels only with MKREPRO=yes and the same source path.
- Recommendation: keep `-fwrapv -fno-strict-aliasing` for safety (as QEMU does). Rebuild any binary produced in the guest with the old -O3 emulator.
- Quick non-regression test in the guest: `rm -f kern_tc.o uvm_bio.o; make kern_tc.o; objdump -dr kern_tc.o | grep -c __udivdi3` (2 = good) then `make uvm_bio.o`; `./test68k` (cross-compiled: `-O1 -ffreestanding -nostdinc -c`, linked in the guest with `cc`).
- Dismissed lead: HACK_ZSC without SR.S.

## Cross compilation
- build.sh on macOS 26 fails (GMP: C++ preprocessor /lib/cpp); works on Debian 12 arm64 (build-essential, zlib1g-dev), ~10 s per kernel.
- The cross gcc of `build.sh tools` has no NetBSD headers: for a small test compile with `-ffreestanding -nostdinc -c` without #include, then link in the guest with `cc`; otherwise --sysroot on base.tgz+comp.tgz or `build.sh distribution`.
- Comparing .o files: only the .text section (objcopy -O binary -j .text), .comment always differs. Script compare.sh: loop over native compile/GENERIC/*.o vs usr/obj/sys/arch/mvme68k/compile/GENERIC.

## Debugging pitfalls met
- kmem softc (0x41Axxx) are NOT VA = PA: translate with P30FindTranslate(5, va).
- "peek bus error" from the disassembler probably came from a peek with a user FC (SRE = 1 -> CRP).
- Stack leftovers below SP gave a false call chain (uvm_pagealloc...): trust the DEBUG_INS trace.

## Fixed afterwards (2026-11-20)
- SCSI disk (scsi_disk.c): LUN != 0 -> INQUIRY 0x7F, REQUEST SENSE ILLEGAL REQUEST/ASC 25, other commands CHECK CONDITION. NetBSD now only sees sd0/sd1.
- SCSI tape (scsi_tape.c): MODE SENSE page 0 (header + descriptor only) accepted, page 0 ignored in MODE SELECT. "drive empty" and EINVAL of `mt rewind` fixed; `mt rewind` and `fsf 3` work.

## Still open
- Follow PR port-mvme68k/61074 (bootst) and 61075 (zs); the SPL fix is expected in the next release.
- (Serial scheduler reworked in s72: exact character times; see emulation-thread-turbo.md.)
- CD: unhandled command seen in the trace (`[CD] dev6 unhandled command ? (12)`).
- (INQUIRY `<SEAGATE, , >` fixed 2026-12-08: left-justified vendor / product strings.)
