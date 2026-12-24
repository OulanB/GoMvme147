# GoMvme147: several CPUs (SMP), how it works (s98b, 2026-12-24)

No MVME147 has more than one CPU. The emulator can present several 68030 (each with its MMU and FPU) for guests that know about it; today that is NetBSD 11.1 mvme68k with a patched kernel (netbsd-smp-port.md). Every other guest runs unchanged, on CPU 0.

## 1. Settings
| Line | Values | Effect |
|---|---|---|
| `NCPU n` | 1 to 16, default 1 | Number of CPUs. 1: a standard MVME147, the SMP controller does not exist. Applied at start-up and RESET. UI: Board window, "CPUs". |
| `SMP_THREADS 0/1` | default 0 | With NCPU > 1: 0 = the CPUs run in turn in one host thread; 1 = one host thread per CPU. No effect with NCPU 1. UI: Board window, "threads"; applied on exit of the UI, without a reset. |

Complete example: [configs/netbsdSMP.config](configs/netbsdSMP.config). For a fast parallel build: `NCPU 8`, `SMP_THREADS 1`, `TURBO 1`, kernel `netbsd-O2SFB.MP`. Give at most as many CPUs as the host has performance cores (12 on an M4 Max: measured, still efficient, section 5).

## 2. What the guest sees
- At start-up only CPU 0 runs; the others are stopped until the guest starts them. A guest that does not know the controller therefore behaves as with one CPU.
- The SMP controller is at FFFEA000 (4 KB): the "virt-smp" device, version 1, of the virt68k-smp project. It gives: number of the CPU, number of CPUs, start and stop of a CPU, inter-processor interrupts, one timer per CPU, a common counter in nanoseconds. With NCPU 1 its address gives a bus error, which is how the kernel finds out.
- All the devices interrupt CPU 0 only. Any CPU may access them.
- The memory is common and strongly ordered, as between real 68030: every CPU sees the writes of another one in the order in which they were made. TAS, CAS, CAS2 and the U / M bits written by the MMU are atomic. Each CPU has its own ATC: the guest must tell the others when it changes a translation (NetBSD does it with interrupts).
- Instruction and data caches are not emulated, so there is nothing to keep coherent.

## 3. The two ways to run the CPUs

### In turn (`SMP_THREADS 0`)
- One host thread. CPU 0 executes 1000 cycles, then each other running CPU 1000 cycles, while the time of the board stands still.
- Reproducible: the same run always gives the same execution, and the trace references are the same whatever NCPU is.
- No speed gain: n busy CPUs share one host core (NCPU 4, all busy: about 110 MHz each instead of 450). For debugging a kernel, and for tests.

### One thread per CPU (`SMP_THREADS 1`)
- All the CPUs execute the same number of cycles (100000 at most, about 0.2 ms) at the same time, each on its host core, then wait for each other: a **meeting**. No CPU can therefore be ahead of another one by more than that, and the board has one time, kept by CPU 0.
- Between two slices all the threads are stopped. RESET, the UI, snapshots and the debugger work as with the turns.
- The devices, the interrupt levels and the controller are protected by one lock.
- A CPU that sleeps (STOP) costs nothing. When CPU 0 sleeps, its thread executes the work of another CPU itself: a single busy process runs at the speed of one CPU.
- CAS2, and a CAS that crosses 8 bytes, stop the other CPUs for the time of the instruction. NetBSD does not use CAS2 between CPUs.
- Not reproducible: two runs never interleave in the same way. TRACE_MODE builds ignore SMP_THREADS.
- When the host is overloaded, a CPU may miss some ticks of its timer (late ticks are merged, as on real hardware with interrupts masked).

## 4. Debugger and snapshots
- As soon as the debugger traces, or has a breakpoint, a vector stop, a watchpoint or `hist on`, the CPUs run in turn, whatever SMP_THREADS is; the threads come back when nothing is left (`nobr`, `nobv`, `nowa`, `hist off`, then `g`). A bug that depends on real parallelism may therefore disappear under a breakpoint. Stopping (F5) and looking at the state of every CPU works in both modes.
- `snap save` / `snap load` work in both modes; a snapshot taken with threads can be loaded without them and the other way round. NCPU must be the same.

## 5. Speed (M4 Max, 12 performance cores, gcc 15, turbo, prototype s97b)
| | Project of 25 C files | One file alone (`kern_tc.o`) | MIPS shown |
|---|---|---|---|
| NCPU 1 | 586 s | 23.3 - 23.7 s | 88 |
| NCPU 4 in turn, `make -j4` | 682 s | 24.3 s | 75 |
| NCPU 4, threads (s97), `make -j4` | 210 s | 29.0 s | 300 |
| NCPU 8, threads (s97b), `make -j8` | **173 s** | 23.6 - 24.2 s | 560 |

The MIPS are the sum of the CPUs; the MHz shown are those of CPU 0. The project keeps about 4 CPUs busy on average.

NetBSD GENERIC kernel, `make -j8`, NCPU 8 with threads (s97b, 2026-12-24): **1011 s** real, 6230 user, 678 sys, that is 6.8 CPUs busy on average. `make -j12`, NCPU 12, same version and day: **717 s** real, 6583 user, 711 sys, 10.2 CPUs busy on average: 1.41 times faster than with 8 CPUs, for 5.6 % more CPU time. The final version, s98b, takes the same time: **716 s** with 12 CPUs (380 MHz, 760 MIPS on average). With one CPU: 6772 s on 2026-11-26 and 6088 s on 2026-11-30 (s51), both with older and slower versions of the emulator; not measured with one CPU on the current one, so the exact gain is not known (less than 6 with 8 CPUs, less than 8.5 with 12).

## 6. How it is built
- smp.c / smp.h: controller, turns, threads and meetings.
- The CPU core (cpu30_*, ea30, mem30, mmu30*, fpu881, the CPU accesses of bus.c) is compiled **twice** from the same sources:
  - the normal core, used with one CPU, in turn, and by the debugger. Its machine code is the same as before the threads: NCPU 1 pays nothing;
  - `cpu30_mt.c`, which includes the same files with `CPU30_MT` defined: ordered memory accesses (acquire / release), atomic operations, lock around the devices. Its names have the suffix `_mt`. Only used by the threads.
- A new external function or table in one of these files must be added to the list of names in cpu30_mt.c, otherwise the link stops on a duplicate symbol.
- cpu30_mt.c must be in the list of sources of the Makefiles and of the Xcode project. No compiler option is needed (`-DMEM30_TSO` of the prototype is gone).
