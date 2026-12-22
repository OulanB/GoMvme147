# 68881/68882 FPU emulation (fpu881.c / fpu881.h, formerly mc68881.c / mc68881.h)

Status on 2026-11-21: the 147Bug FPU self-test passes and the 147-Bug> prompt is reached; FScc/FDBcc implemented. Updated 2026-11-26 (s8): 68881/68882 model chosen at run time, strict FRESTORE. Updated 2026-11-28 (s38): 68881 convention for extended denormals.

## Design choices
- Registers kept in the exact 68881 extended format: `FPX {QWORD m; WORD se;}` (independent of the host long double, a 64-bit double on Apple M / arm64). `R[8]` stays an approximate double copy for the CPU core (the debugger uses X[] since s37).
- Exact integer arithmetic (64/128 bits), a single rounding (FPCR mode and precision, extended exponent range, denormals): FMOVE, FMOVEM, FMOVECR, FABS, FNEG, FTST, FCMP, FINT(RZ), FGETEXP, FGETMAN, FSCALE, FMOD, FREM, FADD, FSUB, FMUL, FDIV, FSGLMUL, FSGLDIV, FSQRT, conversions B/W/L/S/D/X/P (packed through a bigint).
- Host FPU (double) only for the transcendental functions.
- Exceptions: pre-instruction, as on the real chip. An enabled exception is made pending (`fpu->pending`) and taken at the start of the next FPU instruction (all except FSAVE/FRESTORE, including control FMOVE/FMOVEM, as 147Bug expects). Stacked PC = address of that instruction, FPIAR = faulting instruction.
- FSAVE/FRESTORE: NULL, IDLE (pending exception: internal marker + bit 27 of the BIU flags cleared, the handler sets it) and BUSY frames (FSAVE right after a long operation; FRESTORE completes the operation).
- Low word of the BIU flags = `BIU_LOW` (0xFFFF by default, undocumented): it must not be zero, because the 147Bug self-test overwrites its "silent" flag at -1(A6) with the last byte of the frame (otherwise it prints during the test and crashes, console not ready).
- Timing: timeop() + __conv_cycles (same values as the old mc68882.c / QUICK_FPU); no 68882-specific table yet.

## Extended denormals: 68881 convention (s38, 2026-11-28)
- On the 68881 a biased exponent of 0 means 2^-16383 for any mantissa (the bias 16383 applies, unlike the x87 where exponent 0 means 2^-16382). With the explicit integer bit set, exponent 0 is a valid normalized number (the smallest one, 2^-16383 = 0000 8000000000000000); with the integer bit clear it is a denormal; smallest denormal 2^-16446 ≈ 1.8226e-4951 (x87: 3.6452e-4951). Sources: MC68881 manual §3.2.2 (integer bit explicitly 0 for denormals) and the M68000 Family Programmer's Reference Manual, as discussed on debian-68k (Andreas Schwab: m68881 denormals use bias 0x3FFF, i387 0x3FFE; the i387 format does not allow exponent 0 with the integer bit set).
- Before s38 fpu881.c used the x87 convention: fpx_unpack gave exponent 0 the value 2^-16382 and fpx_pack rounded with emin = -16382 (so 2^-16383 was stored as 0000 4000..., and 2^-16446 rounded to 0).
- Fix: fpx_unpack `e = be - 16383 - 63` (no special case for be = 0); fpx_pack `round_unp(..., emin = -16383, ...)`. Every operation goes through fpx_unpack / fpx_pack (FGETEXP, conversions, fpx_norm, integer conversions), so one change covers all of them; single/double conversions have their own ranges and are unchanged.
- Checked with a unit test including fpu881.c: 2^-16383 -> 0000 8000000000000000; 2^-16446 -> 0000 0000000000000001; 3 x 2^-16447 -> ...0002 (tie to even); unnormal 0001 4000... -> 0000 8000...; smallest double denormal -> 3BCD 8000... (unchanged).
- The debugger FPU view follows the same convention (class "denormal" only when the integer bit is clear).
- The earlier exact-fraction checks (43 000 add/sub/mul/div cases) used the old convention: cases with results near the underflow threshold should be checked again if the checker is reused.

## 68881 / 68882 model (s8)
- `System.is68882` (system.h), configuration line `FPU 68881|68882` (read and written by loadSystemConfig/saveSystemConfig); compile-time default: `MC68882` defined -> 68882, otherwise 68881.
- Only emulated difference: IDLE frame sizes 0x18/0x38, BUSY 0xB4/0xD4 (FRAME_IDLE/FRAME_BUSY at run time, buffers FRAME_MAX = 0xD4). NetBSD identifies the model by the FSAVE frame size (dmesg "MC68882 FPU"; note that the model banner of identifycpu() always prints "MC68882 FPU", hard-coded with an XXX in machdep.c).
- fpu_frame_format() shared by FSAVE and Fpu_SaveFormatWord (CIR save read in CPU space, bus.c, after NetBSD stops): NULL after reset, IDLE also with a pending exception.
- Strict FRESTORE: NULL (version 0) -> reset; otherwise only version 0x1F with the IDLE/BUSY sizes of the current model; another version, the other model or an unknown size -> format error (vector 14) without reading the frame, An unchanged.
- Test: test_fpu_frames.c (includes fpu881.c, stubbed memory), 14 checks per model, 0 failures.

## Decoding (decodeOp, LINEF area, class 1)
- The condition word is read as an immediate in `eas`: FScc/FTRAPcc -> `eas.data` (bits 5-0); FDBcc -> `eas.data.l = (cc << 16) | displacement`, Dn = `ead.reg & 7`, target = `eas.addr + 2 + disp`.
- FScc: `ead` computed by the core ((An)+/-(An) done, `_wead` false), the byte is written by Fpu_fscc (increment undone on a pre-instruction exception or BSUN).
- FBcc: cc = `eas.reg`, signed 16-bit displacement from `eas.addr`.
- Fixes in decodeOp: FScc abs.W/abs.L (mode 7 reg 0/1) accepted; FSAVE limited to control alterable or -(An); useless `ope->wead = true` removed.
- Old bug: FTRAPcc read the condition from `ead.data` (always 0 -> never trapped).

## Compile-time options
- `-ffp-model=strict` (clang).
- `MC68882` (default model), `MC68881_TRAPS=0` (no trap, testing), `MC68881_INEX_TRAP=0`, `BIU_LOW`, `DEBUG_881` (result trace), `DEBUG_881_EXC` (exception trace).

## Bugs found along the way
- FSAVE -(An) left An = 0 (old code).
- FADD/FMUL... through double: operands outside the double range became inf without OVFL.
- FTRAPcc: condition read from the wrong place.
- Fpu_SaveFormatWord: BUSY with a pending exception, IDLE instead of NULL after reset (fixed s8).
- Extended denormals with the x87 exponent convention (fixed s38, see above).

## Still to do
- Transcendental functions in extended precision (double-double + exponent split), validated against a reference like add/sub/mul/div.
- Mid-instruction exceptions (only if a guest needs them).
- 68882-specific timing table.
- QUICK_FPU path (_QOP_882_*, old mc68882.c): dead code (old OP structure), to remove.

## Tests
- test_fpu.c (65 checks, old OP structure), Python checker with exact fractions: add/sub/mul/div (43 000 cases) and sqrt (5 000 cases) without difference, packed 1 200 conversions without difference (before s38, x87 denormal convention).
- test_fpu_frames.c (s8): FSAVE/FRESTORE/CIR save, 68881 and 68882.
- s38: FPX pack / unpack test of the denormal convention (see above).
- Identical regression traces with Apple clang 21 and gcc 15.2 (2026-12-22): the 147Bug FPU self-test and the guests' FPU use give the same results with both compilers.
