# NetBSD 11.1 mvme68k: kernel patch for 8 KB pages and 3 GB of VME RAM (2026-12-22)

The author's kernel patch used on GoMvme147 since 2026-12-08 (gdb 15.1 build, `make kern_tc.o` timings with 3 GB). Three files of `usr/src/sys/arch/mvme68k`, nothing else.

Emulator side: `RAML` up to 3 GB (configuration-guide.md section 1); the page cache uses a 4 KB granule, so an 8 KB MMU page takes two entries (hit rate above 99 % measured with this kernel).

## 1. 8 KB pages: `include/param.h`

```
57c57
< #define	PGSHIFT		12		/* LOG2(NBPG) */
---
> #define	PGSHIFT		13		/* LOG2(NBPG) */
```

PGSHIFT is a supported parameter on mvme68k with two valid values, 12 (4 KB) and 13 (8 KB). With 8 KB pages the page tables and the vm_page array are half as large for the same RAM, which matters with 3 GB.

## 2. 3 GB of VME RAM: `mvme68k/machdep.c`

```
235c235
< 				 atop(phys_seg_list[i].ps_end), i);
---
> 				 atop(phys_seg_list[i].ps_end), 1-i);
```

The last argument of the `uvm_page_physload()` call is the free list of each physical segment. The patch swaps the free lists of the on-board RAM and of the VME RAM, so that the default allocation policy (BIGFIRST, section 3) targets the high memory, the VME RAM, first. The page allocation tables (vm_page array and early allocations) then go in the large VME RAM instead of filling the 32 MB of on-board RAM.

Why the network works with 3 GB (confirmed by the author): `le0` explicitly asks for DMA memory (on-board RAM, below 16 MB) for its LANCE buffers. Without the patch the tables of a large VME RAM used up the on-board RAM and the allocation failed from 1 GB of VME RAM (configuration-guide.md section 6); with the patch the on-board RAM is no longer used for the tables, and there is room left for these buffers.

## 3. Allocation strategy and memory limits: `include/vmparam.h`

```
70c70
< #define	MAXTSIZ		(32*1024*1024)		/* max text size */
---
> #define	MAXTSIZ		(512*1024*1024)		/* max text size */
73c73
< #define	DFLDSIZ		(32*1024*1024)		/* initial data size limit */
---
> #define	DFLDSIZ		(512*1024*1024)		/* initial data size limit */
76c76
< #define	MAXDSIZ		(64*1024*1024)		/* max data size */
---
> #define	MAXDSIZ		(1792*1024*1024)	/* max data size */
116c116
< #define	VM_PHYSSEG_STRAT	VM_PSTRAT_RANDOM
---
> #define	VM_PHYSSEG_STRAT	VM_PSTRAT_BIGFIRST
```

- `VM_PSTRAT_BIGFIRST`: the physical segments are searched largest first, so ordinary allocations go to the VME RAM (the default strategy `VM_PSTRAT_RANDOM` gives no order). Works together with the free list swap of section 2.
- Process limits raised to use the memory: text 512 MB, initial data 512 MB, maximum data 1792 MB (was 32 / 32 / 64 MB). The gdb 15.1 build with Python needed more than the former 64 MB data limit.

## 4. Use

Apply the three diffs, then `config`, `make depend`, `make` for the kernel configuration in use (O2S, O2SFB), and copy the kernel under the name 147Bug boots. Emulator: `RAML` 1, 2 or 3 GB.

Upstream: not submitted. The PGSHIFT and limit changes are local choices; the free list swap and BIGFIRST could interest port-mvme68k for boards with a large VME memory, to be discussed with the PRs 61074 / 57004 (D5).
