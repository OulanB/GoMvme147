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
- STOP during a SCSI command: `System.dcycles += System.Io.Scsi.active ? 8 : ...;` (the WD33C93 advances one step per "instruction", DMA 1 byte per tick: otherwise ~27 KB/s while the CPU waits for the disk).
- STOP fast-forward (B3, s87, 2026-12-22): written and measured, then **dropped** by decision. It jumped a STOP pass to the nearest PCC / LANCE / serial deadline: idle passes ~50x fewer (669 k -> 13 k on the Linux `rootdelay=4` run), i.e. ~1 % of all passes of that run (host time gain not measurable in the sandbox), it changed every reference and it made the CPU loop know each device deadline. With B1 it would be a few lines (`dcycles = next_event - now`) if ever wanted, except while SCSI is active (next_event = 0 there).

## Single device deadline (B1, s88, 2026-12-22)
- Before: io_after_op added the cycles of each instruction to the PCC (tcycles) and LANCE (acc) counters and tested three deadlines plus SCSI after every instruction. Now: `if (System.cycles >= System.Io.next_event) Io_Service();`.
- io.c is the single door between CPU and devices (future SMP I/O lock): `Io_Sync()` counts PCC / LANCE time up to System.cycles (`Io->synced`), `Io_Reschedule()` recomputes next_event = min(Serials_next, next PCC overflow from `Pcc_CyclesToEvent`, synced + LANCE budget - acc, 0 while SCSI is active), `Io_Service()` serves PCC, LANCE, serial, SCSI in the old order then reschedules. Io_Read / Io_Write (outside BRAM / RTC) do Sync, access, Reschedule; Cpu30_RunFor / RunForDebug do Sync + Reschedule at the start of a slice and Sync at the end (turbo servo reads tcycles); scc_kick also sets next_event = 0.
- Rule: next_event may be early (0 is always safe, Io_Service is a no-op for a device not due) but never late.
- Trace identical by construction: a register access happens with System.cycles = start of the instruction, i.e. the state the old code had after the previous instruction; events fire after the same instruction as before. Checked in the sandbox: 147Bug reference n6, Linux boot to panic, Linux with rootdelay=4 (68 % stopped): all PASS against the pre-B1 traces.
- Measured (callgrind, instructions): io_after_op was ~4.4 % of all instructions on a Linux boot (5.9 % without the trace hash); B1 saves 3.6 % of the total there (4.8 % without the hash), 1.8 % on a 147Bug polling run; the door (Sync + Reschedule on each device access) costs about 0.2 %. Wall time to be measured on the M4: in the sandbox the noise (+-20 %) hides any difference.
- Review (2026-12-22, evening): B1 also checked with a real SCSI + LANCE load in the sandbox (Linux on a small ext2 disk with a test init: 3 x 4 MB written, synced, read back, 600 UDP frames sent, sleeps): 556 M passes, 2122 check lines identical to s86; 3.4 % fewer host instructions. LANCE receive is still not covered by any trace (NET_OFF).
- **Validated on the M4 (2026-12-22, gcc 15.2, references unchanged, one run each)**, MIPS s86 -> s88: netbsd-bug242 65.8 -> 69.2, netbsd-bug250 60.5 -> 66.6, os9 74.9 -> 78.5, linux 59.6 -> 65.2 (+5 to +10 %).
- What the CPU loop still read from the devices after B1: `irq_dirty`, `irq_src`, `irq_il` before each instruction, `System.Io.vector` at the IACK (these four moved to the CPU in s89, below), `Scsi.active` in STOP. The SCSI delays (`card->delay`, `timeout`, `dev[].timer`) count instructions, not cycles, so next_event is 0 for the whole command.
- Measured for the next steps: `cpu` as a pointer reloaded from a global (worst case for SMP step 1): +1.0 % (x86-64, gcc).
- Side finding: on the 147Bug run ~10 % of instructions are in BRAM / RTC reads (updateRTC, rtc_now_ms), not concerned by B1.
- SERIAL_BAUD in the config (default 19200, 0 = instantaneous); 115200 is enough for a responsive console.
- Title (once per second): serial view ("Serial 0 (console)" for channel A), MHz outside STOP, MIPS, load % (share of cycles outside STOP), (turbo) or (trace). The serial view in use is restored when leaving the UI (s21).

## SMP step 1 (one instance per CPU, traces identical at each step)
- **s90 (validated on the Mac 2026-12-23: 4 references with gcc and clang, ATC view, watchpoints)**: ATC and page cache moved from globals (p30_atc*, pc30, pc30w, pc30_gen, pc30_code) to one structure, `CPU30_MMU` (mmu30.h), instance `System.Mmu`, used as `Mmu->...` in mem30.h / mem30.c / mmu30.c. Not in MC680x0, which the debug code copies as a whole.
- Speed on the M4 VM, s89b / s90, MIPS, means of 2 or 3 alternating runs: gcc 15.2 bug242 71.3 / 71.6, bug250 64.6 / 64.4, linux 59.1 / 58.9, os9 75.5 / 75.1; clang bug250 58.8 / 59.5, linux 53.2 / 53.4: neutral. Place in SYSTEM tested (next to cycles, after Fpu, at the end): no significant difference.
- s90 on the Mac (author, one run each), MIPS s89b -> s90, bug242 / bug250 / os9 / linux: gcc 15.2 70.6 / 67.6 / 80.3 / 66.1 -> 69.9 / 67.2 / 79.6 / 65.8; Apple clang 21 66.2 / 64.4 / 72.1 / 62.3 -> 64.6 / 62.4 / 70.9 / 59.9 (noise: s91 is back to 66.3 / 64.2 / 72.8 / 61.7); `make kern_tc.o` 24.78 s.
- **s91 (validated on the Mac 2026-12-23, gcc 70.3 / 67.5 / 79.7 / 66.0, clang 66.3 / 64.2 / 72.8 / 61.7)**: the working variables of fpu881.c (xf, g_src, g_read_xf, g_dst, g_abort) are now fields of MC68881 (xf, src, readXf, dst, abort); `fpu` is `&System.Fpu` instead of a static pointer.
- s91 checks: traces identical on the disk + LANCE test and on a new FPU test (Linux test init: 300 000 random operations over the rounding modes and precisions, 20 000 more with exceptions enabled, 11 273 SIGFPE). Speed neutral on the M4 VM, including a pure FPU loop (s90 / s91: gcc 42.4 / 42.1 MIPS, clang 31.0 / 31.3).
- **s92 (validated on the Mac 2026-12-23, gcc 69.7 / 67.0 / 79.5 / 65.4, clang 65.7 / 64.4 / 72.3 / 61.5, `make kern_tc.o` 24.37 s real, 19.89 user, 4.39 sys)**: dcycles, bus, lastMEM, lastRW moved from SYSTEM to the end of MC680x0 (`cpu->bus`...; `System.Cpu.bus` outside the core), and the slice loop rewritten (next point). bus_peek (debugger) and cycles (board time) stay in SYSTEM. cpu30_qf.inc is changed too: its generator (tools/gen_qf2.py) is lost (neither in the repository nor on the Mac): the .inc is now edited by hand, or a new generator is to be written if the list of combinations changes.
- **Slow / fast state of the instruction loop, explained (s92)**. Cpu30_RunFor kept a countdown of the cycles in a local variable. When the compiler puts it in x20, the op functions save and restore it with x19 (`stp / ldp x19, x20`); x19 holds the address of System, so every access of the next instruction waits for the cycle count of the current one. Cost on the M4 without the trace hash: 5 to 18 %. Slow: s89, s92 before the fix, s91 built with -O2; fast by luck (countdown in x21): s88, s89b, s91. Fix: no countdown, `slice_goes_on(end)` compares System.cycles with a constant; stop_cycles is updated in memory, only in STOP. Same instructions executed, traces identical.
- Ruled out by test: code alignment and address, place of the fields, the trace hash itself.
- **Rule**: in the loop, no local variable that depends on the cycles and survives the call of the op function.
- s92 speed (M4 VM, means of 2), MIPS s91 / s92, bug242 / bug250 / linux / os9: gcc 15.2 72.2 / 63.9 / 57.8 / 76.5 -> 72.8 / 62.2 / 58.1 / 76.2 (one bug250 run at 60.0, the other at 64.3); clang 60.7 / 58.4 / 53.8 / 68.5 -> 63.1 / 61.0 / 54.8 / 69.3. Without the hash, gcc, bug250: s92 before the fix 60.5, after 73.5, s91 73.7.
- s92 checks: traces identical on bug242 and bug250 complete, os9, linux (against s88), disk + LANCE, FPU test.
- **s93 (2026-12-23; the 4 references pass on the Mac, gcc 71.0 / 68.0 / 81.1 / 65.2, clang 65.8 / 64.0 / 73.2 / 61.3; `make kern_tc.o` 24.35 s real, 19.85 user, 4.40 sys; a first figure of 26.29 s was taken while a benchmark was running on the same Mac), end of SMP step 1**: `struct CPU30` (system.h) = Cpu (68030) + Fpu + Mmu, everything private to one CPU. Every function of the core that uses it (370, cpu30_*, ea30, mem30, mmu30*, fpu881, bus) receives `CPU30 *c30` as first parameter; the operations have the type `void (*)(CPU30 *, const OP *)` (Top68k), the signature planned for B2. In the core `cpu`, `fpu` and `Mmu` are macros on c30: the body of the functions is unchanged. The board, the debugger and the disassembler use `CPU0` (= &System.cpu0), the only instance today. Converted by a script (not in the repository), no change of logic.
- s93 checks: traces identical in the sandbox (disk + LANCE, FPU test, 147Bug n6, injected ABORT) and in the M4 VM (os9 complete, bug242 and bug250 over 537 M passes); builds with the profiling and trace options.
- s93 speed (M4 VM, the machine was busier than usual, runs vary by 5 to 10 %), MIPS s92 / s93, gcc 15.2, means of 3: bug242 71.6 / 70.6, bug250 62.5 / 64.0, os9 72.1 / 75.4. Without the hash, means of 2: bug250 gcc 70.3 / 74.3, clang 72.1 / 73.4; linux gcc 64.7 / 65.3, clang 65.9 / 64.1. No loss visible.
- Still global, for the SMP steps: Io_Interrupt / Io_IrqChanged (they act on CPU0), System.cycles (board time), the FPU model flags (is68881 / is68882) and CpuId, the debugger, and `System.Io` accesses from bus.c (the future I/O lock).

## B2 (chained dispatch): prototype measured, no gain (2026-12-23)
- Complete prototype on s93: the generated functions (_QG_, _QF_), Bcc / BRA / BSR and MOVEQ end with the prologue of the next instruction and a `musttail` call; back to the loop for anything unusual (event due, end of the slice, interrupt, exception, STOP, trace, debugger). Traces identical (disk + LANCE, FPU test, 147Bug).
- M4 VM without the trace hash, MIPS s93 / prototype: gcc 15.2 bug242 79.0 / 80.1, bug250 73.9 / 71.2, linux 67.8 / 64.5; clang bug242 76.7 / 78.0, bug250 71.0 / 71.6, linux 65.0 / 64.2 (means of 2 or 3). From -5 to +2 %: not worth the code. The 10-30 % usually quoted for this technique does not apply here.

## Interrupt input of the CPU (s89 / s89b, validated on the M4 2026-12-23: gcc 15.2 70.6 / 67.6 / 80.3 / 66.1 MIPS for bug242 / bug250 / os9 / linux)
- `CPU_IRQ irq` in MC680x0 (cpu30.h): `changed`, `level`, `vector`. It is the only interrupt state the CPU loop reads (replaces irq_dirty, irq_il and vector of the IO structure; irq_src stays on the board side). Kept by a CPU reset. For SMP: one input per CPU, the board chooses which one to interrupt.
- Board side: `Io_IrqChanged()` (io.h) when a source, mask, level or vector changes; `Io_Interrupt()` rescans if `changed`, and rereads the serial vector when the source is the SCC.
- CPU side: one test before each instruction, `irq.attention != 0`: a 32-bit word that overlays `changed`, `level` and `last` (level seen at the previous instruction, ex I210); 0 = nothing pending. Otherwise Io_Interrupt(), then level 7 on the edge or level > mask. `newI210` and `I210` removed.
- **s89 -> s89b (2026-12-23)**: s89 read the three bytes separately (`changed | level | I210`). Fewer host instructions, but 4 to 10 % slower than s88 with gcc 15 on the M4 (seen by the author, reproduced), neutral with clang, faster with gcc 11. Code alignment and the place of the fields in the structure were ruled out by test; a single 32-bit load removes the loss (by luck: it changed the register allocation, see the slow / fast state in the SMP section).
- Measured on the M4 (Linux arm64 VM, alternating runs, 537 M passes, OS-9 full), MIPS s88 / s89 / s89b, gcc 15.2: bug242 69.6 / 66.4 / 71.9; bug250 62.8 / 56.8 / 65.0; linux 58.6 / 52.6 / 58.6; os9 73.1 / 68.4 / 76.1. clang (zig 0.17), bug250: 58.2 / 58.8 / 58.7.
- **Method**: instruction counts (callgrind, x86) do not predict the speed on the M4. Any change of the instruction loop must be timed there, old and new binaries alternated, with gcc 15 and clang.
- Checked in the sandbox (s89 and s89b), traces identical to s88: 147Bug n6, Linux rootdelay, Linux with disk and LANCE (556 M passes), and 147Bug with three injected ABORTs (level 7 at SR 2700, not covered by the regular references). 2.3 % fewer host instructions than s88 on the Linux disk run (3.1 % without the trace hash).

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
- 2026-12-23, after s88-s90 (author, turbo): **24.83 s** real, 20.23 user, 4.49 sys (25.96-26.66 s after s72).
- 2026-12-23, s92 / s93: 24.37 / **24.35 s** real.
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
