# GoMvme147: emulation thread, turbo and performance (2026-11-24, updated 2026-12-22)

## Architecture
- Cpu30_RunFor() runs in a dedicated SDL thread (emu_main); the main thread only handles events, the UI and display (SDL_HINT_MAIN_CALLBACK_RATE = 60). The loop lives in cpu30_exec.c with the instruction inlined (doOp30).
- Slices of 1 ms nominal (N = System.freq / 1000 cycles; System.freq is in Hz).
- Normal mode: 1 ms deadlines (SDL_DelayNS, not SDL_DelayPrecise which busy-waits); more than 30 ms late -> resync without catch-up. Fixed time base cycles160k = freq / 160000 (deterministic).
- Turbo mode (F12, or TURBO 0/1): no waiting while the CPU works. The time base is servoed to real time: PCC ticks produced (via tcycles) are counted and cycles160k is chosen to produce the elapsed real time + 1/2 of the gap. A plain frequency measurement does not work, because STOP counts 1200 cycles per pass.
- Turbo idle rule: if more than 50 % of a slice is spent in STOP, pace at nominal speed (never below System.freq). The rule is skipped during I/O: `io_wait = io0 || System.Io.Scsi.active || Serials_Busy() || Lance_Busy()` (SCSI since s15; serial transmit s72, serial receive and LANCE s73). Without it NetBSD, waiting in STOP between interrupts, ran at nominal speed: it could not refill the one-byte SCC transmit buffer within a character time (console at a third of SERIAL_BAUD) and network transfers were limited to about 150 KB/s. Serials_Busy: a channel shifting out or holding a character, or receiving one; Lance_Busy: a frame being sent or received, or host frames queued (the transmit ring poll does not count). During a transfer the emulation thread therefore runs flat out (STOP passes back to back) and returns to idle at the end.
- Turbo is forced off while 147Bug runs: PC in its ROM (FF800000-FF83FFFF), or (s36) supervisor PC below $8000, where 147Bug runs the code it copies into low RAM (the frequency measurement runs on its stack, around $3B00) and where the NetBSD kernel never executes (it starts at $8000). Tested once per 1 ms slice. The ROM test fixed the old turbo start-up problem (147Bug measured 0 MHz, stopped the MK48T02 oscillator, NetBSD then reported "oscillator is stopped"); the RAM test makes the "CPU running at" value in turbo the same as in normal mode (before: 20-38 MHz while NetBSD measured 585-630 MHz).
- s66: while 147Bug runs, the frequency is also capped at `BUG_FREQ_MAX` (25 MHz, build_options.h; not in TRACE_MODE): see configuration-guide.md (147Bug 2.43 RTC check).
- System_SetTimeBase(cycles160k): PCC, LANCE (derived from cycles160k), serial and pty through System.freq_eff (uint64, may exceed 4 GHz when idle in turbo).
- System_Pause/Resume (nestable, waits for the actual stop) around state changes from the main thread (config, disks, reset, debugger). The UI does not pause: normal speed while the UI is shown, turbo restored on exit.
- Terminals: one recursive SDL_Mutex per terminal protects the screen (Terminal_Send / Terminal_Draw, snapshot drawn without the lock since s10) and the input queue.
- System_StopEmu() first in SDL_AppQuit.

## Related fixes
- STOP during a SCSI command: `System.dcycles += System.Io.Scsi.active ? 8 : 1200;` (the WD33C93 advances one step per "instruction", DMA 1 byte per tick: otherwise ~27 KB/s while the CPU waits for the disk).
- SERIAL_BAUD in the config (default 19200, 0 = instantaneous); 115200 is enough for a responsive console.
- Title (once per second): serial view ("Serial 0 (console)" for channel A), MHz outside STOP, MIPS, load % (share of cycles outside STOP), (turbo) or (trace). The serial view in use is restored when leaving the UI (s21).

## Guest console tty queue (2026-11-27)
- NetBSD's default tty queue is 1024 bytes and the output high-water mark is capped by the queue size: a line longer than ~1 KB (make depend command lines are ~1200 characters) blocks the writing process until the console drains at SERIAL_BAUD.
- `kern.tty.qsize=16384` in /etc/sysctl.conf, effective after a reboot, also for the console (`stty -a`: queue = 16384).
- `time make depend` (GENERIC, output on the console): 2663 s (first native build) -> 2026 s (queue 1024) -> **1199 s** (queue 16384: 865 user, 306 sys). With output redirected to a file: 1175 s. The remaining ~24 s is the real output time at 76800 baud; SERIAL_BAUD 0 would gain almost nothing.
- Conclusion: the smaller gain on make depend was not SCSI I/O, it was the console queue. CPU time is the same in both cases.
- Full guest configuration: see `configuration-guide.md`.

## Deterministic regression tests (updated 2026-12-22, s84)
- `#define TRACE_MODE` in build_options.h (or `-DTRACE_MODE`) switches on TRACE_HASH, RTC_FIXED (fixed date 1795608000 = 2026-11-25 12:00 UTC, or the `RTC_FIXED_DATE` line of the configuration, then emulated time) and NET_OFF, and forces what would make a run non-deterministic: turbo off (F12 ignored), no framebuffer, disks in RAM copy, serial ports on SDL only. Since s84 everything else (CPUFREQ, RAM, ROM banks, RTC_BASE, LINUX_*) comes from the configuration file of each reference (`MVME_CONFIG`).
- `tools/regress.sh` builds the TRACE_MODE binary per compiler and replays the references of `tools/regress.list` headless and unpaced (`MVME_TRACE_FAST`): the time base is fixed in normal mode and every device follows CPU cycles, so skipping the real-time pacing gives the same trace. Scripted console input (`MVME_TRACE_SEND`) replaces the keyboard. Details, variables and the current references: configuration-guide.md section 2.1.
- TRACE_HASH (s84): the state (PC, SR, D0-A7, cycles) is mixed after each instruction into 4 independent FNV-1a lanes, combined into `h` at check lines; one line per 2^SHIFT passes (default 24), with `x` = hash of FPU registers, FPCR/FPSR, TC, CRP, SRP and USP/ISP/MSP. The comparison stops on the first divergence ("TRACE_HASH: STOP" line: breakpoint; with `MVME_TRACE_EXIT=1` the emulator quits with exit code 1). MVME_TRACE_FROM/TO detail window.
- Reading a divergence: same `n`, PC, SR and `x` with different `cyc` and `h` = same instruction stream, different cycle count (timing, not logic). Same n, cyc, pc, sr, x and a different `h` only = a register value differs (the Linux reference showed it when its boot random seed came from the host time, fixed in s84).
- Recording a reference: `tools/regress.sh -R <name>`, check the `.new` file and the console dump, rename it. A reference recorded from code that passed the previous one can be compared field by field with it (e.g. ref6 differs from ref5 on `h` only).
- Cycles are part of the hash and fix the moment of interrupts: every fast function must count exactly the same cycles as the generic path.
- Pitfall: a terminal left in a moved folder (inode) compiled the reference copy; check with `pwd -P`.
- Table comparison before/after a reorganisation = field-by-field dump of __ops after Cpu30_InitOps; comparison of exported symbols; comment-only changes checked by comparing the sources with comments stripped (`gcc -fpreprocessed -dD -E -P`).
- Turbo measurements: noise of about ±0.25 s between warm runs; compare over 3 to 5 runs.
- PROFILE_OPS (cpu30_exec.c): executions per opcode, file MVME_OPSTATS (default OPSTATS_FILE_DEFAULT), used to choose the fused functions. PROFILE_POLL: most frequent (PC, address) of TST.B d16(An) wait loops, file MVME_POLLSTATS.

## Long-run stability (author, early December 2026)
- More than 30 hours of native builds in NetBSD with the X server, the pty and load averages of 2 and more, without a crash: xpdf and its dependencies, including Boost 1.91 (about 20 hours). xpdf runs.

## Optimisation history (all validated with TRACE_HASH)
- Steps A-C: EA split into descriptor `EA` and value `EAV`; instruction state in MC680x0 (s, d, result, vector, wead) initialised at the start of each instruction; `cpu->ope/opf/opp` const pointers into the tables; PMMU working copy `cpu->opx`.
- Steps 1-2: inline instruction fetch with the `pc30_code` shortcut; Io_Interrupt() only if irq_dirty or source = SCC; mem30.h (exported page cache + inline fetch30/get30/put30, miss -> full function).
- _QOP_ for Bcc/BRA/BSR/MOVEQ; generated _QG_ functions (ea30.h ea30_do/ea30_write with a constant mode; 18 modes).
- H1-H5: OP reordered; hot/cold split (exception30, finish30, desass30); 2/4-byte memory copies in one access + bswap; targeted savedR (savedR[eas.reg & 15], savedR[ead.reg & 15], USP in savedR[16]); loop in the core with doOp30 always_inline; d.data = 0.
- Important: RTE format 11 reloads the USP (+$3E) and An (+$44/+$48) from the frame: savedR of the An and the pre-instruction USP must stay exact (frequent NetBSD page faults).
- Q1-Q6: everything fast (cpu->excPre for failed extension-word reads; _QOP_pmmu0 / _QOP_fpu0); 47 829 executable opcodes, all fast; dead code removed (bss -2.6 MB); OP reduced to 32 bytes (two entries per cache line, 2 MB table), decode descriptor OPD reduced by op_pack.
- R2-R3: fetch30op(); SR read once per instruction; fused functions _QF_ (operation inlined); R3 = 259 combinations generated from opstats (tools/gen_qf2.py -> cpu30_qf.inc), covering 99.9 % of _QG_ executions.
- Rejected: prefetch of the next __ops entry; code window cached in cpu (pc30_code entry may be rewritten by a data read of the same generation); single "slow" state byte.

## Measurements `make kern_tc.o` (warm caches, turbo)
- 48.91 s (start) -> 47.16 s (A-C) -> 41.82 s (1+2) -> 40.64 s (_QG_) -> 36.35 s (H1+H2) -> 30.31 s (H3) -> 30.2-30.6 s (Q6) -> 27.27-27.35 s (R2) -> 27.04-27.32 s (R3) -> 26.52-26.78 s (S6/S7, ~590 MHz peaks, 101 MIPS): -45 % in total.
- Normal mode, 200 MHz constant: 69 s, 33 MIPS. Turbo is therefore equivalent to ~500 MHz.
- Normal mode, 33 MHz: 468.52 s (5.3 to 6 MIPS, ~6 cycles per instruction).
- Native GENERIC kernel build: .o files identical to the cross-compiled kernel. make 11753 s -> 6772 s (first vs latest build, queue 1024).
- Idle: ~1 MHz, load ~1 % (normal or turbo); the host is released.
- powermetrics: the emulation thread runs on one P core at ~4 GHz, migrating between P0 cores (~19 % of the time on P1): fine.
- VME memory test of NetBSD with 3 GB: ~640 MHz, 130 MIPS, about ten seconds.

## Wait loop 4A28 / 6AFA (identified 2026-11-26)
- TST.B d16(A0) + BPL.S -6, ~8 % of the instructions in the kern_tc.o profile: it is the 147Bug delay routine FUN_ff81da10 (ROM), polling PCC timer 1 (preload FF60, 1 ms). Left as is; turbo is now off in the ROM anyway.

## 147Bug CPU frequency measurement (analysed 2026-11-28, left as is)
- Part of the BBRAM / MK48T02 test (FF823EB8...): BRAM byte tests (07B6, 07F5), oscillator stop bit (ST) check and restart, then FF82403C waits for a change of the seconds register (07F9; $1400000 guard, otherwise "MK48T02 (RTC) not working").
- FF824072: copies $68 bytes from FF8240BA onto the stack and calls them (`jsr (SP)`). That code clears CACR (caches off), waits for a seconds edge, then counts until the next edge: `D1 += 1`, inner loop `subq.l #1,D2 / bne` of $4A1C = 18972 turns, then compares the seconds.
- Back in ROM: MHz = D1 / 4 (divu.w), converted to BCD (FUN_ff812bde, so 99 at most), put in byte 2 of D7 ($50 in byte 1), then stored at FF8230B6 in BRAM 0743 (0742 = fail flag). If VMEchip FFFE2021 bits 0-3 are not 0 and the value is above $25, bit 4 of BRAM 076D (board configuration) is set.
- The formula assumes 250 000 cycles per outer turn, i.e. 13.2 cycles per `subq.l` + `bne` pair: a real MVME147 with the cache off and code fetched from DRAM with wait states.
- Measured at CPUFREQ 16 MHz, turbo off: the call lasts 32 130 836 cycles (2.0 s: one second to reach the edge, one second of measurement), 5 225 882 instructions, D1 = $55 = 85 -> "CPU running at 21 MHz". The emulator counts 16 000 000 / 85 / 18972 = 9.9 cycles per pair (roughly cache-hit timing, wait states not modelled), so 147Bug shows about 1.33 x the configured frequency (99 above ~75 MHz). Deterministic; NetBSD calibrates DELAY() itself on the PCC with the cache on and does not use 0743.
- Decision: left as is (display only, consistent measurement). A penalty of ~1.6 cycles per instruction while CACR.EI = 0 would give the real value, but would change the 147Bug timing and the trace reference.
- Remaining small variation: outside RTC_FIXED the MK48T02 follows the host clock (rtc_now_ms = SDL_GetTicks), so a host delay during the measured second lowers the count a little. Making the RTC follow emulated time (resynchronised to the host outside 147Bug) would be an io.c-only change; not done.

## Source layout (S1-S6, 2026-11-26; comments in English since s16, 2026-11-27)
- Flat layout with prefixes; moves without logic changes; each step checked with gcc + clang, identical __ops tables, exported symbols, user-side reference trace.
- Inlining constraints: ea30.h and mem30.h stay inline headers; _QG_/_QF_ in the same file as the _OP_; doOp30 in the same file as the loop.
- Core files:
  - cpu30.h: MC680x0, EA/EAV/OP, OPF0/OPP0, API Cpu30_* (InitOps, Reset, DoOp, RunFor, UpdateSSP, DumpRam, Disassemble).
  - cpu30_int.h: debug options, vectors V_*, stack macros, `#define cpu`, exception30/desass30/finish30 (cold).
  - cpu30_exec.c: Cpu30_Reset, doOp30 + Cpu30_RunFor, Cpu30_DoOp, PROFILE_OPS/POLL/DOOP.
  - cpu30_exc.c: exception30, frames, _OP_stop30/_OP_rte30/_OP_moves30.
  - cpu30_ops.c/.h + cpu30_qf.inc: operations, _QG_, _QF_, Cpu30_UpdateSSP, _OP_cmp2 (CMP2/CHK2, s7).
  - cpu30_decode.c: decodeOp, OPD/EAD, qg_bind, op_pack, Cpu30_InitOps.
  - cpu30_debug.c: svg, desass30, finish30, Cpu30_DumpRam; cpu30_disasm.c: Cpu30_Disassemble.
  - mem30.h/.c, ea30.h/.c; mmu30.h/.c (Mmu30_Translate, FindTranslate, Test, Load, AtcFlush, AtcFlushAll, ReadReg, WriteReg, DecodeFc, and since s35 Mmu30_DebugWalk / Mmu30_DebugAtc for the debugger); mmu30_ops.c (PMMU instructions, Mmu30_DecodeOp0, _QOP_pmmu0).
  - fpu881.c/.h: Fpu_Reset, Fpu_DecodeOp0, _QOP_fpu0, Fpu_SaveFormatWord; 68881/68882 frame sizes chosen at run time (System.is68882).
  - build_options.h (s17-s21): TRACE_MODE and the trace / profiling options and file names.
- s16 (2026-11-27): user clean-up (dead `#else` branches of NEW_LOGICAL, empty functions, unreachable lines, debug fprintf, hard-coded LoadDevice in main.c) + all comments translated to English + explicit `<string.h>` in scsi.c and `<ctype.h>` in scsi_disk.c. Code identical once comments are stripped. Remaining French text: a few fprintf messages (system.c TRACE_HASH and FPU, cpu30_decode.c InitOps, cpu30_exec.c PROFILE_POLL).
- s17-s21 (2026-11-27): build_options.h + TRACE_MODE (s17, s18, s21), CD-ROM READ DISC / TRACK INFORMATION (s19), pty control characters (s20), serial view restored after the UI (s21).
- s22-s36 (2026-11-27/28): debugger (see debugger.md); s36 also extends the turbo cut-off to the 147Bug code in low RAM (system.c).

## Serial scheduler (s72)
- `Serials_Do()` is called when `System.cycles >= System.Io.Serials_next` (absolute deadline, was a 1000-cycle countdown serving one channel per call, i.e. each channel every 4000 cycles, with a drift during STOP). Each call serves the four channels and sets the next deadline: end of the character being shifted out, arrival of the next received character (one character time after the previous one), or the next look at an empty terminal input queue (about 1 ms of guest time). Register writes, data reads, resets and injections call `scc_kick()` (deadline 0: service at the next instruction), so a character written by the guest starts at once and its TxIP comes at the same time. The interrupt state of a chip is recomputed only when one of its channels changed.
- Measured: characters exactly `f x 10 / SERIAL_BAUD` cycles apart (harness, 2864 cycles at 33 MHz / 115200); `make kern_tc.o` 25.96-26.66 s (slightly faster: fewer calls at idle).
- s71 (no behaviour change, trace identical): per-instruction peripheral service factored into `io_after_op()` (always_inline, identical code), dead commented copy of Cpu30_RunFor removed from system.c, `System_FreqEff()` helper in system.h.

## Next leads
- H6 (on hold): single deadline counter in the loop (PCC, LANCE, serial); Io_Read/Io_Write must flush pending cycles before touching registers.
- Threaded dispatch (musttail at the end of each fast function): classic 10-30 % gain, but a loop rewrite.
- Per-instruction initialisations (s/d addr, data2, result): only after auditing each function.
- Fast-forward during STOP.
