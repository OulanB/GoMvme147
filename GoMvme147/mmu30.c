//
//  mmu30.c
//  Mvme147
//
//  68030 MMU: table walks, ATC, transparent registers, translation,
//  PTEST / PLOAD / PFLUSH, register read and write (PMOVE).
//  (extracted from mc68030.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 11/02/2021. & Claude
//

#include "cpu30_int.h"
#include "mmu30.h"

#define DT_INVALID 0
#define DT_PAGE 1
#define DT_V4 2
#define DT_V8 3

#define ATC_NORMAL 0
#define ATC_EARLY 1
#define ATC_INVALID 2
#define ATC_INDIRECT 3

#define TBL_ENTRY       1
#define TBL_WP          2
#define TBL_MODIFIED    4
#define TBL_BUS         8   // bus error to do...

static char __buf[512] __attribute__((unused));   // disassembly for messages

static void updateP30(CPU30 *c30) {
    cpu->pageSize = (1 << cpu->TC.ps);
    cpu->pageMask = cpu->pageSize - 1;
}

//
//  68030 MMU - phases 0-3: unified table walk, fixes, 22-entry ATC.
//
//  Endianness: descriptors are read byte by byte in big-endian
//  (68030 format); no bit-field structure is used here,
//  so the code is independent of the host endianness.
//
//  References: MC68030 User's Manual, chap. 9, fig. 9-8 and 9-25 to 9-29.
//

#ifndef MMU30_TRACE_LO
#define MMU30_TRACE_LO  0x00000000
#endif
#ifndef MMU30_TRACE_HI
#define MMU30_TRACE_HI  0xFFFFFFFF
#endif
#ifndef MMU30_TRACE_MAX
#define MMU30_TRACE_MAX 2000        // max number of fault / walk traces
#endif

#ifndef DT_INVALID
#define DT_INVALID 0
#define DT_PAGE 1
#define DT_V4 2
#define DT_V8 3
#endif

// extern BYTE *GetPtrMEM30NOMMU(DWORD addr);
// extern bool RomPtrMEM30NOMMU(DWORD addr);

// ----------------------------------------------------------------------------
//  Result of a table walk
// ----------------------------------------------------------------------------

enum {                      // walk mode
    P30_MODE_TRANSLATE,     // normal access: updates U and M
    P30_MODE_LOAD,          // PLOAD: updates U and M
    P30_MODE_TEST,          // PTEST: no update, max level
    P30_MODE_PEEK           // debugger / disassembler: no side effects
};

enum {                      // reason the walk ended (for traces)
    P30_END_NORMAL,
    P30_END_EARLY,
    P30_END_INDIRECT,
    P30_END_ROOT,           // root pointer DT = page
    P30_END_INVALID,        // descriptor DT = invalid
    P30_END_LIMIT,          // limit violation
    P30_END_SUPER,          // supervisor violation (S bit)
    P30_END_BUSERR,         // bus error while reading a descriptor
    P30_END_LEVEL           // PTEST: requested level reached
};

#define P30_LOG_MAX 8

typedef struct {
    DWORD pa;               // full physical address (if !fault)
    bool  fault;            // => ATC entry with B=1 (invalid, limit, S, bus error)
    bool  berr;             // bus error while reading a descriptor
    bool  lim;              // limit violation
    bool  inv;              // invalid descriptor
    bool  sbit;             // an S bit was encountered
    bool  sviol;            // S bit and user access
    bool  wp;               // OR of the WP bits encountered
    bool  ci;               // CI of the page descriptor
    bool  m;                // M of the page descriptor (after update)
    BYTE  n;                // number of descriptors read (MMUSR.N)
    BYTE  end;              // P30_END_xxx
    DWORD lastDesc;         // physical address of the last descriptor read (PTEST An)
    BYTE  nlog;             // log of the descriptors read (traces)
    struct { DWORD addr; BYTE size; BYTE step; BYTE lvl; DWORD idx; DWORD d0, d1; } log[P30_LOG_MAX];
} P30Walk;

static const char *__p30_end_name[] __attribute__((unused)) = {   // traces MMU30_TRACE_*
    "NORMAL", "EARLY", "INDIRECT", "ROOT", "INVALID", "LIMIT", "SUPER", "BUSERR", "LEVEL"
};

#if defined(MMU30_TRACE_FAULT) || defined(MMU30_TRACE_PTEST) || defined(MMU30_TRACE_WALK) || defined(MMU30_TRACE_REG) || defined(MMU30_TRACE_ATC)
static int __p30_trace_count = 0;
#define P30_OUT (debugFd ? debugFd : stderr)

static void p30_trace_walk(CPU30 *c30, const char *what, BYTE fc, DWORD la, bool write, const P30Walk *w) {
    if (__p30_trace_count >= MMU30_TRACE_MAX) return;
    __p30_trace_count++;
    FILE *f = P30_OUT;
    fprintf(f, "MMU30 %s PC=%08X fc=%d la=%08X %c TC=%08X %s=%08X_%08X -> %s",
            what, cpu->savedPC, fc, la, write ? 'W' : 'R', cpu->TC.l,
            ((cpu->TC.l & 0x02000000) && (fc & 4)) ? "SRP" : "CRP",
            ((cpu->TC.l & 0x02000000) && (fc & 4)) ? cpu->SRP.dw1 : cpu->CRP.dw1,
            ((cpu->TC.l & 0x02000000) && (fc & 4)) ? cpu->SRP.dw0 : cpu->CRP.dw0,
            __p30_end_name[w->end]);
    if (w->fault) fprintf(f, " FAULT(B)");
    else fprintf(f, " pa=%08X", w->pa);
    fprintf(f, " n=%d wp=%d m=%d ci=%d s=%d l=%d\n", w->n, w->wp, w->m, w->ci, w->sbit, w->lim);
    for (int i = 0; i < w->nlog; i++) {
        if (w->log[i].size == 8)
            fprintf(f, "      [%d] @%08X : %08X %08X\n", i, w->log[i].addr, w->log[i].d0, w->log[i].d1);
        else
            fprintf(f, "      [%d] @%08X : %08X\n", i, w->log[i].addr, w->log[i].d0);
    }
}
#endif

// ----------------------------------------------------------------------------
//  Helpers
// ----------------------------------------------------------------------------

static inline DWORD p30_rd32(const BYTE *p) {           // big-endian read
#ifdef CPU30_MT
    if (!((uintptr_t)p & 3)) return __builtin_bswap32(__atomic_load_n((const uint32_t *)p, __ATOMIC_ACQUIRE));
#endif
    return ((DWORD)p[0] << 24) | ((DWORD)p[1] << 16) | ((DWORD)p[2] << 8) | (DWORD)p[3];
}

// lw = first long word of a long descriptor (or of the root pointer): L/U(31) LIMIT(30-16)
static inline bool p30_limit_ok(DWORD lw, DWORD idx) {
    DWORD limit = (lw >> 16) & 0x7FFF;
    if (lw & 0x80000000) return idx >= limit;           // L/U = 1: lower limit
    return idx <= limit;                                // L/U = 0: upper limit
}

// Transparent translation (TTx): computed directly from the register value
//   31-24 base, 23-16 mask, 15 E, 10 CI, 9 R/W, 8 RWM, 6-4 FC base, 2-0 FC mask
static inline bool p30_tt_hit(DWORD tt, BYTE fc, DWORD la, bool write) {
    if (!(tt & 0x00008000)) return false;                               // E
    DWORD lam = (tt >> 16) & 0xFF;
    if ((((la >> 24) ^ (tt >> 24)) & ~lam & 0xFF) != 0) return false;   // address
    DWORD fcm = tt & 7;
    if ((((DWORD)fc ^ (tt >> 4)) & ~fcm & 7) != 0) return false;        // FC
    if (!(tt & 0x00000100)) {                                           // RWM = 0: R/W is checked
        bool rw_read = (tt & 0x00000200) != 0;                          // 1: transparent reads
        if (rw_read == write) return false;
    }
    return true;
}

static inline bool p30_tt_match(CPU30 *c30, BYTE fc, DWORD la, bool write) {
    return p30_tt_hit(cpu->TT0.l, fc, la, write) || p30_tt_hit(cpu->TT1.l, fc, la, write);
}

// read a descriptor (4 or 8 bytes) in physical memory
static bool p30_fetch(CPU30 *c30, P30Walk *w, DWORD addr, BYTE size, DWORD *d0, DWORD *d1, BYTE **pp) {
    BYTE *p = GetPtrMEM30NOMMU(addr);
    BYTE *p2 = (size == 8) ? GetPtrMEM30NOMMU(addr + 4) : p;
    w->lastDesc = addr;
    if ((p == NULL) || (p2 == NULL)) return false;
    *d0 = p30_rd32(p);
    *d1 = (size == 8) ? p30_rd32(p2) : 0;
    *pp = p;
    cpu->dcycles += (size == 8) ? 4 : 2;
    if (w->nlog < P30_LOG_MAX) {
        w->log[w->nlog].addr = addr;
        w->log[w->nlog].size = size;
        w->log[w->nlog].d0 = *d0;
        w->log[w->nlog].d1 = *d1;
        w->nlog++;
    }
    return true;
}

#ifdef CPU30_MT
// s98: other CPUs may change the descriptor at the same time. The bits are set only if it is still
// `d0`, as with the locked cycle of the 68030; otherwise the table walk starts again.
static bool p30_try_hist(CPU30 *c30, DWORD addr, BYTE *p, BYTE bits, DWORD d0) {
    if ((d0 & bits) == bits) return true;
    if (RomPtrMEM30NOMMU(addr)) return true;
    cpu->dcycles += 2;
    uint32_t e = __builtin_bswap32(d0);
    return __atomic_compare_exchange_n((uint32_t *)p, &e, __builtin_bswap32(d0 | bits), false,
                                       __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
#define P30_SET_HIST(bits) do { if (!p30_try_hist(c30, addr, p, (bits), d0)) goto again; d0 |= (bits); } while (0)
#else
// sets bits (U = 0x08, M = 0x10) in the least significant byte of the 1st long word
// (byte at address addr+3 in big-endian), no effect if the table is in ROM
static inline void p30_set_hist(CPU30 *c30, DWORD addr, BYTE *p, BYTE bits) {
    if ((p[3] & bits) == bits) return;                  // already set: no write cycle
    if (RomPtrMEM30NOMMU(addr)) return;                 // write has no effect in ROM
    p[3] |= bits;
    cpu->dcycles += 2;
}
#define P30_SET_HIST(bits) p30_set_hist(c30, addr, p, (bits))
#endif

// ----------------------------------------------------------------------------
//  Table walk (fig. 9-25 to 9-29)
//
//  maxLevel: max number of descriptors read (PTEST level 1-7), 7 otherwise.
// ----------------------------------------------------------------------------

enum { P30_STEP_FC, P30_STEP_INDEX, P30_STEP_INDIRECT };

static void p30_walk(CPU30 *c30, BYTE fc, DWORD la, bool write, int mode, BYTE maxLevel, P30Walk *w) {
#ifdef CPU30_MT
again:
#endif
    w->pa = la;
    w->fault = w->berr = w->lim = w->inv = w->sbit = w->sviol = false;
    w->wp = w->ci = w->m = false;
    w->n = 0;
    w->end = P30_END_NORMAL;
    w->lastDesc = 0;
    w->nlog = 0;

    const bool  upd   = (mode == P30_MODE_TRANSLATE) || (mode == P30_MODE_LOAD);
    const DWORD tc    = cpu->TC.l;
    const BYTE  ps    = (tc >> 20) & 0xF;
    const BYTE  is    = (tc >> 16) & 0xF;
    const BYTE  ti[5] = { (BYTE)((tc >> 12) & 0xF), (BYTE)((tc >> 8) & 0xF),
                          (BYTE)((tc >> 4) & 0xF),  (BYTE)(tc & 0xF), 0 };
    const DWORD pmask = (ps >= 8) ? ((1u << ps) - 1) : 0xFF;
    const bool  super = (fc & 4) != 0;
    const bool  fcl   = (tc & 0x01000000) != 0;

    // root pointer choice: SRP iff SRE and FC2 (table 9-2), independent of FCL
    DWORD rp_hi, rp_lo;
    if ((tc & 0x02000000) && super) {
        rp_hi = cpu->SRP.dw1; rp_lo = cpu->SRP.dw0;
    } else {
        rp_hi = cpu->CRP.dw1; rp_lo = cpu->CRP.dw0;
    }

    DWORD rest     = la << is;          // remaining index bits, left-aligned
    BYTE  used     = is;                // number of most significant LA bits consumed
    BYTE  lvl      = 0;                 // next TIx (0 = TIA)
    DWORD lastLong = rp_hi;             // 1st word of the last long descriptor (limit source)
    bool  limitOn  = true;              // the root pointer is a long descriptor
    BYTE  dt       = rp_hi & 3;
    DWORD ta       = rp_lo & 0xFFFFFFF0;
    BYTE  size;
    int   step;
    DWORD addr = 0, d0 = 0, d1 = 0;
    DWORD idx = 0;                      // index of the last TIx lookup (debugger log)
    BYTE  *p = NULL;

    if (dt == DT_INVALID) {             // forbidden (configuration exception on PMOVE)
        w->inv = true;
        w->end = P30_END_INVALID;
        goto done;
    }
    if (dt == DT_PAGE) {                // no table: PA = TA + LA, limit on the TIA index
        if (ti[0] && !p30_limit_ok(rp_hi, rest >> (32 - ti[0]))) {
            w->lim = true;
            w->end = P30_END_LIMIT;
            goto done;
        }
        w->pa = (rp_lo & 0xFFFFFFF0) + la;
        w->end = P30_END_ROOT;
        goto done;
    }
    size = (dt == DT_V4) ? 4 : 8;
    step = fcl ? P30_STEP_FC : P30_STEP_INDEX;

    for (;;) {
        // ---- address of the next descriptor ----
        if (step == P30_STEP_FC) {
            addr = ta + (DWORD)fc * size;                   // no limit check at FC level
        } else if (step == P30_STEP_INDEX) {
            BYTE  tix = ti[lvl];
            if (tix == 0) {                                 // inconsistent TC (should not happen)
                w->inv = true;
                w->end = P30_END_INVALID;
                goto done;
            }
            idx = rest >> (32 - tix);
            if (limitOn && !p30_limit_ok(lastLong, idx)) {
                w->lim = true;
                w->end = P30_END_LIMIT;
                goto done;
            }
            rest = (tix < 32) ? (rest << tix) : 0;
            used += tix;
            lvl++;
            addr = ta + idx * size;
        }                                                   // P30_STEP_INDIRECT: addr already computed

        if (w->n >= maxLevel) {                             // PTEST level n
            w->end = P30_END_LEVEL;
            goto done;
        }
        if (!p30_fetch(c30, w, addr, size, &d0, &d1, &p)) {
            w->berr = true;
            w->end = P30_END_BUSERR;
            goto done;
        }
        if (w->nlog) {                                      // what this descriptor was (debugger)
            w->log[w->nlog - 1].step = (BYTE)step;
            w->log[w->nlog - 1].lvl  = (BYTE)(lvl ? lvl - 1 : 0);
            w->log[w->nlog - 1].idx  = (step == P30_STEP_FC) ? fc : idx;
        }
        w->n++;

        const bool isLong = (size == 8);
        dt = d0 & 3;

        if (step == P30_STEP_INDIRECT && dt != DT_PAGE) {   // the target of an indirect must be a page
            w->inv = true;
            w->end = P30_END_INVALID;
            goto done;
        }

        if (dt == DT_INVALID) {
            w->inv = true;
            w->end = P30_END_INVALID;
            goto done;
        }

        if (dt == DT_PAGE) {
            // ----- page descriptor (normal, early or indirect target) -----
            const bool sHere = isLong && (d0 & 0x00000100);
            const bool wpAll = w->wp || (d0 & 0x00000004);
            const bool sViol = !super && (w->sbit || sHere);
            if (upd) {
                BYTE bits = 0x08;                                   // U
                if (write && !wpAll && !sViol) bits |= 0x10;        // M: never if WP or S violation
                P30_SET_HIST(bits);
            }
            w->wp   = wpAll;
            w->sbit = w->sbit || sHere;
            w->ci   = (d0 & 0x00000040) != 0;
#ifdef CPU30_MT
            w->m    = (d0 & 0x10) != 0;                             // value after update
#else
            w->m    = (p[3] & 0x10) != 0;                           // value after update
#endif
            if (sViol) {
                w->sviol = true;
                w->end = P30_END_SUPER;
                goto done;
            }
            const DWORD pageAddr = (isLong ? d1 : d0) & 0xFFFFFF00;
            const bool  last = (step == P30_STEP_INDIRECT) ||
                               ((step == P30_STEP_INDEX) && ((lvl >= 4) || (ti[lvl] == 0)));
            if (!last) {
                // early termination: if long format, the limit applies to the NEXT index
                if (isLong && ti[lvl] && !p30_limit_ok(d0, rest >> (32 - ti[lvl]))) {
                    w->lim = true;
                    w->end = P30_END_LIMIT;
                    goto done;
                }
                w->end = P30_END_EARLY;
            } else {
                w->end = (step == P30_STEP_INDIRECT) ? P30_END_INDIRECT : P30_END_NORMAL;
            }
            // PA = page address + part of the logical address not used by the lookup
            // (addition, fig. 9-27; for a normal end remMask == pmask)
            const DWORD remMask = (used >= 32) ? 0 : (0xFFFFFFFFu >> used);
            w->pa = (pageAddr & ~pmask) + (la & (remMask | pmask));
            goto done;
        }

        // ----- table descriptor (DT = 4 or 8 bytes) -----
        if (step == P30_STEP_INDIRECT) {        // impossible (tested above)
            w->inv = true;
            w->end = P30_END_INVALID;
            goto done;
        }
        const BYTE nsize = (dt == DT_V4) ? 4 : 8;
        const bool more  = (step == P30_STEP_FC) ? (ti[0] != 0) : ((lvl < 4) && (ti[lvl] != 0));
        size = nsize;
        if (!more) {
            // no more TIx: INDIRECT descriptor (fig. 9-17/9-18) = address (bits 31-2) + DT.
            // It has no U, no WP, no S: they are not read and it is not written
            // (writing U would corrupt bit 3 of the address).
            addr = (isLong ? d1 : d0) & 0xFFFFFFFC;
            step = P30_STEP_INDIRECT;
            continue;
        }
        if (upd) P30_SET_HIST(0x08);            // U
        if (d0 & 0x00000004) w->wp = true;      // WP
        if (isLong && (d0 & 0x00000100)) {
            w->sbit = true;
            if (!super) {                       // end of lookup, ATC entry with B
                w->sviol = true;
                w->end = P30_END_SUPER;
                goto done;
            }
        }
        limitOn  = isLong;
        lastLong = d0;
        ta       = (isLong ? d1 : d0) & 0xFFFFFFF0;
        step     = P30_STEP_INDEX;
    }

done:
    w->fault = w->inv || w->lim || w->berr || w->sviol;
    if (w->fault) w->pa = la;
#ifdef MMU30_TRACE_WALK
    if ((la >= MMU30_TRACE_LO) && (la <= MMU30_TRACE_HI))
        p30_trace_walk(c30, "walk", fc, la, write, w);
#endif
}

// ============================================================================
//  ATC: Address Translation Cache (22 entries, fully associative)
//
//  MC68030 UM 9.3: each entry holds FC + logical page address (tag)
//  and physical page address + B, CI, WP, M (data).  An ATC lookup
//  costs no cycles; only the table walk (miss) does.
//  Replacement: pseudo-LRU (timestamp), invalid entries first.
// ============================================================================


// 1: a faulting translation (invalid descriptor, limit, S, bus error)
//     creates an entry with B = 1, like the real 68030 (the system must do
//     PFLUSH after fixing its tables).
// 0: (debug) faults are never stored in the ATC.
#ifndef MMU30_ATC_CACHE_FAULTS
#define MMU30_ATC_CACHE_FAULTS 1
#endif

// #define MMU30_TRACE_ATC          // PFLUSH, FD, periodic statistics

// entries, clock and last entry used: c30->Mmu (CPU30_MMU, mmu30.h), one ATC per CPU

#ifdef MMU30_TRACE_ATC
static unsigned long p30_atc_hits = 0, p30_atc_misses = 0, p30_atc_mupd = 0, p30_atc_flushes = 0;
static void p30_atc_stats(void) {
    if (((p30_atc_hits + p30_atc_misses) & 0xFFFFF) == 0)
        fprintf(P30_OUT, "MMU30 ATC hits=%lu misses=%lu M-update=%lu flushes=%lu\n",
                p30_atc_hits, p30_atc_misses, p30_atc_mupd, p30_atc_flushes);
}
#endif

static inline DWORD p30_pmask(CPU30 *c30) {
    BYTE ps = (cpu->TC.l >> 20) & 0xF;
    return (ps >= 8) ? ((1u << ps) - 1) : 0xFF;
}

static P30AtcEntry *p30_atc_find(CPU30 *c30, BYTE fc, DWORD lpage) {
    P30AtcEntry *e = &Mmu->atc[Mmu->atcLast];
    if (e->v && e->lpage == lpage && e->fc == fc) return e;
    for (int i = 0; i < P30_ATC_SIZE; i++) {
        e = &Mmu->atc[i];
        if (e->v && e->lpage == lpage && e->fc == fc) {
            Mmu->atcLast = i;
            return e;
        }
    }
    return NULL;
}

// loads (or replaces) the entry for (fc, lpage) with the result of a walk
static P30AtcEntry *p30_atc_load(CPU30 *c30, P30AtcEntry *e, BYTE fc, DWORD lpage, DWORD pmask, const P30Walk *w) {
    if (e == NULL) {
        int victim = -1;
        DWORD oldest = 0;
        for (int i = 0; i < P30_ATC_SIZE; i++) {
            if (!Mmu->atc[i].v) { victim = i; break; }
            if ((victim < 0) || ((DWORD)(Mmu->atcClock - Mmu->atc[i].stamp) > oldest)) {
                victim = i;
                oldest = Mmu->atcClock - Mmu->atc[i].stamp;
            }
        }
        e = &Mmu->atc[victim];
    }
    e->v     = true;
    e->fc    = fc;
    e->lpage = lpage;
    e->b     = w->fault;
    e->wp    = w->wp;
    e->m     = w->m;
    e->ci    = w->ci;
    e->ppage = w->fault ? 0 : (w->pa & ~pmask);
    e->stamp = ++Mmu->atcClock;
    Mmu->atcLast = (int)(e - Mmu->atc);
    return e;
}

// PFLUSHA, and flush by PMOVE (FD = 0) to TC, SRP, CRP, TT0, TT1

void Mmu30_AtcFlushAll(CPU30 *c30) {
    Mem30_CacheFlush(c30);
    for (int i = 0; i < P30_ATC_SIZE; i++) Mmu->atc[i].v = false;
#ifdef MMU30_TRACE_ATC
    p30_atc_flushes++;
#endif
}

// PFLUSH fc,#mask[,<ea>]: invalidates the entries whose FC bits selected
// by the mask are equal; with <ea>, only the page of that address.
void Mmu30_AtcFlush(CPU30 *c30, BYTE fc, BYTE mask, bool useEa, DWORD la) {
    Mem30_CacheFlush(c30);
    DWORD lpage = la & ~p30_pmask(c30);
    for (int i = 0; i < P30_ATC_SIZE; i++) {
        P30AtcEntry *e = &Mmu->atc[i];
        if (!e->v) continue;
        if (((e->fc ^ fc) & mask & 7) != 0) continue;
        if (useEa && (e->lpage != lpage)) continue;
        e->v = false;
    }
#ifdef MMU30_TRACE_ATC
    p30_atc_flushes++;
    fprintf(P30_OUT, "MMU30 PFLUSH fc=%d mask=%d%s%08X\n", fc, mask, useEa ? " ea=" : " ", useEa ? la : 0);
#endif
}

// ============================================================================
//  Public API (same signatures as the old code)
// ============================================================================

//
// translation for an access (called by ReadMEM30 / WriteMEM30)
// On a fault: cpu->bus = BUS_ERROR (exception generated by the caller)
//
DWORD Mmu30_Translate(CPU30 *c30, BYTE fc, DWORD la, bool write) {
    if (fc == 7) return la;                         // CPU space: never translated
    if (p30_tt_match(c30, fc, la, write)) return la;     // transparent (independent of TC.E)
    if ((cpu->TC.l & 0x80000000) == 0) return la;   // translation disabled

    const DWORD pmask = p30_pmask(c30);
    const DWORD lpage = la & ~pmask;
    P30AtcEntry *e = p30_atc_find(c30, fc, lpage);

    // ATC miss, or write to a page whose M = 0 (neither B nor WP):
    // table walk (sets U/M), then the entry is (re)loaded
    if ((e == NULL) || (write && !e->b && !e->wp && !e->m)) {
        P30Walk w;
#ifdef MMU30_TRACE_ATC
        if (e) p30_atc_mupd++; else p30_atc_misses++;
        p30_atc_stats();
#endif
        p30_walk(c30, fc, la, write, P30_MODE_TRANSLATE, 7, &w);
#if !MMU30_ATC_CACHE_FAULTS
        if (w.fault) {
            if (e) e->v = false;
            cpu->bus = BUS_ERROR;
#ifdef MMU30_TRACE_FAULT
            p30_trace_walk(c30, "FAULT", fc, la, write, &w);
#endif
            return la;
        }
#endif
        e = p30_atc_load(c30, e, fc, lpage, pmask, &w);
#ifdef MMU30_TRACE_FAULT
        if (e->b || (write && e->wp))
            p30_trace_walk(c30, e->b ? "FAULT" : "FAULT-WP", fc, la, write, &w);
#endif
    } else {
        e->stamp = ++Mmu->atcClock;
#ifdef MMU30_TRACE_ATC
        p30_atc_hits++;
        p30_atc_stats();
#endif
#ifdef MMU30_TRACE_FAULT
        if (e->b || (write && e->wp)) {
            if (__p30_trace_count < MMU30_TRACE_MAX) {
                __p30_trace_count++;
                fprintf(P30_OUT, "MMU30 %s(ATC) PC=%08X fc=%d la=%08X %c\n",
                        e->b ? "FAULT" : "FAULT-WP", cpu->savedPC, fc, la, write ? 'W' : 'R');
            }
        }
#endif
    }

    if (e->b || (write && e->wp)) {
        cpu->bus = BUS_ERROR;
        return la;
    }
    return e->ppage | (la & pmask);
}

//
// translation without side effects (debugger, disassembler, Peek)
// returns 0xFFFFFFFF if no translation (expected by PeekMEM30MMU)
//
DWORD Mmu30_FindTranslate(CPU30 *c30, BYTE fc, DWORD la, bool write) {
    if (fc == 7) return la;
    if (p30_tt_match(c30, fc, la, write)) return la;
    if ((cpu->TC.l & 0x80000000) == 0) return la;
    const DWORD pmask = p30_pmask(c30);
    P30AtcEntry *e = p30_atc_find(c30, fc, la & ~pmask);  // does not modify the LRU
    if (e && !e->b) return e->ppage | (la & pmask);
    P30Walk w;
    p30_walk(c30, fc, la, write, P30_MODE_PEEK, 7, &w);
    if (w.fault) {
        cpu->bus = BUS_ERROR;                     // like the old code (Peek restores cpu->bus)
        return 0xFFFFFFFF;
    }
    return w.pa;
}

//
// Debugger: table walk without side effects (no U / M update, no ATC change, cycles restored),
// with the list of the descriptors read.
//
void Mmu30_DebugWalk(CPU30 *c30, BYTE fc, DWORD la, bool write, MMU30_WALKINFO *out) {
    memset(out, 0, sizeof(*out));
    out->tt = (fc != 7) && p30_tt_match(c30, fc, la, write);
    out->enabled = (cpu->TC.l & 0x80000000) != 0;
    out->srp = ((cpu->TC.l & 0x02000000) && (fc & 4)) != 0;
    if (fc == 7 || out->tt || !out->enabled) {
        out->pa = la;
        return;
    }
    SDWORD cycles = cpu->dcycles;
    BUS_STATE bus = cpu->bus;
    P30Walk w;
    p30_walk(c30, fc, la, write, P30_MODE_PEEK, 7, &w);
    cpu->dcycles = cycles;
    cpu->bus = bus;
    out->pa = w.pa;
    out->fault = w.fault;
    out->berr = w.berr; out->lim = w.lim; out->inv = w.inv; out->sviol = w.sviol;
    out->wp = w.wp; out->ci = w.ci; out->m = w.m;
    out->end = w.end;
    out->n = w.nlog;
    for (int i = 0; i < w.nlog && i < MMU30_WALK_MAX; i++) {
        out->d[i].addr = w.log[i].addr;
        out->d[i].size = w.log[i].size;
        out->d[i].step = w.log[i].step;
        out->d[i].lvl  = w.log[i].lvl;
        out->d[i].idx  = w.log[i].idx;
        out->d[i].d0   = w.log[i].d0;
        out->d[i].d1   = w.log[i].d1;
    }
}

// Debugger: copy of ATC entry i (false if i is out of range)
bool Mmu30_DebugAtc(CPU30 *c30, int i, MMU30_ATCINFO *out) {
    if (i < 0 || i >= P30_ATC_SIZE) return false;
    const P30AtcEntry *e = &Mmu->atc[i];
    out->v = e->v; out->fc = e->fc; out->lpage = e->lpage; out->ppage = e->ppage;
    out->b = e->b; out->wp = e->wp; out->m = e->m; out->ci = e->ci;
    out->age = Mmu->atcClock - e->stamp;
    return true;
}

//
// PTEST: updates MMUSR, returns the address of the last descriptor read (for An)
// level 0: ATC (and TTx) lookup; level 1-7: table walk.
// PTEST never modifies the ATC.
//
DWORD Mmu30_Test(CPU30 *c30, BYTE fc, BYTE level, DWORD la, bool write) {
    P30SR sr;
    sr.w = 0;
    DWORD lastAddr = 0;

    if (level == 0) {
        if (p30_tt_match(c30, fc, la, write)) {
            sr.t = 1;
        } else {
            P30AtcEntry *e = p30_atc_find(c30, fc, la & ~p30_pmask(c30));
            if (e == NULL) {
                sr.i = 1;                           // no resident entry
            } else {
                sr.b  = e->b;
                sr.i  = e->b;
                sr.wr = e->wp;
                sr.m  = e->m;
            }
        }
    } else {
        P30Walk w;
        p30_walk(c30, fc, la, write, P30_MODE_TEST, level, &w);
        sr.b  = w.berr;
        sr.l  = w.lim;
        sr.s  = w.sbit && !(fc & 4);
        sr.wr = w.wp;
        sr.i  = w.inv || w.berr || w.lim;
        sr.m  = w.m;
        sr.n  = w.n;
        lastAddr = w.lastDesc;
#ifdef MMU30_TRACE_PTEST
        p30_trace_walk(c30, "PTEST", fc, la, write, &w);
#endif
    }
    cpu->bus = BUS_OK;                            // PTEST never causes a fault
    cpu->MMUSR.w = sr.w;
#ifdef MMU30_TRACE_PTEST
    fprintf(P30_OUT, "MMU30 PTEST%c fc=%d la=%08X level=%d -> MMUSR=%04X A=%08X\n",
            write ? 'W' : 'R', fc, la, level, sr.w, lastAddr);
#endif
    return lastAddr;
}

//
// PLOAD: walk with U/M update and loading of the ATC entry
// (an existing entry for the same page is replaced)
//
void Mmu30_Load(CPU30 *c30, BYTE fc, DWORD la, bool write) {
    if (fc == 7) return;
    Mem30_CacheFlush(c30);
    if (p30_tt_match(c30, fc, la, write)) return;        // no ATC entry for a transparent block
    const DWORD pmask = p30_pmask(c30);
    const DWORD lpage = la & ~pmask;
    P30Walk w;
    p30_walk(c30, fc, la, write, P30_MODE_LOAD, 7, &w);
    p30_atc_load(c30, p30_atc_find(c30, fc, lpage), fc, lpage, pmask, &w);
#ifdef MMU30_TRACE_PTEST
    p30_trace_walk(c30, write ? "PLOADW" : "PLOADR", fc, la, write, &w);
#endif
    cpu->bus = BUS_OK;                            // PLOAD does not cause a bus error
}

//
// decoding of the FC field of PTEST / PLOAD / PFLUSH instructions (bits 4-0)
//   10XXX : #XXX   01RRR : Dn   00000 : SFC   00001 : DFC
//
BYTE Mmu30_DecodeFc(CPU30 *c30, WORD pop) {
    if (pop & 0x0010) return pop & 0x0007;
    if (pop & 0x0008) return cpu->R[pop & 7].b[0] & 7;
    if ((pop & 0x1F) == 0) return cpu->SFC & 7;
    if ((pop & 0x1F) == 1) return cpu->DFC & 7;
    fprintf(stderr, "MMU30 unknown fc field : %02X\n", pop & 0x001F);
    return 0;
}

#ifdef MMU30_TRACE_REG
static void p30_trace_reg(CPU30 *c30, BYTE reg) {
    FILE *f = P30_OUT;
    switch (reg) {
        case 0: {
            DWORD tc = cpu->TC.l;
            fprintf(f, "MMU30 TC=%08X E=%d SRE=%d FCL=%d PS=%d IS=%d TI=%d,%d,%d,%d\n", tc,
                    (tc >> 31) & 1, (tc >> 25) & 1, (tc >> 24) & 1, (tc >> 20) & 0xF, (tc >> 16) & 0xF,
                    (tc >> 12) & 0xF, (tc >> 8) & 0xF, (tc >> 4) & 0xF, tc & 0xF);
            break;
        }
        case 2: case 3: {
            P30RPR *rp = (reg == 2) ? &cpu->SRP : &cpu->CRP;
            fprintf(f, "MMU30 %s=%08X_%08X L/U=%d LIMIT=%04X DT=%d TA=%08X\n", (reg == 2) ? "SRP" : "CRP",
                    rp->dw1, rp->dw0, (rp->dw1 >> 31) & 1, (rp->dw1 >> 16) & 0x7FFF, rp->dw1 & 3, rp->dw0 & 0xFFFFFFF0);
            break;
        }
        case 5: case 6: {
            DWORD tt = (reg == 5) ? cpu->TT0.l : cpu->TT1.l;
            fprintf(f, "MMU30 TT%d=%08X base=%02X mask=%02X E=%d CI=%d RW=%d RWM=%d FCB=%d FCM=%d\n", reg - 5, tt,
                    tt >> 24, (tt >> 16) & 0xFF, (tt >> 15) & 1, (tt >> 10) & 1, (tt >> 9) & 1, (tt >> 8) & 1,
                    (tt >> 4) & 7, tt & 7);
            break;
        }
        default:
            break;
    }
}
#endif

void Mmu30_ReadReg(CPU30 *c30, const EA *ea, EAV *v) {
    switch (ea->reg) {
        case 0:     // TC  .L
            v->data.l = cpu->TC.l;
            break;
        case 2:     // SRP .Q
            v->data.l = cpu->SRP.dw0;
            v->data2.l = cpu->SRP.dw1;
            break;
        case 3:     // CRP .Q
            v->data.l = cpu->CRP.dw0;
            v->data2.l = cpu->CRP.dw1;
            break;
        case 4:     // MMMUSR .W
            v->data.w[0] = cpu->MMUSR.w;
            break;
        case 5:     // TT0 .L
            v->data.l = cpu->TT0.l;
            break;
        case 6:     // TT1 .L
            v->data.l = cpu->TT1.l;
            break;
        default:
            break;
    }
}

// TO DO take care of FD flag in op
void Mmu30_WriteReg(CPU30 *c30, const EA *ea) {
    if (ea->reg != 4) Mem30_CacheFlush(c30);       // TC, SRP, CRP, TT0, TT1: even with FD = 1
    switch (ea->reg) {
        case 0:     // TC  .L
            cpu->TC.l = cpu->result.l;
#ifdef DEBUG_MMU
            fprintf(stderr, "->TC : %08X\n", cpu->TC.l);
            fprintf(stderr, "->TC : %04X %04X\n", cpu->TC.w[1], cpu->TC.w[0]);
            fprintf(stderr, "->TC : E:%d SRE:%d FCL:%d PS:%X IS:%d TIA:%d TIB:%d TIC:%d TID:%d\n",
                    cpu->TC.e, cpu->TC.sre, cpu->TC.fcl, cpu->TC.ps, cpu->TC.is, cpu->TC.tia, cpu->TC.tib, cpu->TC.tic, cpu->TC.tid);
#endif
            if (cpu->TC.e) {
                if (((cpu->TC.ps + cpu->TC.is + cpu->TC.tia + cpu->TC.tib + cpu->TC.tic + cpu->TC.tid) != 32) ||
                    (cpu->TC.ps < 8))
                {
                    cpu->TC.e = 0;
                    cpu->vector = 56;      // configuration error
                } else {
                    updateP30(c30);
                }
            }
            if (cpu->TC.e == 0) {
                cpu->pageSize = 0x01000000;
                cpu->pageMask = 0x00FFFFFF;
            }
            break;
        case 1:     // not used
            break;
        case 2:     // SRP .Q
            cpu->SRP.dw0 = cpu->result.l;
            cpu->SRP.dw1 = cpu->result2.l;
            if (cpu->SRP.dt == DT_INVALID) {
                cpu->vector = 56;      // configuration error
            }
#ifdef DEBUG_MMU
            fprintf(stderr, "->SRP : %08X %08X\n",  cpu->SRP.dw0,cpu->SRP.dw1);
            fprintf(stderr, "->SRP : Limit:%04X, DT:%d, PA:%08X\n",
                    cpu->SRP.limit, cpu->SRP.dt, cpu->SRP.ta);
#endif
            break;
        case 3:     // CRP .Q
            cpu->CRP.dw0 = cpu->result.l;
            cpu->CRP.dw1 = cpu->result2.l;
            if (cpu->CRP.dt == DT_INVALID) {
                cpu->vector = 56;      // configuration error
            }
#ifdef DEBUG_MMU
            fprintf(stderr, "->CRP : %08X %08X\n",  cpu->CRP.dw0,cpu->CRP.dw1);
            fprintf(stderr, "->CRP : Limit:%04X, DT:%d, PA:%08X\n",
                    cpu->CRP.limit, cpu->CRP.dt, cpu->CRP.ta);
#endif
            break;
        case 4:     // MMUSR .W
            cpu->MMUSR.w = cpu->result.w[0];
            // fprintf(stderr, "->MMUSR : %02X\n", cpu->MMUSR.w);
            break;
        case 5:     // TT0 .L
            cpu->TT0.l = cpu->result.l;
            cpu->TT0_e = cpu->TT0.e ? true : false;
            cpu->TT0_fc_Nmask = ~cpu->TT0.fc_mask;
            cpu->TT0_fc_baseNmask = cpu->TT0.fc_base & cpu->TT0_fc_Nmask;
            cpu->TT0_la_Nmask = (~cpu->TT0.la_mask) << 24;
            cpu->TT0_la_baseNmask = (cpu->TT0.la_base << 24) & cpu->TT0_la_Nmask;
#ifdef DEBUG_MMU
            fprintf(stderr, "->TT0 : %08X ", cpu->TT0.l);
            fprintf(stderr, "LAB %02X LAM %02X E %d CI %d RW %d RWM %d FCB %d FCM %d\n", cpu->TT0.la_base, cpu->TT0.la_mask, cpu->TT0.e, cpu->TT0.ci, cpu->TT0.rw, cpu->TT0.rwm, cpu->TT0.fc_base, cpu->TT0.fc_mask);
#endif
            break;
        case 6:     // TT1 .L
            cpu->TT1.l = cpu->result.l;
            cpu->TT1_e = cpu->TT1.e ? true : false;
            cpu->TT1_fc_Nmask = ~cpu->TT1.fc_mask;
            cpu->TT1_fc_baseNmask = cpu->TT1.fc_base & cpu->TT1_fc_Nmask;
            cpu->TT1_la_Nmask = (~cpu->TT1.la_mask) << 24;
            cpu->TT1_la_baseNmask = (cpu->TT1.la_base << 24) & cpu->TT1_la_Nmask;
#ifdef DEBUG_MMU
            fprintf(stderr, "->TT1 : %08X ", cpu->TT1.l);
            fprintf(stderr, "LAB %02X LAM %02X E %d CI %d RW %d RWM %d FCB %d FCM %d\n", cpu->TT1.la_base, cpu->TT1.la_mask, cpu->TT1.e, cpu->TT1.ci, cpu->TT1.rw, cpu->TT1.rwm, cpu->TT1.fc_base, cpu->TT1.fc_mask);
#endif
            break;
        default:
            fprintf(stderr, "->unknow reg : %d\n", ea->reg);
            break;
    }
#if defined(MMU30_TRACE_REG)
    p30_trace_reg(c30, ea->reg);
#endif
    cpu->dcycles += 2;
}

