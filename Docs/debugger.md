# GoMvme147: 68030 debugger (complete: D1, D3, D4a, D4b, MMU and FPU views; s22-s38, hist save s45, 2026-11-29)

## Files
- debugger.h / debugger.c: execution control, window, views, commands, symbols, I/O, MMU and FPU views.
- cpu30_exec.c: `Cpu30_RunForDebug(cycles)` = copy of the Cpu30_RunFor body with `Dbg_BeforeOp()` / `Dbg_AfterOp(wasStopped)` around each instruction. Cpu30_RunFor itself is unchanged.
- system.c (emulation thread): `Dbg_SliceMode()` at the start of each 1 ms slice; config keyword `SYMBOLS` (System.symFile), written by Save Config when set.
- main.c: F10 toggles the window; events of the debugger window are routed to `Dbg_Event`; `Dbg_Draw` at 25 Hz; closing the main window quits even if the debugger is open; `Dbg_LoadSymbols(System.symFile)` before System_StartEmu.
- terminal.c/.h: `Terminal_FontTextures(renderer, &normal, &inverse)` and `Terminal_GlyphSrc(c)` so another window can use the terminal glyph atlas.
- cpu30.h / cpu30_exc.c (D3): `excCount` in MC680x0, incremented by exception30 (stop on vector).
- mem30.c (D3): watchpoint support in getData30 / putData30 / fetchOp30 and the page cache (see below).
- cpu30_disasm.c (D4a): `Disasm_Symbol` hook used by append_pc; the old Atari ST label table (D_PAL0, M_CONFIG... at $FFFF8xxx) removed.
- serial.c/.h (D4b): `Serial_Peek(s, chan, reg, &valid)`; vmechip.c/.h (D4b): `VmeChip_Peek(reg)` (VmeChip_Read split into the pure `vme_reg_value` + its side effects, behaviour unchanged).
- mmu30.c/.h (s35): `Mmu30_DebugWalk(fc, la, write, &info)` and `Mmu30_DebugAtc(i, &entry)`; the walk log also records, for each descriptor read, the step (FC / TIx / indirect), the level and the index (no cycle change).

## Execution control
- Slice modes: FAST (normal Cpu30_RunFor, no debugger cost), DEBUG (Cpu30_RunForDebug: tracing, breakpoints, proceed target, vector stops, watchpoints or `hist on`), HALT (stopped).
- HALT: the thread parks (`Dbg_Park(true)`), sleeps 2 ms per pass, and resets its time references like System_Pause: no catch-up on resume. Emulated time only stops, never goes back; the guest kernel clock lags behind; the MK48T02 follows the host clock (or emulated time with RTC_FIXED). Title shows 0 MHz while halted.
- States (SDL_AtomicInt): RUNNING, STOPPING (request), STOPPED (set by the emulation thread with a reason), STEPPING (n instructions). Each stop also increments `stop_seq` (after DBG_STOPPED): Dbg_Draw shows "stopped: <reason>" when the sequence changed, so a run that starts and stops again between two redraws (40 ms, e.g. F5 on a breakpoint inside a short loop) is not left showing "running" (s33).
- Breakpoints: up to 16 logical PC addresses, checked before execution, not while the CPU is in STOP; `skip_once` ignores the resume PC. STOP passes do not count as trace steps. CPU HALT stops the debugger. Odd addresses are refused by `br` and `g addr` (s34); `rs pc` still accepts one (deliberate address error, as 147Bug does in its CPU tests).
- Proceed (`p`, F8): over BSR, JSR, TRAP #n, TRAPV, TRAPcc and DBcc (s35: runs the loop to its end) with a temporary breakpoint at the next instruction; otherwise a single trace.
- Closing the debugger window resumes execution (breakpoints kept); a stop reopens the window.
- Guest DDB (compiled in the O2S kernel) is entered with ABORT (NMI level 7) and `c` continues: no conflict, the debugger never patches guest memory.

## D3: stop on vector, watchpoints, history
- Stop on vector (`bv`): Dbg_BeforeOp saves cpu->excCount; Dbg_AfterOp stops if it changed and the bitmap has lastVector. The stop is after the exception frame is built: PC = handler, the memory pane (follows A7) shows the frame. Reason: "vector N (name), instruction at X".
- Watchpoints (`wa`, up to 8, logical data addresses, r / w / rw): the hit is recorded during the access, the stop happens after the instruction (an access cannot be interrupted in the middle). Message: the access made by the instruction and the watched range, e.g. `read .L 00006000 (watch 6000+1) at PC 04032D14`, `write .W 00003002 = 1234 (watch 3000+4) at PC ...`. The size (.B/.W/.L) is the instruction's access, not the watch length: a 1-byte watch triggers on any access that overlaps it. Works on I/O addresses too (e.g. `wa FFFE0743 1 w`, `wa FFFE07F9 1 r`, used to find the 147Bug frequency measurement).
- If the watched access (or the instruction) took an exception, the reason says so: `... -> vector 2 (bus error)`. Typical case: a page fault (first access: PC is in the kernel fault handler, frame on the supervisor stack); after the kernel maps the page, the restarted instruction hits again without exception.
- Code pane after a watchpoint stop: the instruction that made the access first (`!`, red, disassembled in its own code space, "(user code)" when the handler runs in supervisor), then PC (`>`), with a `...` separator when not sequential.
- **Exactness**: watched granules keep their page-cache slot (same evictions as without the debugger), their tag gets PC30_WATCH (0x08, inside the granule mask, never matched by the inline paths); getData30 / putData30 / fetchOp30 match it (pc30_lookup_w), test the watchpoint, then behave exactly like a cache hit (same cycles, no Mmu30_Translate, so the ATC LRU is unchanged). `wa` / `nowa` set / clear the bit on the valid entries (Mem30_WatchUpdate), no flush. A first version that removed watched pages from the cache (and flushed it) changed the ATC LRU, the table walks and the cycles: the trace diverged quickly with `wa 6000 r`.
- Instruction history (`hist [on|off]`): ring of 256 (PC, SR) recorded by Dbg_BeforeOp in the debug loop; shown in the code pane (oldest first, U/S, PC, SR, code); `on` keeps the debug loop to record continuously; `d` returns to the disassembly.
- `hist save [file]` (s45): writes the recorded entries as text, oldest first: S/U, PC, SR, disassembly and kernel symbol of each PC, with a header giving the number recorded and the cycle count. Default file `~/MVME/dbg_history.txt` (`~` expanded); only while stopped. Use `hist on` before the run so that the ring is filled. Used to analyse the OS-9 RomBug SCSI booter (s46 / s47).
- Limitation: DMA accesses (SCSI, LANCE) do not go through getData30 / putData30 and do not trigger watchpoints.

## D4a: kernel symbols (GNU ld map file)
- Config: `SYMBOLS /path/netbsd-O2S.map` (no spaces in the path, like LUNn), loaded at start-up ("Debugger: 7653 symbols, 610 object files from ..." on stderr, or the reason of the refusal).
- `sym file.map` loads (and updates System.symFile), `sym` alone opens a file dialog (callback may run on another thread: the path is loaded by Dbg_Draw, emulation parked), `sym off` / `sym on` stop / resume using the table (kept in memory; disassembly redrawn), `sym check` reads the string at the `version` symbol of the running kernel (does the map match it?).
- Configuration UI (s53), Debugger window: the SYMBOLS path (text field, Load… dialog, Clear) and the number of symbols loaded. Applied when leaving the UI, emulation paused: a new file is loaded with Dbg_LoadSymbols (invalid file: refused, previous table kept, message in the Session status line), an empty field calls Dbg_ClearSymbols (table freed, SYMBOLS no longer saved).
- Under OS-9 the NetBSD names are meaningless (the OS-9 kernel and its modules sit at the same low addresses): `sym off`, or leave SYMBOLS out of the OS-9 config file.
- Validity: text file, "Linker script and memory map" part present, at least 100 symbols, at least one .text section; otherwise "not a valid kernel map file (reason), nothing loaded" and the current table, if any, is kept. A map of another kernel cannot be detected at load time (kernel not in memory yet): `sym check`.
- Parsing: after "Linker script and memory map": symbol lines `0xADDR  name` (indented, nothing after the name: assignments and PROVIDE skipped), and ` .text  0xADDR  0xSIZE  file.o` section lines (object files, path stripped).
- Lookup (supervisor code spaces only: user processes reuse low addresses): greatest symbol <= address within 64 KB; if the address is in a .text section that starts after that symbol, the object file is shown instead (`pcc.o+$8`): static functions are not in the map. Several symbols at the same address (busaddrerr2030 = buserr2030 = addrerr2030): stable sort, the first in file order is used, the "name:" line shows all aliases.
- Uses: `<name+$off>` after branch targets, (d16,PC) and absolute .L addresses in the disassembly; a "name:" line before the first instruction of a kernel function; "PC in <name+$off>" on row 1; names in expressions; `ln expr`.
- Expression terms: register name first (a2 is A2), then symbol, then hex (`$` forces hex: $add = 0xADD).

## D4b: I/O registers ("ghost" read)
- `io pcc | vme | scc0 | scc1 | scsi | lance | rtc | bram` replaces the memory pane and most of the code pane by the named registers of a device, each at its own width (.B, .W, .L, .24 for the WD33C93 transfer count); `io` (or `d`) returns. Values only while the emulation is parked.
- The I/O, MMU and FPU views keep 5 lines of code (following PC) above them, so F7 / F8 remain usable.
- No side effect: PCC = the real Pcc_Read inside a save / restore of the PCC state (0x26 / 0x28 / 0x2A refresh their status bit on read); VMEchip = VmeChip_Peek (VmeChip_Read clears the bus error status; its stderr trace is only compiled with DEBUG_VMECHIP since s50); SCC = Serial_Peek: RR0, RR1, RR10, RR12, RR13, RR15 (pure), RR2 without software acknowledge, RR3 = last IP image (no refresh), RR8 = oldest FIFO character without removing it ("--" if empty), plus WR1, WR3-5, WR9-15 and the register pointer, channels A and B side by side; WD33C93 = stored registers (reading SCSI status would clear the interrupt) and the address register; LANCE = RAP, CSR0 decoded (ERR ... INIT), CSR1-3, init block address, mode, MAC, filter, rings, descriptors, timers; MK48T02 = clock registers (BCD) of the last clock update, date with year = register + 1968, oscillator state.
- `io bram` (s32): decoded 147Bug fields of the BBRAM (MVME147BUG manual, "BBRAM locations"): concurrent mode, VMEchip masks / vector / GCSR / board ID / checksum, CPU clock (BCD MHz, about 1.32 x CPUFREQ, see configuration-guide.md), console port, VBR saved by MEMFIND, board number and revision (e.g. 0147-01 rev A), offboard RAM start / end, onboard RAM end + 1, Ethernet address (08:00:3E + 3 stored bytes), switches (SST test, SCSI reset, grafix, diagnostic, self test), local SCSI ID, autoboot controller / device / string / switches, ROMboot direct address and switches, RTC flag, Bug/System; plus the serial port map.
- Plain memory dump of the BRAM: `m FFFE0000` (FFFE0000-FFFE0FFF, clock registers included, read from the stored array: no side effect). In the emulator only FFFE07F8-07FF are clock registers; FFFE0800-0FFF is plain storage (no mirror).
- Decoding the bits of the PCC / SCC / WD33C93 registers: set aside.

### I/O annotations in the disassembly (s31-s32)
- Each line of code gets `; name` when an effective address hits the I/O space (FFFE0000-FFFE4FFF): absolute .L addresses always; register based modes ((d16,An), (An), (An)+, -(An), (d8,An,Xn)) only on the PC line, from the current registers. Immediate device base addresses are marked (`PCC base`, `VMEchip base`, ...), LEA / PEA as "address of".
- Names: PCC registers (+byte inside wider ones), VMEchip, LANCE RDP / RAP, printer, SCC (channel / control / data), WD33C93 (data = the register currently addressed), RTC registers, and the BRAM through the 147Bug map (`BRAM CPU clock frequency`, `BRAM Ethernet address +$1`, `BRAM OS area +$100`, `BRAM SCSI jmp FUNNEL command +$2`; FFFE0800-0FF7: `BRAM +$xxx`).

## MMU view (s35, validated)
- `mmu` (walk of PC in the code space of the current mode, follows PC), `mmu addr [fc] [w]` (fixed logical address, fc 0-7, default 5 / 1 by mode; `w` = write access), `mmu atc` (ATC entries); `d` or `io` returns.
- Registers decoded: TC (E, SRE, FCL, PS with page size, IS, TIA-TID; "sum N" in red when PS + IS + TIx != 32), CRP / SRP (lower / upper limit, DT, table or page base; SRP marked unused when SRE = 0), TT0 / TT1 (address range from base / mask, FC base / mask, reads / writes / both, CI), MMUSR (B L S W I M T, N; result of the last PTEST).
- Table walk: one line per descriptor read: step (FC, TIA-TID, ind), index, physical address, value (short, or long as d0_d1), decoded: table address and size of the next level, page address, indirect target, limit (long formats), S, WP, U, M, CI. Then the result: PA with normal / early termination / indirect / root pointer is a page, WP, M, CI; or the fault (invalid, limit, supervisor only, bus error reading a descriptor); or MMU disabled / transparent translation / CPU space.
- ATC line: the entry the CPU really uses for that page (lpage -> ppage, B WP M CI), "no entry" (next access walks the tables), and a red "differs from the tables (no PFLUSH?)" when the ATC and the tables disagree.
- `mmu atc`: the 22 entries (fc, lpage -> ppage, B WP M CI, age = LRU ticks since the last use).
- No side effect: Mmu30_DebugWalk runs p30_walk in P30_MODE_PEEK (no U / M update), never loads the ATC, restores System.dcycles (descriptor reads add cycles) and System.bus; Mmu30_DebugAtc only copies an entry. Checked on the real mmu30.c (U bit and cycles unchanged) and on the guest: trace conforming.
- The register row shows CRP / SRP in Motorola order (limit / DT word first, then the table address).

## FPU view and exact extended values (s37, s38)
- FP0-FP7 on the register rows are computed from the exact registers (`System.Fpu.X[]`, FPX: 64-bit mantissa with explicit integer bit, 15-bit exponent), not from the approximate host copy `R[]` (a 64-bit double on arm64, which cannot hold the extended exponent range): 10 significant digits, e.g. `+1.189731495e+4932`, `NaN`, `-inf`, `-0`.
- `fpu` (`d` returns): model (68881 / 68882), state (reset = NULL frame, idle, busy register and next PC of the concurrent-execution emulation), pending or taken exception vector; FPCR (rounding mode, precision, enabled exceptions), FPSR (cc N Z I NAN, quotient sign and value, EXC, AEXC), FPIAR; for each register: sign/exponent word and mantissa in hex, class (normal, denormal, unnormal, zero, infinity, NaN, signalling NaN), value with 20 significant digits, binary exponent.
- Conversion: value = m x 2^e with e = biased exponent - 16383 - 63 (68881 convention, also for exponent 0, see fpu-68881-emulation.md; s38); m x 2^e (e >= 0) or m x 5^-e (e < 0) as a big integer in base 10^9 (up to ~11 500 digits), rounded half up; results cached per register (recomputed only when the register changes). "denormal" = exponent 0 with the integer bit clear; exponent 0 with the integer bit set is a normal number (2^-16383).
- Checked: pi = +3.1415926535897932385e+0, largest = +1.1897314953572317650e+4932, 0.1 = +1.0000000000000000000e-1, smallest denormal 0000 0000000000000001 = +1.8225997659412373013e-4951.

## Several CPUs (s96, 2026-12-23; the 4 references pass on the Mac)
- s98: with `SMP_THREADS 1` (one host thread per CPU, smp.md) the CPUs run in turn while the debugger traces or has breakpoints, vector stops, watchpoints or `hist on`; the threads come back when nothing is left. Stop, registers and snapshots work in both modes.
- With `NCPU` > 1, line 2 lists the CPUs: `[1r]` = the one shown; r running, s STOP, h HALT, - not started. Registers, code, memory, `mmu`, `fpu`, `rs`, `g addr` concern the CPU shown (memory read through its MMU).
- `cpu n` shows CPU n, F6 the next one, `cpu` alone tells the state. A stop shows the CPU that caused it; a stop asked by the user keeps the CPU shown.
- `br`, `bv`, `wa` apply to all the CPUs; `cpu only n` limits them to CPU n, `cpu all` goes back. The reason of the stop names the CPU.
- `t` and `p` count and stop on the CPU shown; the others run meanwhile. All the CPUs stop together.
- `hist` records all the CPUs in the order of execution, with the CPU number on each line.
- `io smp`: counter, state, interrupts, IPI, timer and start registers of each CPU. The disassembly names the controller registers.
- A stop, even in the middle of the turn of a CPU, does not change what is executed afterwards: 4 CPU trace identical to the reference after several hundred stops, traces and proceeds on all the CPUs.
- Dbg_BeforeOp / Dbg_AfterOp work on `Smp_Current`; the window on `Dbg_Cpu`. `linux go` always acts on CPU 0.

## Snapshots (s94, 2026-12-23; tested on the Mac: NetBSD 11.1, 768 MB, four mapped disks (28 GB), framebuffer; loaded in 0.3 s, RAM file 52 MB)
- `snap save name` / `snap load name`: the whole machine, to / from `~/MVME/Snapshots/name` (or a path). Works running or stopped (the emulation is paused meanwhile). `MVME_SNAPSHOT=name` in the environment starts the emulator from a snapshot; it exits with an error if it cannot be loaded.
- A snapshot is a directory: `state` (CPU, FPU, MMU, page cache, devices), `ram` (compressed, zero blocks omitted), `diskN.img` (copy of each disk; a clone on APFS, so little space is used), `info.txt` (readable summary).
- After a load the disks are **private copies**: the guest reads and writes them normally, but nothing is written to your disk images nor to the snapshot. The changes are lost at exit, even after a clean `halt`. They can be kept only by saving another snapshot.
- To put the changes back into the real images: `halt` in the guest, `snap save name2`, quit, then copy `name2/diskN.img` over the image (`cp -c` on APFS). This drops whatever was written to the image since the first snapshot.
- s94b: the SCSI window of the configuration UI shows such a disk as "private", "snapshot name: changes lost at exit"; its Save button is refused.
- `snap load` in a running session abandons that session like a power cut: shut the guest down first, or start with `MVME_SNAPSHOT`.
- Refused, with the reason and before anything is modified: other emulator version (structure layout), other ROMs, other RAM or framebuffer size, other SCSI devices, damaged or missing file. The disk "save" of the UI is refused for a disk that comes from a snapshot.
- Not saved: TCP connections of the host network (ssh sessions are cut), contents of CD-ROM and tape files (reopened at their path, so they must not change).
- TRACE_MODE only: `MVME_SNAP_SAVE="passes|name"` saves at a given pass during a run. A run restarted from it is compared with the rest of the reference.
- Files: snapshot.c / snapshot.h, plus one `X_Snapshot` function in io.c, lance.c, serial.c, net.c, fb.c, system.c for their static variables.

## Views (100 x 44 text grid, green, resizable window)
- Status line (state, reason, cycles, instructions, CPU STOP/HALT; the counters move right of a long reason), row 1: symbol of PC, PC, decoded SR, USP/ISP/MSP (R[16..18]), D0-D7, A0-A7, VBR, SFC, DFC, CACR, CAAR, IPL, last vector; TC, CRP, SRP, TT0, TT1, MMUSR; FPCR, FPSR, FPIAR, FP0-FP7 (exact, 10 digits).
- Code pane: 18 lines, follows PC (`>` PC, `*` breakpoint); `d addr` fixes it until the next stop; fc 6 / 2 by mode.
- Memory: 10 x 16 bytes with ASCII, follows A7 unless `m addr [fc]` (kept across stops); default fc 5 / 1 by mode.
- Help (`help`) uses both panes. Message line: on each stop "stopped: <reason>".
- Memory and disassembly are only read while the emulation thread is parked, through `Mmu30_FindTranslate` (System.bus saved / restored) and `ReadPtrMEM30NOMMU`: plain RAM / ROM, plus the BRAM array; "not plain memory" otherwise (use `io` for devices). Registers are shown live.

## Keys and commands
- F5 stop / go, F7 trace, F8 proceed, F10 close, Enter (empty: repeat t / p), Up / Down history, PgUp / PgDn memory, Esc clear line.
- `g [addr]`, `s`, `t [n]`, `p`, `br [addr ...]` / `nobr [addr|all]`, `d [addr]`, `m [addr [fc]]`, `rs reg value` (D0-D7, A0-A7, PC), `bv [vec ...]` / `nobv [vec|all]` (number in hex or bus addr ill zero chk trapv priv trace linea linef fmt spur trap0-trap15), `wa addr [len] [r|w|rw]` / `nowa [addr|all]`, `hist [on|off]`, `hist save [file]`, `sym [file.map | on | off | check]`, `ln expr`, `io [device]`, `mmu [atc | addr [fc] [w]]`, `fpu`, `snap save|load name`, `cpu [n | only n | all]`, `help` / `?`. The `no...` commands without argument also remove everything.
- Expressions without spaces: terms joined by + and -, a term being a register (d0-d7 a0-a7 sp pc usp isp msp vbr), a kernel symbol or a hex number: `pc-2`, `a2+d1`, `a6-$1C`, `fault+10`.

## Validation (TRACE_MODE reference, 130 lines; all conforming)
- Nothing done; F10 only; F10 + repeated F5 stop / go (halt freezes emulated time exactly).
- `br 7FFFFFF0` (never reached, whole run in Cpu30_RunForDebug) + F5 / F5: the debug loop is cycle-exact with the fast loop.
- `br 0x8000`, window closed, kernel start: the window reopens on the breakpoint; F5 / F5; still conforming. `m FFFE1000`: "not plain memory", no side effect.
- `bv 7F` (never taken) + F5 / F10 / F5; `bv 2` then `nobv 2`: conforming.
- `wa 6000 r`, `wa 6000 w`, `wa 8000 r` with repeated stops (direct hits and page-fault hits): conforming (after the watched-entry fix, s24).
- Symbols: SYMBOLS from the config, `sym off`, `sym on` (redraw), `sym check`: OK; trace conforming.
- I/O views: values coherent on the guest (s30). Breakpoint in the 147Bug timer 1 wait loop with repeated F5: stop message correct (s33). MMU view on the guest and trace conforming (s35).
- `hist save`: used on the guest (OS-9 booter loop, 2026-11-29).
- Sandbox: unit tests of the control logic (D1, D3); exactness test of the real mem30.c (200 000 random reads / writes / fetches with and without a watchpoint); symbol test on the real map; text rendering of every I/O view, the MMU view and the FPU view; BRAM / I/O naming; annotation parser; fast restart-and-stop message; odd address refusal; `all` removal; real mmu30.c debug walk; extended-precision conversion of pi, 1, the largest value, the smallest denormal, NaN, -inf, 0.1, -0.
- To do: user check of the FPU view (s37 / s38).

## Status
- The debugger is complete for its intended use (2026-11-28). Not planned: conditional or counted breakpoints, physical-address breakpoints, decoded bits of the PCC / SCC / WD33C93 registers.
