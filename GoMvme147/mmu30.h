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

// mmu30.c
void Mem30_CacheFlush(void);                                       // mem30.c: page cache (PAGE_CACHE30)
DWORD Mmu30_Translate(BYTE fc, DWORD va, bool write);
DWORD Mmu30_FindTranslate(BYTE fc, DWORD va, bool write);
DWORD Mmu30_Test(BYTE fc, BYTE level, DWORD la, bool write);           // PTEST: returns MMUSR
void Mmu30_Load(BYTE fc, DWORD la, bool write);                       // PLOAD
void Mmu30_AtcFlushAll(void);                                         // PFLUSHA / PMOVE FD=0
void Mmu30_AtcFlush(BYTE fc, BYTE mask, bool useEa, DWORD la);        // PFLUSH fc,#mask[,ea]
BYTE Mmu30_DecodeFc(WORD pop);                                      // fc field of a PMMU extension word
void Mmu30_ReadReg(const EA *ea, EAV *v);                             // PMOVE register -> EA
void Mmu30_WriteReg(const EA *ea);                                    // PMOVE EA -> register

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
void Mmu30_DebugWalk(BYTE fc, DWORD la, bool write, MMU30_WALKINFO *out);
bool Mmu30_DebugAtc(int i, MMU30_ATCINFO *out);

// mmu30_ops.c
void _QOP_pmmu0(const OP *ope);         // general PMMU instructions (F000-F03F)
void Mmu30_DecodeOp0(WORD op, OPP0 *opm);

#endif /* MMU30_H */
