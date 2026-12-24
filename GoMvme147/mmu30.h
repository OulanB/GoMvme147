//
//  mmu30.h
//  Mvme147
//
//  68030 MMU: descriptors, translation, ATC, registers, PMMU instructions.
//  (extracted from mc68030.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 11/02/2021. & Claude
//

#ifndef MMU30_H
#define MMU30_H

#include "types.h"
#include "cpu30.h"

//
// MC68030 MMU data struct
//

typedef struct {
    union {
        WORD w;
        struct {
            unsigned n    : 3;
            unsigned      : 3;
            unsigned t    : 1;
            unsigned      : 2;
            unsigned m    : 1;
            unsigned i    : 1;
            unsigned wr   : 1;
            unsigned      : 1;
            unsigned s    : 1;
            unsigned l    : 1;
            unsigned b    : 1;
        };
    };
} P30SR;                                   // for 68030+

//
// s90 (SMP step 1): everything a CPU remembers about its translations, one instance per CPU
// (c30->Mmu): the 22-entry ATC (mmu30.c) and the page cache (mem30.h, mem30.c), which
// caches the result of this CPU's translations. Kept out of MC680x0, which is copied as a
// whole by the debug code. The entries are valid after the first flush (Cpu30_Reset).
//
#define PC30_ENTRIES    512         // page cache: direct-mapped (power of 2)
#define PC30_GRAN       4096        // granule max
#ifndef P30_ATC_SIZE
#define P30_ATC_SIZE    22
#endif

typedef struct {
    DWORD tag;                      // (logical address & ~mask) | fc
    DWORD gen;                      // validity generation
    DWORD mask;                     // granule size - 1
    BYTE  *host;                    // start of the physical granule in host memory
} PC30Entry;

typedef struct {
    bool  v;            // valid entry
    BYTE  fc;           // function code (3 bits)
    DWORD lpage;        // logical address & ~pageMask
    DWORD ppage;        // physical address & ~pageMask
    bool  b;            // bus error / invalid (B)
    bool  wp;           // write protect (WP)
    bool  m;            // modified page (M)
    bool  ci;           // cache inhibit (CI)
    DWORD stamp;        // for the pseudo-LRU
} P30AtcEntry;

typedef struct CPU30_MMU {
    PC30Entry   *code;                  // last rd entry used to read code (NULL: none)
    DWORD       gen;                    // current generation of the page cache, 0: never valid
    DWORD       atcClock;               // pseudo-LRU clock
    int         atcLast;                // last ATC entry used (tried first)
    P30AtcEntry atc[P30_ATC_SIZE];
    PC30Entry   rd[PC30_ENTRIES];       // reads (code and data)
    PC30Entry   wr[PC30_ENTRIES];       // writes (pages already written successfully)
} CPU30_MMU;

// mmu30.c
void Mem30_CacheFlush(CPU30 *c30);                                       // mem30.c: page cache (PAGE_CACHE30)
DWORD Mmu30_Translate(CPU30 *c30, BYTE fc, DWORD va, bool write);
DWORD Mmu30_FindTranslate(CPU30 *c30, BYTE fc, DWORD va, bool write);
DWORD Mmu30_Test(CPU30 *c30, BYTE fc, BYTE level, DWORD la, bool write);           // PTEST: returns MMUSR
void Mmu30_Load(CPU30 *c30, BYTE fc, DWORD la, bool write);                       // PLOAD
void Mmu30_AtcFlushAll(CPU30 *c30);                                         // PFLUSHA / PMOVE FD=0
void Mmu30_AtcFlush(CPU30 *c30, BYTE fc, BYTE mask, bool useEa, DWORD la);        // PFLUSH fc,#mask[,ea]
BYTE Mmu30_DecodeFc(CPU30 *c30, WORD pop);                                      // fc field of a PMMU extension word
void Mmu30_ReadReg(CPU30 *c30, const EA *ea, EAV *v);                             // PMOVE register -> EA
void Mmu30_WriteReg(CPU30 *c30, const EA *ea);                                    // PMOVE EA -> register

// debugger (no side effects)
#define MMU30_WALK_MAX 8
enum { MMU30_STEP_FC, MMU30_STEP_INDEX, MMU30_STEP_INDIRECT };    // what a descriptor was read for
enum { MMU30_END_NORMAL, MMU30_END_EARLY, MMU30_END_INDIRECT, MMU30_END_ROOT, MMU30_END_INVALID,
       MMU30_END_LIMIT, MMU30_END_SUPER, MMU30_END_BUSERR, MMU30_END_LEVEL };   // = P30_END_xxx
typedef struct {
    bool  enabled, tt, srp;     // TC.E, transparent translation hit, root pointer = SRP
    DWORD pa;
    bool  fault, berr, lim, inv, sviol, wp, ci, m;
    BYTE  end;                  // MMU30_END_xxx
    BYTE  n;                    // descriptors read
    struct { DWORD addr; BYTE size, step, lvl; DWORD idx, d0, d1; } d[MMU30_WALK_MAX];
} MMU30_WALKINFO;
typedef struct {
    bool  v, b, wp, m, ci;
    BYTE  fc;
    DWORD lpage, ppage, age;    // age: LRU clock ticks since the last use
} MMU30_ATCINFO;
void Mmu30_DebugWalk(CPU30 *c30, BYTE fc, DWORD la, bool write, MMU30_WALKINFO *out);
bool Mmu30_DebugAtc(CPU30 *c30, int i, MMU30_ATCINFO *out);

// mmu30_ops.c
void _QOP_pmmu0(CPU30 *c30, const OP *ope);         // general PMMU instructions (F000-F03F)
void Mmu30_DecodeOp0(WORD op, OPP0 *opm);

#endif /* MMU30_H */
