# NetBSD 11.1 mvme68k with MULTIPROCESSOR (2026-12-23, updated 2026-12-24)

Kernel sources: the author's 11.1 tree (tag netbsd-11-1-RELEASE, em68030 drivers, 8 KB pages, 3 GB patch), configuration O2SFB. Origin of the common part: the 11 patches of the [virt68k-smp](https://github.com/MelkhiorVintageComputing/virt68k-smp) repository by Romain Dolbeau (NetBSD 11.0 / virt68k), which apply without a reject to sys/ and common/. Emulator side: [smp.md](smp.md).

**State: validated on the Mac by the author (2026-12-24). The MP kernel (O2SFB.MP) runs with 1 to 12 CPUs, one host thread each, and rebuilds itself with `make -j12` in 12 minutes, with identical objects. In the sandbox: up to 16 CPUs.**

## Configurations
- `O2SFB`: unchanged use, one CPU.
- `O2SFB.MP`: O2SFB + `options MULTIPROCESSOR` + `virtsmp0 at mainbus0`, without `MODULAR` (the modules of the release are built for one CPU and would crash).
- `O2SFB.MP.DEBUG`: + DIAGNOSTIC, LOCKDEBUG, without NFS, INET6 and others: the kernel and its symbols must stay below 0x3f0000, where bootsd is. A larger kernel overwrites the loader (Bug: "Exception: F-line").
- Ready to use: the kernel is in the archive of patched kernels linked in the [README](../README.md), section NetBSD.
- Emulator: `NCPU n` and `SMP_THREADS 1` ([smp.md](smp.md)). The kernel also runs with `NCPU 1`.
- Cross build: `./build.sh -U -u -j4 -O ../obj -T ../tools/ -m mvme68k -a m68k kernel=O2SFB.MP`. In NetBSD: `config O2SFB.MP`, then `make depend` and `make -j12` in compile/O2SFB.MP.
- O2SFB (and its .MP variants) needs `FRAMEBUFFER` in the emulator configuration: emkbd is attached without a probe and takes a bus error otherwise.

## Rebuild from the official syssrc.tgz (2026-12-24)
- The patch set is not in this repository yet (it contains the patches of virt68k-smp).
- Seven patches for `patch -p1`, in this order: 01 zs boot race, 02 8 KB pages, 03 3 GB of VME RAM, 04 framebuffer and O2SFB, 05 the 11 patches of virt68k-smp, 06 the three 68030 fixes, 07 mvme68k part. `apply.sh` applies them and checks the 71 files; `objsum.sh` gives a checksum of the code and data of each object, to compare two builds without the dates and paths.
- Checked in the sandbox: the official syssrc.tgz (md5 14f1c53a7aeec425af090b4aadbed18e) + patches gives the tree of the kernel delivered (s1b), and all its objects are identical; the kernel boots with 2 CPUs; both scripts run in NetBSD.
- The author's tree differs from the official one only by patches 01 to 04, and `root on sd0a` in GENERIC (not in the patches; already in O2SFB).
- **Validated by the author on the Mac (2026-12-24, s98b, NCPU 12 with threads, `make -j12` in NetBSD itself):**
  - generation 1, built under the cross-built kernel: 739.72 s real, 7348.59 user, 785.41 sys; code and data of all the objects identical to the reference list (cross build). The kernel is smaller (`size`: text 2854487 against 3223575) only because the Debian assembler of the sandbox writes a larger .eh_frame;
  - it boots with its 12 CPUs;
  - generation 2, built under generation 1: 735.42 s real, 7314.64 user, 776.11 sys (11.0 CPUs busy on average); every .o identical in full (`cksum *.o`), except vers.o, which holds the date and the build number.

## What was written for mvme68k
| File | Content |
|---|---|
| dev/virtsmp.c, virtsmpreg.h | controller at FFFEA000, found by a probe (bus error = 1 CPU, silent); vectors 0x50 (IPI) and 0x51 (timer), level 6, as 0x40 / 0x41 belong to the PCC; timecounter of quality 200 (pcc_count is only safe on CPU 0) |
| mvme68k/cpu_mp.c, .h | IPI dispatch, start of the secondaries; `cpu_mp_doboot()`: halt and reboot done by CPU 0 after stopping the others |
| mvme68k/locore.s | per-CPU curpcb, curlwp, astpending; VBR kept to the Bug until vec_init(); 68030 trampoline of the secondaries |
| include/cpu.h | INTIOTOP147 = FFFEC000 with MULTIPROCESSOR (8 KB page) |
| m68k_intr_stubs.s, m68k_intr.c | per-CPU interrupt depth; handlers of levels 1 to 3 called with the kernel lock |
| dev/zs.c | see below |
| pmap_bootstrap.c, machdep.c, trap.c, genassym.cf, types.h, cpu_counter.h | as virt68k |

Device interrupts and the clock of CPU 0 (PCC, level 5) stay on CPU 0.

## Bugs found while testing
1. **68030, common part: CRP loaded through a global** (`protorp` in mmu_load_urp51). Two CPUs switching at the same time: one loads the address space of the other. Random SIGSEGV / SIGILL in user programs, about 1 in 500 fork + exec with 4 CPUs, at every boot with 16. PMOVE now reads from the stack. The 68040 / 68060 load a register, so virt68k could not see it.
2. pmap_enter() (MP version) took a pv entry from a pool that does not exist yet: mvme68k maps the message buffer with pmap_enter() before pmap_init().
3. pmap_changebit() (MP version): 68040 cache operations not conditional, does not link on a 68030-only kernel.
4. zs interrupt (level 4) called device_lookup_private(), whose lock is at IPL_VM (level 3): deadlock. The chips are now in a table of the driver. Bug of the original driver, harmless with one CPU.
5. zs registers: number then value, not atomic between a message printed by polling on one CPU and the interrupt on another: own lock around each sequence.
6. "Stray level 2 / 4 interrupt" messages: interrupt already served by another CPU; not printed any more in an MP kernel with several CPUs.

7. CPU time of the secondaries never counted (seen by the author in top: one cc1 at 95 %, the three others at 0). On mvme68k the statistics clock is a separate timer (PCC timer 2, stathz != 0) that only interrupts CPU 0, so hardclock() does not call statclock() on the others. Their timer interrupt now calls it (virtsmp.c, s1b). virt68k has stathz 0 and is not concerned. Checked: 4 loops at 92-98 % each, 4 CPUs busy in top.

Points 1 to 3 (m68k/, common part) are also useful upstream: report and three patches (0012 to 0014, for `git am` after the 11 of the repository) sent to the author of virt68k-smp (2026-12-24), see [virt68k-smp-68030-fixes/](virt68k-smp-68030-fixes/). They apply to the pristine netbsd-11 branch, and virt68k GENERIC.MP compiles and links with them (not run).

## Tests (sandbox: emulator s96b, NetBSD 11.1 from the ISO on a disk made for the tests)
- fork / exec / pipes, 12 workers x 60: no error with 4 CPUs (32 MB) and 16 CPUs (32 MB).
- Parallel cc of 4 preprocessed kernel files, twice each: code identical to the one made under the original kernel, with 4 CPUs (32 MB, heavy swap) and 16 CPUs (768 MB).
- pthread mutex and condition variables, file copy, cksum of /usr/include: pass.
- LOCKDEBUG + DIAGNOSTIC, 4 CPUs: no lock error since the zs fix.
- reboot and halt with 4 CPUs: return to the Bug, same behaviour as the original kernel.
- O2SFB without MULTIPROCESSOR: only locore (two instructions exchanged), pmap_motorola (software bit moved) and zs (table) differ from the original build.

## Limits
- Speed gain only with `SMP_THREADS 1`: when the CPUs run in turn in one host thread, shootdowns and spinning make several CPUs a little slower than one.
- Tested by the author on the Mac with NCPU 4 (2026-12-23): `make -j4`, X server on the framebuffer, two scp in parallel (Mac to NetBSD) and top, together for more than 10 minutes, load 5: stable, nothing in dmesg or /var/log/messages.
- Not tested: scp from NetBSD to the Mac under load, comparison of the copied files, panic on a secondary CPU, crash dump.
- nofault (bus_space_peek) is global: probes are only done at boot, before the secondaries start.

## Test bench (sandbox)
GCC 12.5.0 of NetBSD built from its sources for m68k--netbsdelf (the Linux gcc aligns structures differently: CTASSERT failures), binutils of Debian, bmake + config + genassym of the tree: a kernel in about 35 s. Disk: makefs (big endian FFSv1) from the sets, label and bootxx written by a script, kernel replaced in place.
