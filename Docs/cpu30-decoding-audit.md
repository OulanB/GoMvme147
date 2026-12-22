# GoMvme147: audit of the 68030 disassembler and decoder (2026-11-26, s7)

Translated from French on 2026-12-22. This note records the s7 audit and what it fixed; later changes are listed at the end.

## Method (sandbox)
- Harness: Cpu30_InitOps, then Cpu30_Disassemble on all 65 536 opcodes (PeekWORD / PeekDWORD stubbed, System.CpuId = 3, is68881), with extension words 0000 / D3A5 / 9C41 / FFFF…; validity (vector of `__ops`) and expected length (from the EAs of the OP) compared. Bcc, DBcc, PACK / UNPK: expected differences.
- FPU / PMMU: the second word swept (65 536 values) for F200, F210, F000, F010… and compared with `__opsf_0` / `__opsp_0` (vector). The CPU tables are permissive for EA modes (checked at run time in `_QOP_fpu0` / `_QOP_pmmu0`); remaining differences: FMOVEM E000 / E800 outside -(An), PMMU on Dn / (An)+ / -(An).
- The disassembler needs System.CpuId = 3 (otherwise it decodes as a 68000).
- After s7: disassembler and `__ops` agree on every opcode (except F000-F03F, which depend on the extension word).

## Fixed in cpu30_disasm.c (s7)
- Crash: PMMU register outside the table (`mmu30_reg[7]`) -> "P?".
- Group 0, bits 7-6 = 11: CMP2 / CHK2 never recognised (shown as ORI.L / ANDI.L), CAS2.B (0AFC) accepted, ORI / ANDI / EORI with size 11 not illegal.
- BTST Dn,#imm rejected; CMPI.B (d16,PC) / (d8,PC,Xn) rejected; CMPI #,#imm accepted in .W / .L.
- FMOVECR never recognised (test `eas.imode == 0` instead of the EA field); aligned on the CPU (EA field ignored).
- FMOVE FPn,<ea> and FMOVE(M) FPcr: unused bits ignored as the CPU does; unassigned opmodes ("FOPxx") -> LINEF as the CPU does.
- FScc: size .B, modes (xxx).W / (xxx).L accepted; FDBcc without size; FSAVE: control alterable or -(An) (it accepted Dn, An, (An)+).
- PMOVE TTx: bits 7-0 not zero -> LINEF (as the CPU does).
- Syntax: MULx.L Dh:Dl, DIVx.L Dr:Dq (64-bit form missing), BFINS Dn,<ea>, PACK / UNPK …,#adj.
- `fprintf(stderr)` removed on reserved EA encodings (noise in the debugger).

## Fixed in the CPU decoder (s7, reference trace conforming on 2026-11-26)
- cpu30_decode.c, group 0 bits 7-6 = 11 rewritten: CAS2 only .W / .L; CAS; CMP2 / CHK2 (control EA, PC-relative included, 3 sizes) now reached (before: executed as ORI.L / ANDI.L, or illegal in .L); CALLM / RTM and size 11 of ORI / ANDI / SUBI / ADDI / EORI / CMPI -> illegal (except BSET #).
- CMPI: `ill_op = false` instead of true -> CMPI #,An and mode 7 reg 5-7 used to run as `_OP_nil`; now data modes except #imm (PC-relative allowed).
- TST .W / .L: mode 7 reg 5-7 illegal.
- Tables: only these codes change (checked by a difference of `__ops` between S6 and S7).
- `_OP_cmp2` rewritten: lower bound read before the operation (d.data), upper bound at ea + size; Dn compared on the size, An with bounds sign-extended to 32 bits; Z = equal to a bound; C = (Rn - lower) > (upper - lower) modulo 2^n (valid for signed or unsigned bounds); N, V unchanged (undefined); CHK2 -> vector 6 if C. stderr messages removed. Not exercised by a dedicated test yet (not used by NetBSD / 147Bug).

## Turbo and 147Bug (s7, validated 2026-11-26)
- system.c: effective turbo switched off while the PC is in the 147Bug ROM (FF800000-FF83FFFF), tested once per 1 ms slice (no cost in the instruction loop).
- Validated: direct start in turbo, 147Bug shows "CPU running at 20 MHz", RTC intact (no more "oscillator is stopped" nor detection error); NetBSD then calibrates in turbo: "585.0MHz MC68030", clock0 delay_divisor 14 (DELAY() calibrated for the turbo speed: longer in emulated time when back in normal mode).
- Measurements (turbo, `make kern_tc.o`): S6 26.52-26.78 s real warm (20.2 user), 32.45 s cold, peaks 590 MHz / 101 MIPS; S7 26.95 s warm, 32.58 s cold. Normal mode at a fixed 200 MHz: 69 s, 33 MIPS -> turbo ≈ 510 MHz equivalent.

## Wait loop 4A28 / 6AFA (PROFILE_POLL, 2026-11-26)
- Option PROFILE_POLL (cpu30_exec.c, off by default): after each TST.B d16(An), counts per (PC, address read): physical address, SR, number of reads with bit 7 = 1, last value; file MVME_POLLSTATS (default pollstats.txt).
- Result: the loop is in the 147Bug ROM, routine FUN_ff81da10 = delay of D0 milliseconds (PCC timer 1 reloaded with FF60 = 160 counts at 160 kHz = 1 ms; TST.B $18(A0) / BPL on FFFE1018, the timer 1 interrupt control register, bit 7 = INT, write 0x88 = clear + IEN, level 0; SR 2710; exit with RTD #4). 23.5 M reads, 10 000 ticks = 10 s of delays at start-up (mostly the autoboot wait). No wait loop in NetBSD.
- The ~350 M of the opcode statistics (R2 / R3) came from this loop run in turbo (before turbo was switched off in the ROM). Normal behaviour. Skipping the wait would not save real time in normal speed (paced on the host): left as is.

## Devices and STOP (analysis 2026-11-26)
- Only the WD33C93 advanced one step per call (hence STOP at 8 cycles while SCSI is active). The LANCE (deadlines counted down with an accumulator) and the serial ports (absolute dates in System.cycles, character time from freq_eff) were not affected.
- Serial granularity at the time: Serials_Do served one channel per call every >= 1000 cycles, so each channel was seen every ~4000 cycles (4800 in STOP); at 115200 baud / 33 MHz (~2900 cycles per character) the rate topped out around 60-70 %. In STOP, Serials_cycles lost 200 per pass (-1200, +1000), giving a burst of calls on wake-up. Fixed later by the s72 serial scheduler (see below).

## Terminals and paste (s9, s10, validated 2026-11-26)
- Characters lost when pasting a large text on the pty: not in the emulator (the pty is read only when there is room, the SCC FIFO is fed only when empty) but in NetBSD without flow control (tty queue flushed at the high-water mark, "zstty0: ibuf floods", IMAXBEL bells).
- s9 (serial.c / .h): the terminal side honours RTS: no character sent while the driver drops RTS, only if RTS has been asserted at least once since reset (field rts_seen, so 147Bug is not blocked). RTS stays looped back on CTS, without an Ext/Status interrupt. Validated with `stty crtscts` in NetBSD (in ~/.profile, or the rtscts flag in /etc/ttys). Remaining limit: a line longer than MAX_INPUT in canonical mode (NetBSD limit).
- s10 (terminal.c): Terminal_Draw copies the screen (TERM_CORE, ~7 KB) under the lock, then draws without the lock: the emulation thread is no longer blocked in Terminal_Send / GetInput during SDL rendering (pty + SDL was slower than pty alone). Validated.
- Lead: a slight "reaction time" when going from idle to full load in turbo (the time base catches up by half per slice); to instrument if it becomes a problem.

## Later changes (summary, 2026-12-22)
- s36: turbo also off for a supervisor PC below $8000 (147Bug code copied into low RAM), so the "CPU running at" value is the same in turbo and normal mode. s66: `BUG_FREQ_MAX` caps the frequency while 147Bug runs (147Bug 2.43+ RTC check). See emulation-thread-turbo.md and configuration-guide.md.
- s61-s62: RTS/CTS flow control towards the guest applies only while DTR is asserted.
- s72: serial scheduler with one absolute deadline serving the four channels and exact character times (emulation-thread-turbo.md, "Serial scheduler").
- CMP2 / CHK2 are still not exercised by a guest test.
