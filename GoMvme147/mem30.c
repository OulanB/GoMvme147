//
//  mem30.c
//  Mvme147
//
//  68030 memory accesses: page cache (pc30 / pc30w) and full paths
//  fetchOp30 / getData30 / putData30 (the inline fast paths are in mem30.h).
//  (extracted from mc68030.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 11/02/2021. & Claude
//

#include "cpu30_int.h"
#include "mmu30.h"


// ============================================================================
//  Page cache for reads (fetchOp30, getData30) and writes (putData30)
//
//  Maps (fc, logical page) -> host pointer to the physical page, for
//  RAM or ROM pages only (never I/O: no side effects).
//  A read does not modify the descriptors (U already set during the
//  walk that filled the entry), so the fast path is equivalent to an
//  ATC hit.
//
//  Writes: separate table, filled only after a successful write to
//  RAM (WP = 0, M already set), subsequent writes no longer modify
//  any descriptor; a page that has only been read is never written directly.
//
//  - granule = min(MMU page size, 4 KB) (4 KB if the MMU is off):
//    the translation is constant within the granule;
//  - an access that crosses the granule goes through the normal path (which itself
//    splits accesses straddling two MMU pages);
//  - global invalidation (generation) on: PFLUSH, PFLUSHA, PLOAD, write
//    of TC/SRP/CRP/TT0/TT1 (even with FD), reset, and change of the VME RAM
//    access rule (VMEchip, register 0x0D) via Mem30_CacheFlush().
// ============================================================================
// PAGE_CACHE30, PAGE_CACHE30_STATS, PC30Entry: see mem30.h

#ifdef PAGE_CACHE30

BYTE *ReadPtrMEM30NOMMU(DWORD addr, DWORD len);     // bus.c

PC30Entry pc30[PC30_ENTRIES];                // reads (inline fast path: mem30.h)
PC30Entry pc30w[PC30_ENTRIES];               // writes (pages already written successfully)
DWORD pc30_gen = 1;                 // 0: never valid

#ifdef PAGE_CACHE30_STATS
static unsigned long pc30_hit = 0, pc30_miss = 0, pc30_fill_ok = 0, pc30_flush = 0;
static unsigned long pc30w_hit = 0, pc30w_miss = 0;
static void pc30_stats(void) {
    if (((pc30_hit + pc30_miss) & 0x3FFFFFF) == 0) {
        fprintf(stderr, "PC30 R hit=%lu miss=%lu (%.2f%%)  W hit=%lu miss=%lu (%.2f%%)  fill=%lu flush=%lu\n",
                pc30_hit, pc30_miss, 100.0 * pc30_hit / (double)(pc30_hit + pc30_miss + 1),
                pc30w_hit, pc30w_miss, 100.0 * pc30w_hit / (double)(pc30w_hit + pc30w_miss + 1),
                pc30_fill_ok, pc30_flush);
        pc30_hit = 0; pc30_miss = 0; pc30_fill_ok = 0; pc30_flush = 0;
        pc30w_hit = 0; pc30w_miss = 0;
    }
}
#define PC30_STAT(x) x
#else
#define PC30_STAT(x)
#endif

void Mem30_CacheFlush(void) {
    pc30_gen++;
    if (pc30_gen == 0) {            // counter wrapped around: clear everything
        memset(pc30, 0, sizeof(pc30));
        memset(pc30w, 0, sizeof(pc30w));
        pc30_gen = 1;
    }
    PC30_STAT(pc30_flush++);
}

static inline PC30Entry *pc30_slot(PC30Entry *tab, DWORD la, BYTE fc) {
    return &tab[((la >> 12) ^ ((DWORD)fc << 6)) & (PC30_ENTRIES - 1)];
}

// host pointer if [la, la+s[ is inside a cached granule, NULL otherwise
static inline BYTE *pc30_lookup(PC30Entry *tab, DWORD la, BYTE fc, BYTE s) {
    PC30Entry *e = pc30_slot(tab, la, fc);
    if ((e->gen == pc30_gen) && (e->tag == ((la & ~e->mask) | fc))) {
        DWORD off = la & e->mask;
        if (off + s <= e->mask + 1) {
            PC30_STAT(if (tab == pc30) pc30_hit++; else pc30w_hit++);
            return e->host + off;
        }
    }
    PC30_STAT(if (tab == pc30) { pc30_miss++; pc30_stats(); } else pc30w_miss++);
    return NULL;
}

// Debugger watchpoints (debugger.c): the entry of a watched granule keeps its slot (same
// evictions as without the debugger) but its tag has PC30_WATCH set, a bit inside the granule
// mask (granule >= 256 bytes) that the inline paths (mem30.h) never match: they fall back to
// getData30 / putData30 / fetchOp30, which match it with pc30_lookup_w, test the watchpoint,
// then behave exactly like a cache hit (same cycles, no ATC access). Emulation is unchanged.
#define PC30_WATCH  0x08
// Same mechanism for the framebuffer VRAM (fb.c): its write entries carry PC30_VRAM, so the
// inline put30 never matches them (no cost on the normal path); putData30 matches them with
// pc30_lookup_w, writes like a cache hit and sets Fb_Dirty (no MMU walk, no WriteMEM30).
#define PC30_VRAM   0x10
#define PC30_FLAGS  (PC30_WATCH | PC30_VRAM)

// *flags: PC30_WATCH and / or PC30_VRAM of the entry found (granule >= 256 bytes: the flag
// bits never overlap the address bits of the tag)
static inline BYTE *pc30_lookup_w(PC30Entry *tab, DWORD la, BYTE fc, BYTE s, DWORD *flags) {
    PC30Entry *e = pc30_slot(tab, la, fc);
    *flags = 0;
    if (e->gen == pc30_gen) {
        DWORD t = (la & ~e->mask) | fc;
        if ((e->tag & ~(DWORD)PC30_FLAGS) == t) {
            DWORD off = la & e->mask;
            if (off + s <= e->mask + 1) {
                PC30_STAT(if (tab == pc30) pc30_hit++; else pc30w_hit++);
                *flags = e->tag & PC30_FLAGS;
                return e->host + off;
            }
        }
    }
    PC30_STAT(if (tab == pc30) { pc30_miss++; pc30_stats(); } else pc30w_miss++);
    return NULL;
}

// watchpoints changed: set / clear PC30_WATCH on the valid entries (no flush: a flush
// would change the following accesses, and so the emulation)
void Mem30_WatchUpdate(void) {
    PC30Entry *tabs[2] = { pc30, pc30w };
    for (int k = 0; k < 2; k++) {
        for (int i = 0; i < PC30_ENTRIES; i++) {
            PC30Entry *e = &tabs[k][i];
            if (e->gen != pc30_gen)
                continue;
            DWORD la = e->tag & ~e->mask;
            if (dbg_watch_on && Dbg_WatchGranule(la, e->mask + 1))
                e->tag |= PC30_WATCH;
            else
                e->tag &= ~(DWORD)PC30_WATCH;
        }
    }
}

//
// after a successful access through the normal path: records the granule of la.
//  - read: the translation is in the ATC, U already set;
//  - write: in addition M is set (descriptor and ATC) and WP = 0, so
//    subsequent writes to the page no longer modify any descriptor
//    (Mmu30_Translate only walks again if M = 0). RAM only.
//
static void pc30_fill(PC30Entry *tab, DWORD la, BYTE fc, bool write) {
    if ((fc != 1) && (fc != 2) && (fc != 5) && (fc != 6)) return;     // reserved spaces, CPU
    DWORD gran = PC30_GRAN;
    if ((cpu->TC.l & 0x80000000) && (cpu->pageSize < gran)) gran = cpu->pageSize;
    DWORD mask = gran - 1;
    int sb = System.bus;
    DWORD pa = Mmu30_FindTranslate(fc, la, write);    // ATC/TT hit or MMU off: no side effects
    System.bus = sb;
    if (pa == 0xFFFFFFFF) return;
    pa &= ~mask;
    BYTE *host = ReadPtrMEM30NOMMU(pa, gran);
    if (host == NULL) return;                       // I/O, hole, forbidden VME RAM...
    if (write && RomPtrMEM30NOMMU(pa)) return;      // never a direct write to ROM
    PC30Entry *e = pc30_slot(tab, la, fc);
    e->tag  = (la & ~mask) | fc;
    if (dbg_watch_on && Dbg_WatchGranule(la & ~mask, gran))
        e->tag |= PC30_WATCH;                       // watched granule (see pc30_lookup_w)
    if (write && FbPtrMEM30NOMMU(pa))
        e->tag |= PC30_VRAM;                        // framebuffer: Fb_Dirty set by putData30
    e->mask = mask;
    e->host = host;
    e->gen  = pc30_gen;
    PC30_STAT(pc30_fill_ok++);
}

#else
void Mem30_CacheFlush(void) { }
void Mem30_WatchUpdate(void) { }
#endif

void putData30(BYTE *a, DWORD d, BYTE s) {
    cpu->ssw = (s == 1) ? 0x0110 : (s == 2) ? 0x0120 : 0x0100;          // data fault write size B, W or L
#ifdef PAGE_CACHE30
    DWORD flags;
    BYTE *h = pc30_lookup_w(pc30w, d, cpu->fc, s, &flags);
    if (h) {                                // same order as WriteMEM30NOMMU: a[0] = least significant byte
        if (flags & PC30_WATCH)
            Dbg_Watch(d, s, true, a);
        System.bus = BUS_OK;
        for (int i = s; i > 0; )
            h[--i] = *a++;
        if (flags & PC30_VRAM)
            Fb_Dirty = 1;
        System.dcycles += 2;
        return;
    }
#endif
    if (dbg_watch_on)                       // watchpoints: never in the page cache, checked here
        Dbg_Watch(d, s, true, a);
    DWORD delta = cpu->pageSize - (d & cpu->pageMask);                  // page size
    if (delta >= s) {
        WriteMEM30(a, d, s);
    } else {                                // use an example with s=4 and delta=1
        WriteMEM30(a+s-delta, d, delta);            // at d there is one byte of MSB, so to be written at the end
        if (System.bus == BUS_OK)                   // test is mandatory when a long write cross a page :(
            WriteMEM30(a, d+delta, s-delta);        // ie delta = 1, s = 4, so at d+1 there are 3 bytes of LSB so to be written at start so a
    }
#ifdef PAGE_CACHE30
    if (System.bus == BUS_OK)
        pc30_fill(pc30w, d, cpu->fc, true);
#endif
    System.dcycles += 2;
}

void getData30(BYTE *a, DWORD d, BYTE s) {
    cpu->ssw = (s == 1) ? 0x0150 : (s == 2) ? 0x0160 : 0x0140;         // data fault read
#ifdef PAGE_CACHE30
    DWORD flags;
    BYTE *h = pc30_lookup_w(pc30, d, cpu->fc, s, &flags);
    if (h) {                                // same order as ReadMEM30NOMMU: a[0] = least significant byte
        if (flags & PC30_WATCH)
            Dbg_Watch(d, s, false, NULL);
        System.bus = BUS_OK;
        for (int i = s; i > 0; )
            *a++ = h[--i];
        System.dcycles += 2;
        return;
    }
#endif
    if (dbg_watch_on)                       // watchpoints: never in the page cache, checked here
        Dbg_Watch(d, s, false, NULL);
    DWORD delta = cpu->pageSize - (d & cpu->pageMask);                 // pages size
    if (delta >= s) {
        ReadMEM30(a, d, s);
    } else {                                // use an example with s=4 and delta=1
        ReadMEM30(a+s-delta, d, delta);         // at d there is one byte of MSB, so to be written at the end
        if (System.bus == BUS_OK)               // test is mandatory when a long write cross a page :(
            ReadMEM30(a, d+delta, s-delta);     // ie delta = 1, s = 4, so at d+1 there are 3 bytes of LSB so to be written at start so a
    }
#ifdef PAGE_CACHE30
    if (System.bus == BUS_OK)
        pc30_fill(pc30, d, cpu->fc, false);
#endif
    System.dcycles += 2;
}

#ifdef PAGE_CACHE30
// last pc30 entry used to read code: avoids recomputing the entry
// for every word. A hit here is exactly a pc30_lookup hit (same entry:
// same granule and same FC give the same index), so no effect on the ATC nor on
// the cycles. Inline fast path: fetch30() in mem30.h.
PC30Entry *pc30_code = NULL;
#endif

void fetchOp30(BYTE *a) {             // full function (the inline fast path is fetch30, mem30.h)
    const BYTE fcd = cpu->fc & 0x4;
    const BYTE fcp = fcd | 0x2;     // program space
    cpu->fc = fcp;
//    cpu->ssw = 0xF000;         // fetch fault read size W, fault stage B & C, rerun  (seek at address + 4)
    cpu->ssw = 0x5000;         // ok for netbsd fetch fault read size W, fault stage B & C, rerun  (seek at address + 4)
    const DWORD pc = cpu->PC;
    if (pc & 0x00000001) {        // odd access as word
        System.lastMEM = pc;                // address of last access for error, full 32 bist of it
        System.lastRW = 0x10;               // read access
        System.bus = ADDRESS_ERROR;
        cpu->ssw |= cpu->fc;                // keep fc for programm access, normal must know if User or Supervisor
    } else {
#ifdef PAGE_CACHE30
        PC30Entry *e = pc30_code;
        if ((e != NULL) && (e->gen == pc30_gen) && (e->tag == ((pc & ~e->mask) | fcp)) &&
            ((pc & e->mask) + 2 <= e->mask + 1)) {
            const BYTE *h = e->host + (pc & e->mask);
            PC30_STAT(pc30_hit++);
            System.bus = BUS_OK;
            a[0] = h[1];
            a[1] = h[0];
        } else {
            DWORD flags;                    // code in a watched granule: a hit as well (no data watch)
            BYTE *h = pc30_lookup_w(pc30, pc, fcp, 2, &flags);
            if (h) {
                System.bus = BUS_OK;
                a[0] = h[1];
                a[1] = h[0];
                pc30_code = pc30_slot(pc30, pc, fcp);
            } else {
                ReadMEM30(a, pc, 2);
                if (System.bus == BUS_OK) {
                    pc30_fill(pc30, pc, fcp, false);
                    pc30_code = pc30_slot(pc30, pc, fcp);
                }
            }
        }
#else
        ReadMEM30(a, pc, 2);
#endif
    }
    cpu->fc = fcd | 0x1;      // data space
    System.dcycles += 2;        // good cache hit ...
    if (System.bus == BUS_OK) {
        cpu->PC += 2;
    }
}

