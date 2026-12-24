Issues from work from https://github.com/MelkhiorVintageComputing/virt68k-smp

Notes say that the 851/030 MMU cannot be tested, as QEMU does not emulate it. My emulator does, and it showed three problems in the common m68k part. The patches apply after your patches from 0001 to 0011 [link](https://github.com/MelkhiorVintageComputing/virt68k-smp/tree/master/patches/netbsd).

**0012: the CRP is loaded through a global (`mmu_load_urp51`).**
The new root pointer is stored in `protorp`, then PMOVE loads the CRP from there. If two CPUs switch address spaces at the same time, one can load the root pointer of the other, and its process runs in the wrong address space. With 4 CPUs this gave random SIGSEGV / SIGILL, about once in 500 fork + exec; with 16 CPUs, `sh` died at every boot. The patch builds the operand on the stack. The 68040 and 68060 load a register, so virt68k is not affected.

**0013: `pmap_enter()` before `pmap_init()`.**
The MP version allocates a pv entry in advance, from a pool that does not exist yet. mvme68k maps the message buffer with `pmap_enter()` that early, and the kernel dies before its first message. The patch allocates only once `pmap_initialized` is set.

**0014: unconditional 68040 cache operations in `pmap_changebit()`.**
A kernel configured for the 68030 only does not link. The patch uses the same conditions as the single-CPU version.

Other tests, with 4 to 16 CPUs: fork / exec / pipe loops, pthread mutexes and condition variables, X11 and scp during parallel builds; also DIAGNOSTIC + LOCKDEBUG with 4 CPUs. Your bare-metal tests, adapted to this board, were very useful. virt68k GENERIC.MP still compiles and links with the three patches, but I have not run it.

The port and these patches were made with the help of Claude (see the Assisted-by lines).
