//
//  cpu30_ops.c
//  Mvme147
//
//  68030 integer operations (_OP_), hand-written fast functions (_QOP_:
//  Bcc/BRA/BSR, MOVEQ), generated (_QG_) and fused (_QF_, cpu30_qf.inc).
//  (extracted from mc68k.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 12/01/2017. & Claude
//

#include <stdio.h>
#include <string.h>

#include <math.h>
#include <float.h>

#include <fenv.h>

#pragma STDC FENV_ACCESS ON

#include "system.h"
#include "mem30.h"
#include "ea30.h"
#include "cpu30_ops.h"
#include <stdint.h>

#define NEW_LOGICAL

// Groups served by the _QOP_ fast functions (each one validated with TRACE_HASH
// against the reference: same results and same cycles as the generic path)

/*
 done Bcc long displacement
 done Bra long displacement
 done Bsr long displacement
 implemented, not done: Divx.l
 implemented, not done: Mulx.l
 implemented, tested  Bfxxx with 300 test
 Bkpt vector
 implemented, not done: Callm
 implemented, not done: Rtm
 done Cas
 done Cas2
 done not seen: Chk long
 done not seen: Chk2
 done not seen: Cmp2
 done not seen: Extb
 done not seen: Link long offset
 checked: Move to,from ccr are word op
 checked: Andi eori or to ccr are byte op
 done not seen: Movem with a reg in list
 done not seen: Pack
 done not seen: Unpk
 checked: Rtd 68010+
 done not seen:Trapcc
 
 testing 68851 ...
 */


#define DEBUG_BUSE

// #define DEBUG_BF
// #define DEBUG_BFCL
// #define DEBUG_BFDO

// #define DEBUG_DIVU32
// #define DEBUG_DIVS32
// #define DEBUG_DIV64
// #define DEBUG_MULU
// #define DEBUG_MULSL
// #define DEBUG_MULSS

// #define DEBUG_010
// #define DEBUG_020
// #define DEBUG_SSW

#define cpu (&c30->Cpu)          // s93: c30, instance received by every function of the core

#define DEC4SP { cpu->R[15].l -= 4; }
#define DEC2SP { cpu->R[15].l -= 2; }
#define INC4SP { cpu->R[15].l += 4; }
#define INC2SP { cpu->R[15].l += 2; }
#define PUSHW(data) putData(c30, (BYTE *)(&data), cpu->R[15].l, 2)
#define PUSHL(data) putData(c30, (BYTE *)(&data), cpu->R[15].l, 4)
#define POPW(data) getData(c30, (BYTE *)(&data), cpu->R[15].l, 2)
#define POPL(data) getData(c30, (BYTE *)(&data), cpu->R[15].l, 4)

#define SB ((cpu->s.data.sb[0] < 0) ? 1 : 0)
#define SW ((cpu->s.data.sw[0] < 0) ? 1 : 0)
#define SL ((cpu->s.data.sl < 0) ? 1 : 0)

#define DB ((cpu->d.data.sb[0] < 0) ? 1 : 0)
#define DW ((cpu->d.data.sw[0] < 0) ? 1 : 0)
#define DL ((cpu->d.data.sl < 0) ? 1 : 0)

#define RB ((cpu->result.sb[0] < 0) ? 1 : 0)
#define RW ((cpu->result.sw[0] < 0) ? 1 : 0)
#define RL ((cpu->result.sl < 0) ? 1 : 0)

#define RZB ((cpu->result.b[0] == 0x00) ? 1 : 0)
#define RZW    ((cpu->result.w[0] == 0x0000) ? 1 : 0)
#define RZL ((cpu->result.l == 0x00000000) ? 1 : 0)

#define SZB ((cpu->s.data.b[0] == 0x00) ? 1 : 0)
#define SZW    ((cpu->s.data.w[0] == 0x0000) ? 1 : 0)
#define SZL ((cpu->s.data.l == 0x00000000) ? 1 : 0)

// format 0 : pre-instruction

// 68030 memory accesses: direct calls (inlined fast path, see mem30.h)
#define putData put30
#define getData get30
#define fetchOp fetch30

// doSSP30: see ea30.h

typedef DWORD (*_q_calc_ea) (const EA *ea);

typedef void (*_q_read_ea) (const EA *ea, EAV *v);

typedef DWORD (*_q_fetch_ea) (const EA *ea, EAV *v);

// MOVEQ
void _QOP_moveq(CPU30 *c30, const OP *op) {
    (void)op;
    BYTE reg = (cpu->lastOp >> 9) & 0x07;
    cpu->R[reg].sl = (SBYTE)(cpu->lastOp & 0xFF);
    cpu->SR.V = cpu->SR.C = 0;
    cpu->SR.Z = (cpu->R[reg].sl == 0) ? 1 : 0;
    cpu->SR.N = (cpu->R[reg].sl < 0) ? 1 : 0;
}

#define CALC_ADD_C(d, s, r) ((((s<0) && (d<0)) || (!(r<0) && (d<0)) || ((s<0) && !(r<0))) ? 1 : 0)
#define CALC_ADD_V(d, s, r) ((((s<0) && (d<0) && !(r<0)) || (!(s<0) && !(d<0) && (r<0))) ? 1 : 0)

#define CALC_SUB_C(d, s, r) (((s<0) && !(d<0)) || ((r<0) && !(d<0)) || ((s<0) && (r<0))) ? 1 : 0
#define CALC_SUB_V(d, s, r) ((!(s<0) && (d<0) && !(r<0)) || ((s<0) && !(d<0) && (r<0))) ? 1 : 0

#define ADD_MACRO(type, d, s) \
type res = (type)((DWORD)(d) + (DWORD)(s)); \
cpu->SR.X = cpu->SR.C = CALC_ADD_C(d, s, res); \
cpu->SR.V = CALC_ADD_V(d, s, res); \
cpu->SR.Z = (res == 0) ? 1 : 0; \
cpu->SR.N = (res < 0) ? 1 : 0;

#define SUB_MACRO(type, d, s) \
type res = (type)((DWORD)(d) - (DWORD)(s)); \
cpu->SR.X = cpu->SR.C = CALC_SUB_C(d, s, res); \
cpu->SR.V = CALC_SUB_V(d, s, res); \
cpu->SR.Z = (res == 0) ? 1 : 0; \
cpu->SR.N = (res < 0) ? 1 : 0;

#define CMP_MACRO(type, d, s) \
type res = (type)((DWORD)(d) - (DWORD)(s)); \
cpu->SR.C = CALC_SUB_C(d, s, res); \
cpu->SR.V = CALC_SUB_V(d, s, res); \
cpu->SR.Z = (res == 0) ? 1 : 0; \
cpu->SR.N = (res < 0) ? 1 : 0;

#define ADDX_MACRO(type, d, s) \
type res = (type)((DWORD)(d) + (DWORD)(s) + (cpu->SR.X ? 1u : 0u)); \
cpu->SR.X = cpu->SR.C = CALC_ADD_C(d, s, res); \
cpu->SR.V = CALC_ADD_V(d, s, res); \
if (res != 0) cpu->SR.Z = 0; \
cpu->SR.N = (res < 0) ? 1 : 0;

#define SUBX_MACRO(type, d, s) \
type res = (type)((DWORD)(d) - (DWORD)(s) - (cpu->SR.X ? 1u : 0u)); \
cpu->SR.X = cpu->SR.C = CALC_SUB_C(d, s, res); \
cpu->SR.V = CALC_SUB_V(d, s, res); \
if (res != 0) cpu->SR.Z = 0; \
cpu->SR.N = (res < 0) ? 1 : 0;

//EOR
#define EOR_MACRO(type, d, s) \
type res = d ^ s; \
cpu->SR.C = cpu->SR.V = 0; \
cpu->SR.Z = (res == 0) ? 1 : 0; \
cpu->SR.N = (res < 0) ? 1 : 0;


// OR
#define OR_MACRO(type, d, s) \
type res = d | s; \
cpu->SR.C = cpu->SR.V = 0; \
cpu->SR.Z = (res == 0) ? 1 : 0; \
cpu->SR.N = (res < 0) ? 1 : 0;

// AND
#define AND_MACRO(type, d, s) \
type res = d & s; \
cpu->SR.C = cpu->SR.V = 0; \
cpu->SR.Z = (res == 0) ? 1 : 0; \
cpu->SR.N = (res < 0) ? 1 : 0;

// NOT
#define NOT_MACRO(type, d) \
type res = ~d; \
cpu->SR.C = cpu->SR.V = 0; \
cpu->SR.Z = (res == 0) ? 1 : 0; \
cpu->SR.N = (res < 0) ? 1 : 0;


typedef struct BF {
    union {
        BYTE   b[8];
        WORD   w[4];
        DWORD  l[2];
        SDWORD sl[2];
        QWORD  bf;
    };
} BF;

static const DWORD __bf[] = {         // bit 0 for bf is msb
    0xFFFFFFFF,
    0x80000000, 0xC0000000, 0xE0000000, 0xF0000000, 0xF8000000, 0xFC000000, 0xFE000000, 0xFF000000,
    0xFF800000, 0xFFC00000, 0xFFE00000, 0xFFF00000, 0xFFF80000, 0xFFFC0000, 0xFFFE0000, 0xFFFF0000,
    0xFFFF8000, 0xFFFFC000, 0xFFFFE000, 0xFFFFF000, 0xFFFFF800, 0xFFFFFC00, 0xFFFFFE00, 0xFFFFFF00,
    0xFFFFFF80, 0xFFFFFFC0, 0xFFFFFFE0, 0xFFFFFFF0, 0xFFFFFFF8, 0xFFFFFFFC, 0xFFFFFFFE, 0xFFFFFFFF
};
static BYTE const __nf[] = { 0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01};

/* Used by shift & rotate instructions */
static const BYTE _shift_8_table[65] = {
    0x00, 0x80, 0xc0, 0xe0, 0xf0, 0xf8, 0xfc, 0xfe, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff
};
static const WORD _shift_16_table[65] = {
    0x0000, 0x8000, 0xc000, 0xe000, 0xf000, 0xf800, 0xfc00, 0xfe00, 0xff00,
    0xff80, 0xffc0, 0xffe0, 0xfff0, 0xfff8, 0xfffc, 0xfffe, 0xffff, 0xffff,
    0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff,
    0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff,
    0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff,
    0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff,
    0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff,
    0xffff, 0xffff
};
static const DWORD _shift_32_table[65] = {
    0x00000000, 0x80000000, 0xc0000000, 0xe0000000, 0xf0000000, 0xf8000000,
    0xfc000000, 0xfe000000, 0xff000000, 0xff800000, 0xffc00000, 0xffe00000,
    0xfff00000, 0xfff80000, 0xfffc0000, 0xfffe0000, 0xffff0000, 0xffff8000,
    0xffffc000, 0xffffe000, 0xfffff000, 0xfffff800, 0xfffffc00, 0xfffffe00,
    0xffffff00, 0xffffff80, 0xffffffc0, 0xffffffe0, 0xfffffff0, 0xfffffff8,
    0xfffffffc, 0xfffffffe, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
    0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff
};

// R15 = A7; R16 = USP; R17 = ISP; R18 = MSP/SSP
// used for debug mode to synchronize regs
//
void Cpu30_UpdateSSP(CPU30 *c30) {
    if (cpu->SR.S) {
        if (cpu->SR.M) {                   // MSP active
            cpu->R[18].l = cpu->R[15].l;      // update MSP
        } else {                            // ISP active
            cpu->R[17].l = cpu->R[15].l;      // update ISP
        }
    } else {                                // USP active
        cpu->R[16].l = cpu->R[15].l;          // update USP
    }
}

// TRAPCC
void _OP_trapcc0(CPU30 *c30, const OP *ope) {      // T
    cpu->vector = 7;
}
void _OP_trapcc1(CPU30 *c30, const OP *ope) {      // F
    // nothing ;)
}
void _OP_trapcc2(CPU30 *c30, const OP *ope) {      // HI
    if (!cpu->SR.C && !cpu->SR.Z)
        cpu->vector = 7;
}
void _OP_trapcc3(CPU30 *c30, const OP *ope) {      // LS
    if (cpu->SR.C || cpu->SR.Z)
        cpu->vector = 7;
}
void _OP_trapcc4(CPU30 *c30, const OP *ope) {      // CC
    if (!cpu->SR.C)
        cpu->vector = 7;
}
void _OP_trapcc5(CPU30 *c30, const OP *ope) {      // CS
    if (cpu->SR.C)
        cpu->vector = 7;
}
void _OP_trapcc6(CPU30 *c30, const OP *ope) {      // NE
    if (!cpu->SR.Z)
        cpu->vector = 7;
}
void _OP_trapcc7(CPU30 *c30, const OP *ope) {      // EQ
    if (cpu->SR.Z)
        cpu->vector = 7;
}
void _OP_trapcc8(CPU30 *c30, const OP *ope) {      // VC
    if (!cpu->SR.V)
        cpu->vector = 7;
}
void _OP_trapcc9(CPU30 *c30, const OP *ope) {      // VS
    if (cpu->SR.V)
        cpu->vector = 7;
}
void _OP_trapccA(CPU30 *c30, const OP *ope) {      // PL
    if (!cpu->SR.N)
        cpu->vector = 7;
}
void _OP_trapccB(CPU30 *c30, const OP *ope) {      // MI
    if (cpu->SR.N)
        cpu->vector = 7;
}
void _OP_trapccC(CPU30 *c30, const OP *ope) {      // GE
    if ((cpu->SR.N && cpu->SR.V) || (!cpu->SR.N && !cpu->SR.V))
        cpu->vector = 7;
}
void _OP_trapccD(CPU30 *c30, const OP *ope) {      // LT
    if ((cpu->SR.N && !cpu->SR.V) || (!cpu->SR.N && cpu->SR.V))
        cpu->vector = 7;
}
void _OP_trapccE(CPU30 *c30, const OP *ope) {      // GT
    if ((cpu->SR.N && cpu->SR.V && !cpu->SR.Z) || (!cpu->SR.N && !cpu->SR.V && !cpu->SR.Z))
        cpu->vector = 7;
}
void _OP_trapccF(CPU30 *c30, const OP *ope) {      // LE
    if ((cpu->SR.N && !cpu->SR.V) || (!cpu->SR.N && cpu->SR.V) || cpu->SR.Z)
        cpu->vector = 7;
}

// PACK
void _OP_pack(CPU30 *c30, const OP *ope) {
    fetchOp(c30, (BYTE *)(&cpu->result.w[1])); if (cpu->bus != BUS_OK) return;
    cpu->result.w[1] += cpu->s.data.w[0];
    cpu->result.b[0] = (cpu->result.w[1] & 0x0F) | ((cpu->result.w[1] >> 4) & 0xF0);
    fprintf(stderr, "PACK\n");
}
// UNPK
void _OP_unpk(CPU30 *c30, const OP *ope) {
    fetchOp(c30, (BYTE *)(&cpu->result.w[0])); if (cpu->bus != BUS_OK) return;
    cpu->result.w[0] += (cpu->s.data.b[0] & 0x0F) | ((cpu->s.data.b[0] & 0xF0) << 4);
    fprintf(stderr, "UNPK\n");
}
// CMP2 & CHK2 <ea>,Rn: lower bound (read before the operation into d.data) and upper bound (ea + size).
// Rn = Dn: comparison on the operation size; Rn = An: bounds sign-extended, 32-bit comparison.
// Z: Rn equal to a bound; C: Rn outside [lower, upper], computed modulo 2^n ((Rn - lower) > (upper - lower) unsigned),
// which holds for signed as well as unsigned bounds. N and V undefined (unchanged).
// CHK2 (bit 11 of the extension word): CHK exception (vector 6) if C.
void _OP_cmp2(CPU30 *c30, const OP *ope) {
    WORD ext = cpu->s.data.w[0];
    BYTE reg = (ext >> 12) & 15;
    BYTE size = ope->ead.isize;
    DWORD lo, hi, val, mask;
    MEM up;
    up.l = 0;
    getData(c30, up.b, cpu->d.addr.l + size, size);             // upper bound
    if (cpu->bus != BUS_OK) return;
    switch (size) {
        case 1:
            lo = cpu->d.data.b[0]; hi = up.b[0];
            if (reg & 8) { lo = (DWORD)(SDWORD)(SBYTE)lo; hi = (DWORD)(SDWORD)(SBYTE)hi; }
            break;
        case 2:
            lo = cpu->d.data.w[0]; hi = up.w[0];
            if (reg & 8) { lo = (DWORD)(SDWORD)(SWORD)lo; hi = (DWORD)(SDWORD)(SWORD)hi; }
            break;
        default:
            lo = cpu->d.data.l; hi = up.l;
            break;
    }
    if (reg & 8) {                                          // An : 32 bits
        mask = 0xFFFFFFFF;
    } else {
        mask = (size == 1) ? 0xFF : (size == 2) ? 0xFFFF : 0xFFFFFFFF;
    }
    val = cpu->R[reg].l & mask;
    lo &= mask;
    hi &= mask;
    cpu->SR.Z = (val == lo) || (val == hi);
    cpu->SR.C = ((val - lo) & mask) > ((hi - lo) & mask);
    if ((ext & 0x0800) && cpu->SR.C)                        // CHK2
        cpu->vector = 6;
}
// CALLM        68020 only
// RTM          68020 only
#ifdef CPU30_MT
// s98: CAS with one host thread per CPU. The operand read before by the generic path is read again
// here, compared with Dc and replaced by Du in one atomic operation of the host. Result: true if it
// was equal (and is written); the operand is in cpu->d.data, for the flags and for Dc.
// Guests use operands aligned on 2 bytes only: compare and swap of the 8 aligned bytes around them.
// Across 8 bytes, or not in RAM: the other CPUs are stopped meanwhile.
static bool cas_mt(CPU30 *c30, DWORD la, int n, BYTE dc, BYTE du) {
    BYTE *h = Mem30_RmwPtr(c30, la, (BYTE)n);
    BYTE want[4], old[4];
    if (h) {
        const unsigned k = (unsigned)((uintptr_t)h & 7);
        uint64_t *q = (uint64_t *)(h - k), o = __atomic_load_n(q, __ATOMIC_ACQUIRE);
        bool done = false;
        for (int b = 0; b < n; b++) want[b] = cpu->R[dc].b[n - 1 - b];      // order of the guest
        for (;;) {
            uint64_t v = o;
            memcpy(old, (BYTE *)&o + k, (size_t)n);
            if (memcmp(old, want, (size_t)n)) break;
            for (int b = 0; b < n; b++) ((BYTE *)&v)[k + (unsigned)b] = cpu->R[du].b[n - 1 - b];
            if (__atomic_compare_exchange_n(q, &o, v, false, __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE)) { done = true; break; }
        }
        for (int b = 0; b < n; b++) cpu->d.data.b[n - 1 - b] = old[b];
        return done;
    }
    const int me = Smp_Index(c30);
    Smp_ExclusiveBegin(me);
    getData(c30, cpu->d.data.b, la, (BYTE)n);
    bool equal = cpu->bus == BUS_OK && memcmp(cpu->d.data.b, cpu->R[dc].b, (size_t)n) == 0;
    if (equal) putData(c30, cpu->R[du].b, la, (BYTE)n);
    Smp_ExclusiveEnd(me);
    return equal;
}
#endif
// CAS          68020++
void _OP_cas(CPU30 *c30, const OP *ope) {
    BYTE dc = cpu->s.data.b[0] & 7;
    BYTE du = (BYTE)((cpu->s.data.w[0] >> 6) & 7);
#ifdef CPU30_MT
    const bool done = cas_mt(c30, cpu->d.addr.l, ope->ead.isize == 1 ? 1 : ope->ead.isize == 2 ? 2 : 4, dc, du);
    if (cpu->bus != BUS_OK) return;
#endif
    switch (ope->ead.isize) {
        case 1:
            cpu->s.data.b[0] = cpu->R[dc].b[0];
            cpu->result.b[0] = cpu->d.data.b[0] - cpu->s.data.b[0];
            cpu->SR.C = ((SB && !DB) || (RB && !DB) || (SB && RB)) ? 1 : 0;
            cpu->SR.V = ((!SB && DB && !RB) || (SB && !DB && RB)) ? 1 : 0;
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            if (cpu->SR.Z) {
                cpu->result.b[0] = cpu->R[du].b[0];
            } else {
                cpu->R[dc].b[0] = cpu->d.data.b[0];
                cpu->wead = false;
                if (ope->ead.imode == EA_IAI) {     // correct (An)+
                    cpu->R[ope->ead.reg].l += (ope->ead.reg == 15) ? 2 : 1;
                }
            }
            break;
        case 2:
            cpu->s.data.w[0] = cpu->R[dc].w[0];
            cpu->result.w[0] = cpu->d.data.w[0] - cpu->s.data.w[0];
            cpu->SR.C = ((SW && !DW) || (RW && !DW) || (SW && RW)) ? 1 : 0;
            cpu->SR.V = ((!SW && DW && !RW) || (SW && !DW && RW)) ? 1 : 0;
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            if (cpu->SR.Z) {
                cpu->result.w[0] = cpu->R[du].w[0];
            } else {
                cpu->R[dc].w[0] = cpu->d.data.w[0];
                cpu->wead = false;
                if (ope->ead.imode == EA_IAI) {     // correct (An)+
                    cpu->R[ope->ead.reg].l += 2;
                }
            }
            break;
        default:
            cpu->s.data.l = cpu->R[dc].l;
            cpu->result.l = cpu->d.data.l - cpu->s.data.l;
            cpu->SR.C = ((SL && !DL) || (RL && !DL) || (SL && RL)) ? 1 : 0;
            cpu->SR.V = ((!SL && DL && !RL) || (SL && !DL && RL)) ? 1 : 0;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            if (cpu->SR.Z) {
                cpu->result.l = cpu->R[du].l;
            } else {
                cpu->R[dc].l = cpu->d.data.l;
                cpu->wead = false;
                if (ope->ead.imode == EA_IAI) {     // correct (An)+
                    cpu->R[ope->ead.reg].l += 4;
                }
            }
            break;
    }
#ifdef CPU30_MT
    if (done) {                                 // already written (equal)
        cpu->wead = false;
        if (ope->ead.imode == EA_IAI)           // correct (An)+
            cpu->R[ope->ead.reg].l += (ope->ead.isize == 1) ? ((ope->ead.reg == 15) ? 2 : 1) : (ope->ead.isize == 2) ? 2 : 4;
    }
#endif
//    fprintf(stderr, "CAS\n");
}
// CAS 2
// s95: written (it did nothing before). Extension words: Rn1 (15-12), Du1 (8-6), Dc1 (2-0) in the
// first one, the same for operand 2 in the second one. Both operands equal to Dc1 / Dc2: Du1 and
// Du2 are written; otherwise the operands are loaded in Dc1 and Dc2 (operand 1 wins if they are
// the same register). Condition codes: those of the comparison that decided.
#ifdef CPU30_MT
static void do_cas2(CPU30 *c30, const OP *ope);
void _OP_cas2(CPU30 *c30, const OP *ope) {      // s98: the other CPUs are stopped between two instructions
    const int me = Smp_Index(c30);
    Smp_ExclusiveBegin(me);
    do_cas2(c30, ope);
    Smp_ExclusiveEnd(me);
}
static void do_cas2(CPU30 *c30, const OP *ope) {
#else
void _OP_cas2(CPU30 *c30, const OP *ope) {
#endif
    const BYTE  size = ope->ead.isize;                      // 2 or 4
    const WORD  e1 = cpu->s.data.w[1], e2 = cpu->s.data.w[0];
    const DWORD a1 = cpu->R[e1 >> 12].l, a2 = cpu->R[e2 >> 12].l;
    MEM m1, m2;
    m1.l = m2.l = 0;
    cpu->dcycles += 20;
    getData(c30, m1.b, a1, size);
    if (cpu->bus != BUS_OK) return;
    getData(c30, m2.b, a2, size);
    if (cpu->bus != BUS_OK) return;
    for (int i = 0; i < 2; i++) {
        cpu->s.data.l = cpu->R[(i ? e2 : e1) & 7].l;        // Dc
        cpu->d.data.l = i ? m2.l : m1.l;
        if (size == 4) {
            cpu->result.l = cpu->d.data.l - cpu->s.data.l;
            cpu->SR.C = ((SL && !DL) || (RL && !DL) || (SL && RL)) ? 1 : 0;
            cpu->SR.V = ((!SL && DL && !RL) || (SL && !DL && RL)) ? 1 : 0;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
        } else {
            cpu->result.w[0] = cpu->d.data.w[0] - cpu->s.data.w[0];
            cpu->SR.C = ((SW && !DW) || (RW && !DW) || (SW && RW)) ? 1 : 0;
            cpu->SR.V = ((!SW && DW && !RW) || (SW && !DW && RW)) ? 1 : 0;
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
        }
        if (!cpu->SR.Z) break;
    }
    if (cpu->SR.Z) {
        MEM u1, u2;
        u1.l = cpu->R[(e1 >> 6) & 7].l;
        u2.l = cpu->R[(e2 >> 6) & 7].l;
        putData(c30, u1.b, a1, size);
        if (cpu->bus != BUS_OK) return;
        putData(c30, u2.b, a2, size);
        if (cpu->bus != BUS_OK) {
            // fault on operand 2: the instruction will be started again, operand 1 must be as before
            const BUS_STATE bus = cpu->bus;
            const DWORD     lastMEM = cpu->lastMEM;
            const BYTE      lastRW = cpu->lastRW;
            const WORD      ssw = cpu->ssw;
            putData(c30, m1.b, a1, size);
            cpu->bus = bus; cpu->lastMEM = lastMEM; cpu->lastRW = lastRW; cpu->ssw = ssw;
        }
    } else if (size == 4) {
        cpu->R[e2 & 7].l = m2.l;
        cpu->R[e1 & 7].l = m1.l;
    } else {
        cpu->R[e2 & 7].w[0] = m2.w[0];
        cpu->R[e1 & 7].w[0] = m1.w[0];
    }
}

// BFTST Dn {offset:width}
void _OP_bftstD(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    BF field;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    DWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].l & 0x1F;
    field.l[0] = field.l[1] = cpu->d.data.l;      // for re circulate in reg
    field.bf <<= offset;                            // at msb with recirculate
    field.l[1] &= __bf[width];                      // mask in high dword
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (field.l[1] == 0) ? 1 : 0;
    cpu->SR.N = (field.b[7] & 0x80) ? 1 : 0;
}
// BFTST Ea {offset:width}
void _OP_bftst(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    MEM addr;
    BF mask; mask.bf = 0;
    BF data; data.bf = 0;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    SDWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].sl;
    addr.l = cpu->d.addr.l + (DWORD)(offset >> 3);     // should keep the sign
    offset &= 0x00000007;                           // offset in the byte
    mask.l[1] = __bf[width];
    mask.bf >>= offset;                             // mask in place
    width = (offset + width + 7) >> 3;              // bytes to read
    getData(c30, &data.b[8-width], addr.l, width);
    if (cpu->bus != BUS_OK) return;
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = ((data.bf & mask.bf) == 0) ? 1 : 0;
    cpu->SR.N = ((data.b[7] & __nf[offset]) != 0) ? 1 : 0;
}
// BFCLR Dn {offset:width}
void _OP_bfclrD(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BFCL
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    BF field;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    DWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].l & 0x1F;
    field.l[0] = field.l[1] = cpu->d.data.l;   // for re circulate in reg
    field.bf <<= offset;            // at msb with recirculate
    field.l[1] &= __bf[width];      // mask in high dword
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (field.l[1] == 0) ? 1 : 0;
    cpu->SR.N = ((field.b[7] & 0x80) != 0) ? 1 : 0;
    // tst done
    field.l[0] = field.l[1] = __bf[width];          // for recirculate
    field.bf >>= offset;                            // in place
    cpu->R[ope->ead.reg].l &= ~field.l[0];          // do the clear
}
// BFCLR Ea {offset:width}
void _OP_bfclr(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BFCL
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    MEM addr;
    BF mask; mask.bf = 0;
    BF data; data.bf = 0;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    SDWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].sl;
    addr.l = cpu->d.addr.l + (DWORD)(offset >> 3);     // should keep the sign
    offset &= 0x00000007;                           // offset in byte
    mask.l[1] = __bf[width];
    mask.bf >>= offset;                             // mask in place
    width = (offset + width + 7) >> 3;              // bytes to read
    getData(c30, &data.b[8-width], addr.l, width);
    if (cpu->bus != BUS_OK) return;
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = ((data.bf & mask.bf) == 0) ? 1 : 0;
    cpu->SR.N = ((data.b[7] & __nf[offset]) != 0) ? 1 : 0;
// tst done
    data.bf &= ~mask.bf;                            // do the clear
    putData(c30, &data.b[8-width], addr.l, width);
}
// BFSET Dn {offset:width}
void _OP_bfsetD(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BFCL
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    BF field;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    DWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].l & 0x1F;
    field.l[0] = field.l[1] = cpu->d.data.l;   // for re circulate in reg
    field.bf <<= offset;            // at msb with recirculate
    field.l[1] &= __bf[width];      // mask in high dword
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (field.l[1] == 0) ? 1 : 0;
    cpu->SR.N = ((field.b[7] & 0x80) != 0) ? 1 : 0;
    // tst done
    field.l[0] = field.l[1] = __bf[width];          // for recirculate
    field.bf >>= offset;                            // in place
    cpu->R[ope->ead.reg].l |= field.l[0];           // do the set
}
// BFSET Ea {offset:width}
void _OP_bfset(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BFCL
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    MEM addr;
    BF mask; mask.bf = 0;
    BF data; data.bf = 0;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    SDWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].sl;
    addr.l = cpu->d.addr.l + (DWORD)(offset >> 3);     // should keep the sign
    offset &= 0x00000007;                           // offset in byte
    mask.l[1] = __bf[width];
    mask.bf >>= offset;                             // mask in place
    width = (offset + width + 7) >> 3;              // bytes to read
    getData(c30, &data.b[8-width], addr.l, width);
    if (cpu->bus != BUS_OK) return;
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = ((data.bf & mask.bf) == 0) ? 1 : 0;
    cpu->SR.N = ((data.b[7] & __nf[offset]) != 0) ? 1 : 0;
    // tst done
    data.bf |= mask.bf;                            // do the set
    putData(c30, &data.b[8-width], addr.l, width);
}
// BFCHG Dn {offset:width}
void _OP_bfchgD(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    BF field;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    DWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].l & 0x1F;
    field.l[0] = field.l[1] = cpu->d.data.l;      // for re circulate in reg
    field.bf <<= offset;                            // at msb with recirculate
    field.l[1] &= __bf[width];                      // mask in high dword
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (field.l[1] == 0) ? 1 : 0;
    cpu->SR.N = ((field.b[7] & 0x80) != 0) ? 1 : 0;
    // tst done
    field.l[0] = field.l[1] = __bf[width];          // for recirculate
    field.bf >>= offset;                            // in place
    cpu->R[ope->ead.reg].l ^= field.l[0];           // do the chg
}
// BFCHG Ea {offset:width}
void _OP_bfchg(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    MEM addr;
    BF mask; mask.bf = 0;;
    BF data; data.bf = 0;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    SDWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].sl;
    addr.l = cpu->d.addr.l + (DWORD)(offset >> 3);     // should keep the sign
    offset &= 0x00000007;                           // offset in byte
    mask.l[1] = __bf[width];
    mask.bf >>= offset;                             // mask in place
    width = (offset + width + 7) >> 3;              // bytes to read
    getData(c30, &data.b[8-width], addr.l, width);
    if (cpu->bus != BUS_OK) return;
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = ((data.bf & mask.bf) == 0) ? 1 : 0;
    cpu->SR.N = ((data.b[7] & __nf[offset]) != 0) ? 1 : 0;
    // tst done
    data.bf ^= mask.bf;                            // do the chg
    putData(c30, &data.b[8-width], addr.l, width);
}
// BFINS Dn,Dm {offset:width}
void _OP_bfinsD(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    BF ins; ins.bf = 0;
    BF mask;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    DWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].l & 0x1F;
    ins.l[1] = (cpu->R[(cpu->s.data.w[0] >> 12) & 7].l << (32 - width)) & __bf[width];               // at msb
    ins.l[0] = ins.l[1];                                                // for recirculate
    // do test with inserted value
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (ins.l[1] == 0) ? 1 : 0;
    cpu->SR.N = ((ins.b[7] & 0x80) != 0) ? 1 : 0;
    ins.bf >>= offset;                              // put value in place
    mask.l[0] = mask.l[1] = __bf[width];            // for recirculate
    mask.bf >>= offset;                             // mask in place
    cpu->R[ope->ead.reg].l &= ~mask.l[0];           // do the clear
    cpu->R[ope->ead.reg].l |= ins.l[0];             // do the ins
}
// BFINS Dn,Ea {offset:width}
void _OP_bfins(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    MEM addr;
    BF ins; ins.bf = 0;;
    BF mask; mask.bf = 0;
    BF data; data.bf = 0;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    SDWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].sl;
    addr.l = cpu->d.addr.l + (DWORD)(offset >> 3);     // should keep the sign
    offset &= 0x00000007;                           // offset in byte
    ins.l[1] = (cpu->R[(cpu->s.data.w[0] >> 12) & 7].l << (32 - width)) & __bf[width];
    // do test with inserted value
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (ins.l[1] == 0) ? 1 : 0;
    cpu->SR.N = ((ins.b[7] & 0x80) != 0) ? 1 : 0;
    ins.bf >>= offset;                              // put value in place
    mask.l[1] = __bf[width];
    mask.bf >>= offset;                             // put mask in place
    width = (offset + width + 7) >> 3;              // bytes to read
    getData(c30, &data.b[8-width], addr.l, width);
    if (cpu->bus != BUS_OK) return;
    data.bf &= ~mask.bf;                            // do the clr mask
    data.bf |= ins.bf;                              // do the ins
    putData(c30, &data.b[8-width], addr.l, width);
}
// BFEXTU Dn {offset:width},Dn
void _OP_bfextuD(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    BF field;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    DWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].l & 0x1F;
    field.l[0] = field.l[1] = __bf[width];      // for recirculate
    field.bf >>= offset;                        // mask in place
    field.l[0] &= cpu->d.data.l;              // extract field
    field.l[1] &= cpu->d.data.l;              // extract field
    field.bf <<= offset;                        // back at msb bit
    // do test with extracted value
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (field.l[1] == 0) ? 1 : 0;
    cpu->SR.N = (field.b[7] & 0x80) ? 1 : 0;
    cpu->R[(cpu->s.data.w[0] >> 12) & 7].l = field.l[1] >> (32 - width);         // put in place zero extended
}
// BFEXTU Ea {offset:width},Dn
void _OP_bfextu(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    MEM addr;
    BF mask; mask.bf = 0;
    BF data; data.bf = 0;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    SDWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].sl;
    addr.l = cpu->d.addr.l + (DWORD)(offset >> 3);     // should keep the sign
    offset &= 0x00000007;                           // offset in byte
    mask.l[1] = __bf[width];
    BYTE len = (offset + width + 7) >> 3;
    getData(c30, &data.b[8-len], addr.l, len);
    if (cpu->bus != BUS_OK) return;
    data.bf <<= offset;                             // field at msb bit
    data.bf &= mask.bf;                             // mask it
    // do test with extracted value
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (data.l[1] == 0) ? 1 : 0;
    cpu->SR.N = (data.b[7] & 0x80) ? 1 : 0;
    cpu->R[(cpu->s.data.w[0] >> 12) & 7].l = data.l[1] >> (32 - width);         // put in place zero extended
}
// BFEXTS Dn {offset:width},Dn
void _OP_bfextsD(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    BF field;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    DWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].l & 0x1F;
    field.l[0] =field.l[1] = __bf[width];       // for recirculate
    field.bf >>= offset;                        // mask in place
    field.l[0] &= cpu->d.data.l;              // extract field
    field.l[1] &= cpu->d.data.l;              // extract field
    field.bf <<= offset;                        // back at msb bit
    // do test with extracted value
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (field.l[1] == 0) ? 1 : 0;
    cpu->SR.N = (field.b[7] & 0x80) ? 1 : 0;
    cpu->R[(cpu->s.data.w[0] >> 12) & 7].sl = field.sl[1] >> (32 - width);         // put in place sign extended
}
// BFEXTS Ea {offset:width},Dn
void _OP_bfexts(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    MEM addr;
    BF mask; mask.bf = 0;
    BF data; data.bf = 0;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    SDWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].sl;
    addr.l = cpu->d.addr.l + (DWORD)(offset >> 3);     // should keep the sign
    offset &= 0x00000007;                           // offset in byte
    mask.l[1] = __bf[width];
    BYTE len = (offset + width + 7) >> 3;
    getData(c30, &data.b[8-len], addr.l, len);
    if (cpu->bus != BUS_OK) return;
    data.bf <<= offset;                             // field at msb bit
    data.bf &= mask.bf;                             // mask it
    // do test with extracted value
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (data.l[1] == 0) ? 1 : 0;
    cpu->SR.N = (data.b[7] & 0x80) ? 1 : 0;
    cpu->R[(cpu->s.data.w[0] >> 12) & 7].sl = data.sl[1] >> (32 - width);         // put in place sign extended
}
// BFFFO Dn {offset:width},Dn
void _OP_bfffoD(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    BF field;
    DWORD width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    DWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].l & 0x1F;
    DWORD found = offset;
    field.l[0] = field.l[1] = __bf[width];      // for recirculate
    field.bf >>= offset;                        // mask in place
    field.l[0] &= cpu->d.data.l;              // extract field
    field.l[1] &= cpu->d.data.l;              // extract field
    field.bf <<= offset;                        // back at msb bit
    // do test with extracted value
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (field.l[1] == 0) ? 1 : 0;
    cpu->SR.N = (field.b[7] & 0x80) ? 1 : 0;
    if (field.l[1] != 0) { // search
        while ((field.b[7] & 0x80) == 0) {
            found++;
            field.bf <<= 1;
        }
    } else {
        found += width;
    }
    cpu->R[(cpu->s.data.w[0] >> 12) & 7].l = found;
}
// BFFFO Ea {offset:width},Dn
void _OP_bfffo(CPU30 *c30, const OP *ope) {
#ifdef DEBUG_BF
    c30->Cpu.desassOne = 1;
#endif
#ifdef DEBUG_BFDO
    if (cpu->s.data.w[0] & 0x0800)
        c30->Cpu.desassOne = 1;
#endif
    MEM addr;
    BF mask; mask.bf = 0;
    BF data; data.bf = 0;
    BYTE width = cpu->s.data.w[0] & 0x1F;
    if (cpu->s.data.w[0] & 0x0020) width = cpu->R[width & 7].l & 0x1F;
    if (width == 0) width = 32;
    SDWORD offset = (cpu->s.data.w[0] >> 6) & 0x1F;
    if (cpu->s.data.w[0] & 0x0800) offset = cpu->R[offset & 7].sl;
    SDWORD found = offset;
    addr.l = cpu->d.addr.l + (DWORD)(offset >> 3);     // should keep the sign
    offset &= 0x00000007;                           // offset in byte
    mask.l[1] = __bf[width];
    width = (offset + width + 7) >> 3;              // bytes to read
    getData(c30, &data.b[8-width], addr.l, width);
    if (cpu->bus != BUS_OK) return;
    data.bf <<= offset;             // field at msb bit
    data.bf &= mask.bf;             // mask it
    // do test with extracted value
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->SR.Z = (data.l[1] == 0) ? 1 : 0;
    cpu->SR.N = (data.b[7] & 0x80) ? 1 : 0;
    if (data.l[1] != 0) { // search
        while ((data.b[7] & 0x80) == 0) {
            found++;
            data.bf <<= 1;
        }
    } else {
        found += width;
    }
    cpu->R[(cpu->s.data.w[0] >> 12) & 7].l = found;
}

// MOVEC Rc,Rn
void _OP_moveccn(CPU30 *c30, const OP *ope) {
    DWORD data = 0;
    BYTE reg = (cpu->s.data.w[0] & 0xF000) >> 12;
    WORD cr = cpu->s.data.w[0] & 0x0FFF;
    switch (cr) {
        case 0x000:         // SFC
            data = (DWORD)(cpu->SFC);
            break;
        case 0x001:         // DFC
            data = (DWORD)(cpu->DFC);
            break;
        case 0x002:         // CACR
            data = cpu->CACR & cpu->CACRmaskR;
            break;
        case 0x800:         // USP
            data = cpu->R[16].l;        // we are in SSP or ISP/MSP
            break;
        case 0x801:         // VBR
            data = cpu->VBR;
            break;
        case 0x802:         // CAAR
            data = (DWORD)(cpu->CAAR);
            break;
        case 0x803:         // MSP
            if (cpu->SR.M) {    // MSP is active
                data = (DWORD)(cpu->R[15].l);
            } else {            // ISP is active
                data = (DWORD)(cpu->R[18].l);
            }
            break;
        case 0x804:         // ISP
            if (cpu->SR.M) {    // MSP is active
                data = (DWORD)(cpu->R[17].l);
            } else {            // ISP is active
                data = (DWORD)(cpu->R[15].l);
            }
            break;
        default:            // ILLEGAL
            fprintf(stderr, "%08X: MOVEC Rc, Rn ILLEGAL %03X\n", System.saveCpu.PC, cr);
            cpu->vector = 4;
            return;
    }
    cpu->R[reg].l = data;
}
// MOVEC Rn,Rc
void _OP_movecnc(CPU30 *c30, const OP *ope) {
    DWORD data;
    BYTE reg = (cpu->s.data.w[0] & 0xF000) >> 12;
    WORD cr = cpu->s.data.w[0] & 0x0FFF;
    data = cpu->R[reg].l;
    switch (cr) {
        case 0x000:         // SFC
            cpu->SFC = (BYTE)(data & 0x07);
            break;
        case 0x001:         // DFC
            cpu->DFC = (BYTE)(data & 0x07);
            break;
        case 0x002:         // CACR
            cpu->CACR = data & cpu->CACRmaskW;
            break;
        case 0x800:         // USP
            cpu->R[16].l = data;        // we are in SSP or ISP/MSP
            break;
        case 0x801:         // VBR
            cpu->VBR = data;
            break;
        case 0x802:         // CAAR
            cpu->CAAR = data;
            break;
        case 0x803:         // MSP
            if (cpu->SR.M) {        // MSP active
                cpu->R[15].l = data;
            } else {                // ISP active
                cpu->R[18].l = data;
            }
            break;
        case 0x804:         // ISP
            if (cpu->SR.M) {        // MSP active
                cpu->R[17].l = data;
            } else {                // ISP active
                cpu->R[15].l = data;
            }
            break;
        default:            // ILLEGAL
            fprintf(stderr, "%08X: MOVEC Rn, Rc ILLEGAL %03X\n", System.saveCpu.PC, cr);
            cpu->vector = 4;
    }
}

// MOVEP Dx,(d,Ay)
void _OP_movep_1(CPU30 *c30, const OP *ope) {
    if (ope->eas.isize == 4) {
        putData(c30, & cpu->s.data.b[3], cpu->d.addr.l, 1);
        if (cpu->bus != BUS_OK) return;
        cpu->d.addr.l += 2;
        putData(c30, & cpu->s.data.b[2], cpu->d.addr.l, 1);
        if (cpu->bus != BUS_OK) return;
        cpu->d.addr.l += 2;
    }
    putData(c30, & cpu->s.data.b[1], cpu->d.addr.l, 1);
    if (cpu->bus != BUS_OK) return;
    cpu->d.addr.l += 2;
    putData(c30, & cpu->s.data.b[0], cpu->d.addr.l, 1);
}
// MOVEP (d,Ay),Dx
void _OP_movep_2(CPU30 *c30, const OP *ope) {
    if (ope->eas.isize == 4) {
        getData(c30, & cpu->result.b[3], cpu->s.addr.l, 1);
        if (cpu->bus != BUS_OK) return;
        cpu->s.addr.l += 2;
        getData(c30, & cpu->result.b[2], cpu->s.addr.l, 1);
        if (cpu->bus != BUS_OK) return;
        cpu->s.addr.l += 2;
    }
    getData(c30, & cpu->result.b[1], cpu->s.addr.l, 1);
    if (cpu->bus != BUS_OK) return;
    cpu->s.addr.l += 2;
    getData(c30, & cpu->result.b[0], cpu->s.addr.l, 1);
}
// BTST
void _OP_btst(CPU30 *c30, const OP *ope) {
    if (ope->ead.imode == EA_D) {                // BTST ,Dn
        cpu->s.data.l = 1 << (cpu->s.data.b[0] & 0x1F);
    } else {
        cpu->s.data.l = 1 << (cpu->s.data.b[0] & 0x07);
    }
    cpu->SR.Z = (cpu->d.data.l & cpu->s.data.l) ? 0 : 1;
}
// BCHG
void _OP_bchg(CPU30 *c30, const OP *ope) {
    if (ope->ead.imode == EA_D) {                // BCHG ,Dn
        if ((cpu->s.data.b[0] & 0x1F) > 15) {
            cpu->dcycles += 2;
        }
        cpu->s.data.l = 1 << (cpu->s.data.b[0] & 0x1F);
    } else {
        cpu->s.data.l = 1 << (cpu->s.data.b[0] & 0x07);
    }
    cpu->SR.Z = (cpu->d.data.l & cpu->s.data.l) ? 0 : 1;
    cpu->result.l = cpu->d.data.l ^ cpu->s.data.l;
}
// BCLR
void _OP_bclr(CPU30 *c30, const OP *ope) {
    if (ope->ead.imode == EA_D) {
        if ((cpu->s.data.b[0] & 0x1F) > 15) {
            cpu->dcycles += 2;
        }
        cpu->s.data.l = 1 << (cpu->s.data.b[0] & 0x1F);
    } else {
        cpu->s.data.l = 1 << (cpu->s.data.b[0] & 0x07);
    }
    cpu->SR.Z = (cpu->d.data.l & cpu->s.data.l) ? 0 : 1;
    cpu->result.l = cpu->d.data.l & (~cpu->s.data.l);
}
// BSET
void _OP_bset(CPU30 *c30, const OP *ope) {
    if (ope->ead.imode == EA_D) {                 // BSET ,Dn
        if ((cpu->s.data.b[0] & 0x1F) > 15) {
            cpu->dcycles += 2;
        }
        cpu->s.data.l = 1 << (cpu->s.data.b[0] & 0x1F);
    } else {
        cpu->s.data.l = 1 << (cpu->s.data.b[0] & 0x07);
    }
    cpu->SR.Z = (cpu->d.data.l & cpu->s.data.l) ? 0 : 1;
    cpu->result.l = cpu->d.data.l | cpu->s.data.l;
}
// OR
void _OP_or(CPU30 *c30, const OP *ope)  {
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    switch(ope->eas.isize) {
        case 1:
            cpu->result.b[0] = cpu->s.data.b[0] | cpu->d.data.b[0];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.w[0] = cpu->s.data.w[0] | cpu->d.data.w[0];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = cpu->s.data.l | cpu->d.data.l;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}
// AND
void _OP_and(CPU30 *c30, const OP *ope)  {
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    switch(ope->eas.isize) {
        case 1:
            cpu->result.b[0] = cpu->s.data.b[0] & cpu->d.data.b[0];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.w[0] = cpu->s.data.w[0] & cpu->d.data.w[0];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = cpu->s.data.l & cpu->d.data.l;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}
// EOR
void _OP_eor(CPU30 *c30, const OP *ope) {
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    switch(ope->eas.isize) {
        case 1:
            cpu->result.b[0] = cpu->s.data.b[0] ^ cpu->d.data.b[0];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.w[0] = cpu->s.data.w[0] ^ cpu->d.data.w[0];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = cpu->s.data.l ^ cpu->d.data.l;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}
// ADD
void _OP_add(CPU30 *c30, const OP *ope) {
    switch (ope->eas.isize) {
        case 1:
            cpu->result.b[0] = cpu->s.data.b[0] + cpu->d.data.b[0];
            cpu->SR.C = ((SB && DB) || (!RB && DB) || (SB && !RB)) ? 1 : 0;
            cpu->SR.V = ((SB && DB && !RB) || (!SB && !DB && RB)) ? 1 : 0;
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.w[0] = cpu->s.data.w[0] + cpu->d.data.w[0];
            cpu->SR.C = ((SW && DW) || (!RW && DW) || (SW && !RW)) ? 1 : 0;
            cpu->SR.V = ((SW && DW && !RW) || (!SW && !DW && RW)) ? 1 : 0;
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = cpu->s.data.l + cpu->d.data.l;
            cpu->SR.C = ((SL && DL) || (!RL && DL) || (SL && !RL)) ? 1 : 0;
            cpu->SR.V = ((SL && DL && !RL) || (!SL && !DL && RL)) ? 1 : 0;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
    cpu->SR.X = cpu->SR.C;
}
// ADDA Ea, An                  sign extend done at read ...
void _OP_adda(CPU30 *c30, const OP *ope) {
    cpu->result.l = cpu->s.data.l + cpu->d.data.l;
}
// ADDX
void _OP_addx(CPU30 *c30, const OP *ope) {
    switch (ope->eas.isize) {
        case 1:
            cpu->result.b[0] = cpu->s.data.b[0] + cpu->d.data.b[0] + (cpu->SR.X ? 1 : 0);
            cpu->SR.C = ((SB && DB) || (!RB && DB) || (SB && !RB)) ? 1 : 0;
            cpu->SR.V = ((SB && DB && !RB) || (!SB && !DB && RB)) ? 1 : 0;
            if (cpu->result.b[0] != 0x00)
                cpu->SR.Z = 0;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.w[0] = cpu->s.data.w[0] + cpu->d.data.w[0] + (cpu->SR.X ? 1 : 0);
            cpu->SR.C = ((SW && DW) || (!RW && DW) || (SW && !RW)) ? 1 : 0;
            cpu->SR.V = ((SW && DW && !RW) || (!SW && !DW && RW)) ? 1 : 0;
            if (cpu->result.w[0] != 0x0000)
                cpu->SR.Z = 0;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = cpu->s.data.l + cpu->d.data.l + (cpu->SR.X ? 1 : 0);
            cpu->SR.C = ((SL && DL) || (!RL && DL) || (SL && !RL)) ? 1 : 0;
            cpu->SR.V = ((SL && DL && !RL) || (!SL && !DL && RL)) ? 1 : 0;
            if (cpu->result.l != 0x00000000)
                cpu->SR.Z = 0;
            cpu->SR.N = RL;
            break;
    }
    cpu->SR.X = cpu->SR.C;
}
// SUB
void _OP_sub(CPU30 *c30, const OP *ope) {
    switch (ope->eas.isize) {
        case 1:
            cpu->result.b[0] = cpu->d.data.b[0] - cpu->s.data.b[0];
            cpu->SR.C = ((SB && !DB) || (RB && !DB) || (SB && RB)) ? 1 : 0;
            cpu->SR.V = ((!SB && DB && !RB) || (SB && !DB && RB)) ? 1 : 0;
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.w[0] = cpu->d.data.w[0] - cpu->s.data.w[0];
            cpu->SR.C = ((SW && !DW) || (RW && !DW) || (SW && RW)) ? 1 : 0;
            cpu->SR.V = ((!SW && DW && !RW) || (SW && !DW && RW)) ? 1 : 0;
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = cpu->d.data.l - cpu->s.data.l;
            cpu->SR.C = ((SL && !DL) || (RL && !DL) || (SL && RL)) ? 1 : 0;
            cpu->SR.V = ((!SL && DL && !RL) || (SL && !DL && RL)) ? 1 : 0;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
    cpu->SR.X = cpu->SR.C;
}
// SUBA                             // sign extend done at read
void _OP_suba(CPU30 *c30, const OP *ope) {
    cpu->result.l = cpu->d.data.l - cpu->s.data.l;
}
// SUBX
void _OP_subx(CPU30 *c30, const OP *ope) {
    switch (ope->eas.isize) {
        case 1:
            cpu->result.b[0] = cpu->d.data.b[0] - cpu->s.data.b[0] - (cpu->SR.X ? 1 : 0);
            cpu->SR.C = ((SB && !DB) || (RB && !DB) || (SB && RB)) ? 1 : 0;
            cpu->SR.V = ((!SB && DB && !RB) || (SB && !DB && RB)) ? 1 : 0;
            if (cpu->result.b[0] != 0x00)
                cpu->SR.Z = 0;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.w[0] = cpu->d.data.w[0] - cpu->s.data.w[0] - (cpu->SR.X ? 1 : 0);
            cpu->SR.C = ((SW && !DW) || (RW && !DW) || (SW && RW)) ? 1 : 0;
            cpu->SR.V = ((!SW && DW && !RW) || (SW && !DW && RW)) ? 1 : 0;
            if (cpu->result.w[0] != 0x0000)
                cpu->SR.Z = 0;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = cpu->d.data.l - cpu->s.data.l - (cpu->SR.X ? 1 : 0);
            cpu->SR.C = ((SL && !DL) || (RL && !DL) || (SL && RL)) ? 1 : 0;
            cpu->SR.V = ((!SL && DL && !RL) || (SL && !DL && RL)) ? 1 : 0;
            if (cpu->result.l != 0x00000000)
                cpu->SR.Z = 0;
            cpu->SR.N = RL;
            break;
    }
    cpu->SR.X = cpu->SR.C;
}
// ABCD
void _OP_abcd(CPU30 *c30, const OP *ope) {
//    cpu->desassOne = 1;
    uint16_t a,b,r,t;
//    uint8_t xx = cpu->SR.X;
    a = (cpu->s.data.w[0] & 0x000f) + (cpu->d.data.w[0] & 0x000f) + cpu->SR.X;
    b = (cpu->s.data.w[0] & 0x00f0) + (cpu->d.data.w[0] & 0x00f0);
    t = r = a + b;
    if (a > 9) {
        r += 6;
    }
    cpu->SR.C = ((r & 0x03F0) > 0x0090) ? 1 : 0;
    if (cpu->SR.C) {
        r += 0x0060;
    }
    cpu->SR.X = cpu->SR.C;
    cpu->SR.V = (((t & 0x0080) == 0x0000) && ((r & 0x0080) == 0x0080)) ? 1 : 0;
    cpu->result.b[0] = (uint8_t) (r & 0xFF);
    if (cpu->result.b[0] != 0x00) {
        cpu->SR.Z = 0;
    }
    cpu->SR.N = (cpu->result.sb[0] < 0) ? 1 : 0;
//    fprintf(stderr, "%02X + %02X + %d = %02X\n", cpu->s.data.b[0], cpu->d.data.b[0], xx, cpu->result.b[0]);
}
// SBCD
void _OP_sbcd(CPU30 *c30, const OP *ope) {
//    cpu->desassOne = 1;
    uint16_t a,b,r,t,d;
//    uint8_t xx = cpu->SR.X;
    a = (cpu->d.data.w[0] & 0x000f) - (cpu->s.data.w[0] & 0x000f) - (cpu->SR.X ? 1 : 0);
    b = (cpu->d.data.w[0] & 0x00f0) - (cpu->s.data.w[0] & 0x00f0);
    t = r = a + b;
    d = 0;
    if (a & 0x00F0) {
        r -= 6;
        d = 6;
    }
    if ((((cpu->d.data.w[0] & 0x00FF) - (cpu->s.data.w[0] & 0x00FF) - cpu->SR.X) & 0x0100) > 0x00FF) {
        r -= 0x60;
    }
    cpu->SR.C = ((((cpu->d.data.w[0] & 0x00FF) - (cpu->s.data.w[0] & 0x00FF) - d - cpu->SR.X) & 0x0300) > 0x00FF) ? 1 : 0;
    cpu->SR.X = cpu->SR.C;
    cpu->SR.V = (((t & 0x0080) == 0x0080) && ((r & 0x0080) == 0x0000)) ? 1 : 0;
    cpu->result.b[0] = (uint8_t) (r & 0xFF);
    if (cpu->result.b[0] != 0x00) {
        cpu->SR.Z = 0;
    }
    cpu->SR.N = (cpu->result.sb[0] < 0) ? 1 : 0;
//    fprintf(stderr, "%02X - %02X - %d = %02X\n", cpu->s.data.b[0], cpu->d.data.b[0], xx, cpu->result.b[0]);
}

// CMP Ea,Dn ; CMPM (An)+,(An)+
void _OP_cmp(CPU30 *c30, const OP *ope) {
    switch (ope->eas.isize) {
        case 1:
            cpu->result.sb[0] = cpu->d.data.sb[0] - cpu->s.data.sb[0];
            cpu->SR.C = ((SB && !DB) || (RB && !DB) || (SB && RB)) ? 1 : 0;
            cpu->SR.V = ((!SB && DB && !RB) || (SB && !DB && RB)) ? 1 : 0;
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.sw[0] = cpu->d.data.sw[0] - cpu->s.data.sw[0];
            cpu->SR.C = ((SW && !DW) || (RW && !DW) || (SW && RW)) ? 1 : 0;
            cpu->SR.V = ((!SW && DW && !RW) || (SW && !DW && RW)) ? 1 : 0;
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = cpu->d.data.l - cpu->s.data.l;          // unsigned: no UB on overflow
            cpu->SR.C = ((SL && !DL) || (RL && !DL) || (SL && RL)) ? 1 : 0;
            cpu->SR.V = ((!SL && DL && !RL) || (SL && !DL && RL)) ? 1 : 0;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}
// CMPA Ea,An                   sign extend done at read
void _OP_cmpa(CPU30 *c30, const OP *ope) {
    cpu->result.l = cpu->d.data.l - cpu->s.data.l;
    cpu->SR.C = ((SL && !DL) || (RL && !DL) || (SL && RL)) ? 1 : 0;
    cpu->SR.V = ((!SL && DL && !RL) || (SL && !DL && RL)) ? 1 : 0;
    cpu->SR.Z = RZL;
    cpu->SR.N = RL;
}
// MOVE.B Ea,Ea
void _OP_moveb(CPU30 *c30, const OP *ope) {
    cpu->result.b[0] = cpu->s.data.b[0];
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    cpu->SR.Z = RZB;
    cpu->SR.N = RB;
}
// MOVE.W Ea,Ea
void _OP_movew(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[0];
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    cpu->SR.Z = RZW;
    cpu->SR.N = RW;
}
// MOVE.L Ea,Ea
void _OP_movel(CPU30 *c30, const OP *ope) {
    cpu->result.l = cpu->s.data.l;
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    cpu->SR.Z = RZL;
    cpu->SR.N = RL;
}
// MOVEA.W Ea,An
void _OP_moveaw(CPU30 *c30, const OP *ope) {
    cpu->result.sl = (SDWORD)(cpu->s.data.sw[0]);                       // with sign extension
}
// MOVEA.L Ea,An
void _OP_moveal(CPU30 *c30, const OP *ope) {
    cpu->result.l = cpu->s.data.l;
}
// LEA EA,An
void _OP_lea(CPU30 *c30, const OP *ope) {
    cpu->result.l = cpu->s.addr.l;
}
// CHK(.W) Ea,Dn
void _OP_chkw(CPU30 *c30, const OP *ope) {
    if (cpu->d.data.sw[0] < 0) {                          // Dn < 0
        cpu->SR.N = 1;
        cpu->vector = 6;
    } else if (cpu->d.data.sw[0] > cpu->s.data.sw[0]) { // Dn > Ea
        cpu->SR.N = 0;
        cpu->vector = 6;                                        // chk exception
    }
}
// CHK(.L) Ea,Dn 68020+
void _OP_chkl(CPU30 *c30, const OP *ope) {
    fprintf(stderr, "CHK.L seen\n");
    if (cpu->d.data.sl < 0) {                          // Dn < 0
        cpu->SR.N = 1;
        cpu->vector = 6;
    } else if (cpu->d.data.sl > cpu->s.data.sl) { // Dn > Ea
        cpu->SR.N = 0;
        cpu->vector = 6;                                        // chk exception
    }
}
// NEGX Ea
void _OP_negx(CPU30 *c30, const OP *ope) {
    switch (ope->eas.isize) {
        case 1:
            cpu->result.sb[0] = 0 - cpu->s.data.sb[0] - (cpu->SR.X ? 1 : 0);
            cpu->SR.C = (SB || RB) ? 1 : 0;
            cpu->SR.V = (SB && RB) ? 1 : 0;
            if (cpu->result.sb[0] != 0x00)
                cpu->SR.Z = 0;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.sw[0] = 0 - cpu->s.data.sw[0] - (cpu->SR.X ? 1 : 0);
            cpu->SR.C = (SW || RW) ? 1 : 0;
            cpu->SR.V = (SW && RW) ? 1 : 0;
            if (cpu->result.sw[0] != 0x0000)
                cpu->SR.Z = 0;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = 0u - cpu->s.data.l - (cpu->SR.X ? 1u : 0u);
            cpu->SR.C = (SL || RL) ? 1 : 0;
            cpu->SR.V = (SL && RL) ? 1 : 0;
            if (cpu->result.sl != 0x00000000)
                cpu->SR.Z = 0;
            cpu->SR.N = RL;
            break;
    }
    cpu->SR.X = cpu->SR.C;
}
// NEG Ea
void _OP_neg(CPU30 *c30, const OP *ope) {
    switch (ope->eas.isize) {
        case 1:
            cpu->result.sb[0] = 0 - cpu->s.data.sb[0];
            cpu->SR.C = (SB || RB) ? 1 : 0;
            cpu->SR.V = (SB && RB) ? 1 : 0;
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.sw[0] = 0 - cpu->s.data.sw[0];
            cpu->SR.C = (SW || RW) ? 1 : 0;
            cpu->SR.V = (SW && RW) ? 1 : 0;
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = 0u - cpu->s.data.l;
            cpu->SR.C = (SL || RL) ? 1 : 0;
            cpu->SR.V = (SL && RL) ? 1 : 0;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
    cpu->SR.X = cpu->SR.C;
}
// CLR Ea
void _OP_clr(CPU30 *c30, const OP *ope) {
    cpu->result.l = 0x00000000;
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    cpu->SR.Z = 1;
    cpu->SR.N = 0;
}
// NOT Ea
void _OP_not(CPU30 *c30, const OP *ope) {
    switch (ope->eas.isize) {
        case 1:
            cpu->result.b[0] = ~cpu->s.data.b[0];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->result.w[0] = ~cpu->s.data.w[0];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->result.l = ~cpu->s.data.l;
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
    cpu->SR.C = 0;
    cpu->SR.V = 0;
}
// ORI to SR
void _OP_orisr(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[0] | cpu->d.data.w[0];
}
// ANDI to SR
void _OP_andisr(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[0] & cpu->d.data.w[0];
}
// EORI to SR
void _OP_eorisr(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[0] ^ cpu->d.data.w[0];
}
// ORI to CR
void _OP_oricr(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[0] | cpu->d.data.w[0];
}
// ANDI to CR
void _OP_andicr(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[0] & cpu->d.data.w[0];
}
// EORI to CR
void _OP_eoricr(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[0] ^ cpu->d.data.w[0];
}
// MOVE from to SR
void _OP_movesr(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[0];
}
// MOVE from to CCR
void _OP_moveccr(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[0];
}

// NBCD Ea
void _OP_nbcd(CPU30 *c30, const OP *ope) {
    BYTE xx = cpu->SR.X;
    cpu->desassOne = 1;
    SBYTE a,b;
    a = 0 - (SBYTE)(cpu->s.data.b[0] & 0xf) - cpu->SR.X;
    if (a < 0) {
        a += 10;
        cpu->SR.C = 1;
    } else {
        cpu->SR.C = 0;
    }
    b = 0 - (SBYTE)((cpu->s.data.b[0] >> 4) & 0x0F) - cpu->SR.C;
    if (b < 0) {
        b += 10;
        cpu->SR.C = 1;
    } else {
        cpu->SR.C = 0;
    }
    cpu->result.b[0] = ((b & 0x0F) << 4) | (a & 0x0F);
    if (cpu->result.b[0] != 0x00) {
        cpu->SR.Z = 0;
    }
    cpu->SR.X = cpu->SR.C;
    fprintf(stderr, "0 - %02X + %d = %02X\n", cpu->s.data.b[0], xx, cpu->result.b[0]);
}
// SWAP
void _OP_swap(CPU30 *c30, const OP *ope) {
    cpu->result.w[0] = cpu->s.data.w[1];
    cpu->result.w[1] = cpu->s.data.w[0];
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    cpu->SR.Z = RZL;
    cpu->SR.N = RL;
}

// PEA Ea
void _OP_pea(CPU30 *c30, const OP *ope) {
    cpu->result.l = cpu->s.addr.l;
}

// EXT
void _OP_ext(CPU30 *c30, const OP *ope) {
    if (ope->eas.isize == 2) {
        cpu->result.sw[0] = (SWORD)(cpu->s.data.sb[0]);                        // with sign extension
        cpu->SR.N = RW;
        cpu->SR.Z = RZW;
    } else {
        cpu->result.sl = (SDWORD)(cpu->s.data.sw[0]);                           // with sign extension
        cpu->SR.N = RL;
        cpu->SR.Z = RZL;
    }
    cpu->SR.C = 0;
    cpu->SR.V = 0;
}
// EXTB
void _OP_extb(CPU30 *c30, const OP *ope) {
    // fprintf(stderr, "EXTB seen\n");
    cpu->result.sl = (SDWORD)(cpu->s.data.sb[0]);                  // with sign extension
    cpu->SR.N = RL;
    cpu->SR.Z = RZL;
    cpu->SR.C = 0;
    cpu->SR.V = 0;
}

// MOVEM L,Ea           68000 & 68010 store initial value for reg
void _OP_movemlea(CPU30 *c30, const OP *ope) {
    int count = 0;
    MEM *reg;
    unsigned int list = cpu->s.data.w[0];
    int addr = cpu->d.addr.l;
    int size = ope->ead.isize;
    bool rev = (ope->ead.imode == EA_IAD);
    
    if (rev) {                    // reverse mode
        reg = &cpu->R[15];                         // SP
        cpu->R[ope->ead.reg].l = addr;  // 68020+ write the predecremented value if in list
    } else {
        reg = &cpu->R[0];                          // normal mode
    }
    if (list == 0) {
//        cpu->desassOne = 2;
//        fprintf(stderr, "MOVEM WITH EMPTY LIST\n");
    }
    // bit b of the list -> R[b] (normal) or R[15-b] (reversed), in increasing bit order
    while (list != 0x0000) {
        const int b = __builtin_ctz(list);
        reg = rev ? &cpu->R[15 - b] : &cpu->R[b];
        putData(c30, (BYTE *) reg, addr, size);    // same for W and L (big endian)
        count++;
        if (cpu->bus != BUS_OK) return;
        if (rev)
            addr -= size;
        else
            addr += size;
        list &= list - 1;                     // next bit handled
    }
    if (rev) {                            // -(An), store addr back to reg
        cpu->R[ope->ead.reg].l = addr + size;
    }
    cpu->dcycles += 2 * count;
}
// MOVEM Ea,L
void _OP_movemeal(CPU30 *c30, const OP *ope) {
    MEM data;
    int count = 0;
    unsigned int list = cpu->s.data.w[0];
    int addr = cpu->d.addr.l;
    int size = ope->ead.isize;
    MEM *reg = & cpu->R[0];                        // D0

    if (list == 0) {
//        cpu->desassOne = 2;
//        fprintf(stderr, "MOVEM WITH EMPTY LIST\n");
    }

    // bit b of the list -> R[b], in increasing bit order
    while (list != 0x0000) {
        reg = &cpu->R[__builtin_ctz(list)];
        getData(c30, (BYTE *) &data.l, addr, size);    // same for W and L (endianness)
        if (cpu->bus != BUS_OK) return;
        if (size == 2) {
            reg->sl = data.sw[0];           // with sign extend
        } else {
            reg->l = data.l;
        }
        addr += size;
        list &= list - 1;                     // next bit handled
    }
    if (ope->ead.imode == EA_IAI) {                            // (An)+, store addr back to reg
        cpu->R[ope->ead.reg].l = addr;
    }
    cpu->dcycles += 2 * count;
}
// TST Ea
void _OP_tst(CPU30 *c30, const OP *ope) {
    cpu->result.l = cpu->s.data.l;        // just for the tests ...
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    switch(ope->eas.isize) {
        case 1:
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}
// TAS Ea
void _OP_tas(CPU30 *c30, const OP *ope) {
#ifdef CPU30_MT
    BYTE *h;                                    // s98: atomic on the host (wead false: Dn or read only)
    if (cpu->wead && ope->eas.imode != EA_D && (h = Mem30_RmwPtr(c30, cpu->s.addr.l, 1)) != NULL) {
        cpu->s.data.b[0] = __atomic_fetch_or(h, 0x80, __ATOMIC_SEQ_CST);
        cpu->wead = false;
        if (ope->eas.imode == EA_IAI) cpu->R[ope->eas.reg].l += (ope->eas.reg == 15) ? 2 : 1;
    }
#endif
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    cpu->SR.Z = (cpu->s.data.b[0] == 0x00) ? 1 : 0;
    cpu->SR.N = (cpu->s.data.sb[0] < 0) ? 1 : 0;
    cpu->result.b[0] = 0x80 | cpu->s.data.b[0];
}
// JMP Ea
void _OP_jmp(CPU30 *c30, const OP *ope) {
    cpu->PC = cpu->s.addr.l;
}
// JSR Ea
void _OP_jsr(CPU30 *c30, const OP *ope) {
    DEC4SP;
    PUSHL(cpu->PC);
    cpu->dcycles += 8;
    if (cpu->bus != BUS_OK) return;
    cpu->PC = cpu->s.addr.l;
}
// TRAP #
void _OP_trap(CPU30 *c30, const OP *ope) {
    cpu->vector = 32 + cpu->s.data.b[0];
}
// LINK An,#
void _OP_link(CPU30 *c30, const OP *ope) {
    DEC4SP;
    PUSHL(cpu->s.data.l);
    if (cpu->bus != BUS_OK) return;
    cpu->R[ope->eas.reg].l = cpu->R[15].l;
    cpu->R[15].l += (DWORD)(cpu->d.data.sl);                 // with sign
}
// UNLK An
void _OP_unlk(CPU30 *c30, const OP *ope) {
    cpu->R[15].l = cpu->s.data.l;
    POPL(cpu->result.l);
    cpu->dcycles += 8;
    if (cpu->bus != BUS_OK) return;
    INC4SP;
}
// RESET
void _OP_reset(CPU30 *c30, const OP *ope) {
//    LineReset(); // only assert rest external line to reset peripherals
    cpu->dcycles += 128;
}
// NOP
void _OP_nop(CPU30 *c30, const OP *ope) {
}
// RTD #
void _OP_rtd(CPU30 *c30, const OP *ope) {
    POPL(cpu->PC);
    if (cpu->bus != BUS_OK)
        return;
    INC4SP;
    cpu->R[15].l += cpu->s.data.sw[0];
}

// RTS
void _OP_rts(CPU30 *c30, const OP *ope) {
    POPL(cpu->PC);
    if (cpu->bus == BUS_OK) {
        INC4SP;
    }
}
// TRAPV
void _OP_trapv(CPU30 *c30, const OP *ope) {
    if (cpu->SR.V)
        cpu->vector = 7;
}
// RTR
void _OP_rtr(CPU30 *c30, const OP *ope) {
    WORD data;
    POPW(data);
    if (cpu->bus != BUS_OK)
        return;
    cpu->SR.r[0] = (BYTE)(data & 0x001F);
    INC2SP;
    POPL(cpu->PC);
    if (cpu->bus != BUS_OK)
        return;
    INC4SP;
}
// DBCC
void _OP_dbcc0(CPU30 *c30, const OP *ope) {
    cpu->dcycles += 4;
}
void _OP_dbcc1(CPU30 *c30, const OP *ope) {
    if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
}
void _OP_dbcc2(CPU30 *c30, const OP *ope) {
    if (cpu->SR.C || cpu->SR.Z) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbcc3(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.C && !cpu->SR.Z) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbcc4(CPU30 *c30, const OP *ope) {
    if (cpu->SR.C) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbcc5(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.C) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbcc6(CPU30 *c30, const OP *ope) {
    if (cpu->SR.Z) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbcc7(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.Z) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbcc8(CPU30 *c30, const OP *ope) {
    if (cpu->SR.V) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbcc9(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.V) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbccA(CPU30 *c30, const OP *ope) {
    if (cpu->SR.N) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbccB(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.N) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbccC(CPU30 *c30, const OP *ope) {
    if (!((cpu->SR.N && cpu->SR.V) || (!cpu->SR.N && !cpu->SR.V))) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbccD(CPU30 *c30, const OP *ope) {
    if (!((cpu->SR.N && !cpu->SR.V) || (!cpu->SR.N && cpu->SR.V))) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbccE(CPU30 *c30, const OP *ope) {
    if (!((cpu->SR.N && cpu->SR.V && !cpu->SR.Z) || (!cpu->SR.N && !cpu->SR.V && !cpu->SR.Z))) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
void _OP_dbccF(CPU30 *c30, const OP *ope) {
    if (!((cpu->SR.N && !cpu->SR.V) || (!cpu->SR.N && cpu->SR.V) || cpu->SR.Z)) {
        if (--cpu->R[ope->eas.reg].w[0] != 0xFFFF) { cpu->PC = cpu->d.addr.l; cpu->dcycles += 2;} else cpu->dcycles += 6;
    } else cpu->dcycles += 4;
}
// SCC Ea
void _OP_scc0(CPU30 *c30, const OP *ope) {
    cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
}
void _OP_scc1(CPU30 *c30, const OP *ope) {
    cpu->result.b[0] = 0x00;
}
void _OP_scc2(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.C && !cpu->SR.Z) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_scc3(CPU30 *c30, const OP *ope) {
    if (cpu->SR.C || cpu->SR.Z) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_scc4(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.C) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_scc5(CPU30 *c30, const OP *ope) {
    if (cpu->SR.C) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_scc6(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.Z) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_scc7(CPU30 *c30, const OP *ope) {
    if (cpu->SR.Z) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_scc8(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.V) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_scc9(CPU30 *c30, const OP *ope) {
    if (cpu->SR.V) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_sccA(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.N) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_sccB(CPU30 *c30, const OP *ope) {
    if (cpu->SR.N) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_sccC(CPU30 *c30, const OP *ope) {
    if ((cpu->SR.N && cpu->SR.V) || (!cpu->SR.N && !cpu->SR.V)) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_sccD(CPU30 *c30, const OP *ope) {
    if ((cpu->SR.N && !cpu->SR.V) || (!cpu->SR.N && cpu->SR.V)) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_sccE(CPU30 *c30, const OP *ope) {
    if ((cpu->SR.N && cpu->SR.V && !cpu->SR.Z) || (!cpu->SR.N && !cpu->SR.V && !cpu->SR.Z)) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
void _OP_sccF(CPU30 *c30, const OP *ope) {
    if ((cpu->SR.N && !cpu->SR.V) || (!cpu->SR.N && cpu->SR.V) || cpu->SR.Z) {
        cpu->result.b[0] = 0xFF; // if (ope->eas.imode == EA_D) cpu->dcycles += 2;
    } else cpu->result.b[0] = 0x00;
}
// BCC
void _OP_bcc0(CPU30 *c30, const OP *ope) {
    cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
}
void _OP_bcc1(CPU30 *c30, const OP *ope) {
    if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bcc2(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.C && !cpu->SR.Z) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bcc3(CPU30 *c30, const OP *ope) {
    if (cpu->SR.C || cpu->SR.Z) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bcc4(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.C) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bcc5(CPU30 *c30, const OP *ope) {
    if (cpu->SR.C) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bcc6(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.Z) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bcc7(CPU30 *c30, const OP *ope) {
    if (cpu->SR.Z) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bcc8(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.V) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bcc9(CPU30 *c30, const OP *ope) {
    if (cpu->SR.V) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bccA(CPU30 *c30, const OP *ope) {
    if (!cpu->SR.N) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bccB(CPU30 *c30, const OP *ope) {
    if (cpu->SR.N) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bccC(CPU30 *c30, const OP *ope) {
    if ((cpu->SR.N && cpu->SR.V) || (!cpu->SR.N && !cpu->SR.V)) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bccD(CPU30 *c30, const OP *ope) {
    if ((cpu->SR.N && !cpu->SR.V) || (!cpu->SR.N && cpu->SR.V)) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bccE(CPU30 *c30, const OP *ope) {
    if ((cpu->SR.N && cpu->SR.V && !cpu->SR.Z) || (!cpu->SR.N && !cpu->SR.V && !cpu->SR.Z)) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
static void _OP_bccF(CPU30 *c30, const OP *ope) {
    if ((cpu->SR.N && !cpu->SR.V) || (!cpu->SR.N && cpu->SR.V) || cpu->SR.Z) {
        cpu->PC = cpu->s.addr.l; cpu->dcycles += 6;
    } else if (cpu->s.data.b[1] != 0x00) cpu->dcycles += 8; else cpu->dcycles += 4;
}
// BRA
static void _OP_bra(CPU30 *c30, const OP *ope) {
    cpu->PC = cpu->s.addr.l;
}
// BSR
static void _OP_bsr(CPU30 *c30, const OP *ope) {
    DEC4SP;
    PUSHL(cpu->PC);
    if (cpu->bus != BUS_OK)
        return;
    cpu->PC = cpu->s.addr.l;
}
//
// Fast group 6: the displacement EA is computed inline, exactly like doEa30
// (EA_BCC: word or long word read even if the branch is not taken, same cycles),
// then the classic operation is called (same cycles, same result).
// cpu->s.data initially holds the sign-extended 8-bit displacement (eas.imm).
//
static inline void q_ea_bcc(CPU30 *c30) {
    EAV *v = &cpu->s;
    v->addr.l = cpu->PC;
    if (v->data.b[0] == 0x00) {                             // word displacement
        fetchOp(c30, (BYTE *) &v->data.w[0]);
        v->data.sl = (SWORD)(v->data.w[0]);
        if (cpu->bus != BUS_OK) return;
    } else if (v->data.b[0] == 0xFF) {                      // long displacement
        fetchOp(c30, (BYTE *) &v->data.w[1]);
        if (cpu->bus != BUS_OK) return;
        fetchOp(c30, (BYTE *) &v->data.w[0]);
        if (cpu->bus != BUS_OK) return;
    }
    v->addr.l += v->data.l;                                 // with sign extension
}
#define QOP_BCC(qname, opname) \
    void qname(CPU30 *c30, const OP *ope) { q_ea_bcc(c30); if (cpu->bus != BUS_OK) return; opname(c30, ope); }
QOP_BCC(_QOP_bra,  _OP_bra)
QOP_BCC(_QOP_bsr,  _OP_bsr)
QOP_BCC(_QOP_bcc2, _OP_bcc2)
QOP_BCC(_QOP_bcc3, _OP_bcc3)
QOP_BCC(_QOP_bcc4, _OP_bcc4)
QOP_BCC(_QOP_bcc5, _OP_bcc5)
QOP_BCC(_QOP_bcc6, _OP_bcc6)
QOP_BCC(_QOP_bcc7, _OP_bcc7)
QOP_BCC(_QOP_bcc8, _OP_bcc8)
QOP_BCC(_QOP_bcc9, _OP_bcc9)
QOP_BCC(_QOP_bccA, _OP_bccA)
QOP_BCC(_QOP_bccB, _OP_bccB)
QOP_BCC(_QOP_bccC, _OP_bccC)
QOP_BCC(_QOP_bccD, _OP_bccD)
QOP_BCC(_QOP_bccE, _OP_bccE)
QOP_BCC(_QOP_bccF, _OP_bccF)
#undef QOP_BCC

// MOVEQ #,Dn

// DIVSUL
void _OP_divsul(CPU30 *c30, const OP *ope) {
    BYTE dr = cpu->s.data.w[0] & 0x0007;
    BYTE dq = (cpu->s.data.w[0] >> 12) & 0x0007;
    bool sz = (cpu->s.data.w[0] & 0x0400);
    cpu->SR.C = 0;
    if (cpu->d.data.l == 0) {
        cpu->vector = 5;
        return;
    }
    cpu->dcycles += 20;
    uint64_t quotient = 0L;
    uint64_t remainder = 0L;
    if (sz) {       // 64 bits
        if (cpu->s.data.w[0] & 0x0800) {  // signed
            int64_t sdivisor = (int64_t)(cpu->d.data.sl);
            int64_t sdividend = (int64_t)(((uint64_t)(cpu->R[dr].l)) << 32);
            sdividend |= (uint64_t)(cpu->R[dq].l);
            if ((sdividend == INT64_MIN) && (sdivisor == -1)) {  // overflow (and UB in C)
                cpu->SR.V = 1;
                return;
            }
            int64_t squotient  = sdividend / sdivisor;
            int64_t sremainder = sdividend % sdivisor;
            if ((squotient > 0x7FFFFFFFL) || (squotient < -0x80000000L)) {
                cpu->SR.V = 1;
                return;
            }
            quotient = squotient & 0xFFFFFFFFL;
            remainder = sremainder & 0xFFFFFFFFL;
        } else {                            // unsigned
            uint64_t divisor = (uint64_t)(cpu->d.data.l);
            uint64_t dividend = ((uint64_t)(cpu->R[dr].l)) << 32;
            dividend |= (uint64_t)(cpu->R[dq].l);
            quotient = dividend / divisor;
            remainder = dividend % divisor;
            if (quotient > 0xFFFFFFFFL) {
                cpu->SR.V = 1;
                return;
            }
        }
    } else {        // 32 bits
        if (cpu->s.data.w[0] & 0x0800) {  // signed
            int64_t sdividend = (int64_t)(cpu->R[dq].sl);
            int64_t sdivisor = (int64_t)(cpu->d.data.sl);
            quotient = (sdividend / sdivisor);
            remainder = (sdividend % sdivisor);
        } else {                            // unsigned
            uint64_t dividend = (uint64_t)(cpu->R[dq].l);
            uint64_t divisor = (uint64_t)(cpu->d.data.l);
            quotient = dividend / divisor;
            remainder = dividend % divisor;
        }
    }
    cpu->R[dr].l = (DWORD)(remainder & 0xFFFFFFFFL);
    cpu->R[dq].l = (DWORD)(quotient & 0xFFFFFFFFL);
    cpu->SR.N = (cpu->R[dq].sl < 0) ? 1 : 0;
    cpu->SR.Z = (cpu->R[dq].sl == 0) ? 1 : 0;
    cpu->SR.V = 0;
}
// DIVS
void _OP_divs(CPU30 *c30, const OP *ope) {
    cpu->SR.C = 0;
    if (cpu->s.data.w[0] == 0) {
        cpu->vector = 5;
        return;
    }
    cpu->dcycles += 16;
    
    int32_t divisor = (int32_t)(cpu->d.data.sl);
    int32_t dividend = (int32_t)(cpu->s.data.sw[0]);
    if ((divisor == INT32_MIN) && (dividend == -1)) {     // quotient +2^31: overflow (and UB in C)
        cpu->SR.V = 1;
        cpu->wead = false;
        return;
    }
    int32_t quotient = divisor / dividend;
    int32_t remainder = divisor % dividend;
    
    if ((quotient > 0x7FFF) || (quotient < -0x8000)) {
        cpu->SR.V = 1;
        cpu->wead = false;
        return;
    }
    cpu->result.w[0] = (WORD)(quotient & 0x0000FFFF);
    cpu->result.w[1] = (WORD)(remainder & 0x0000FFFF);
    cpu->SR.N = RW;
    cpu->SR.Z = RZW;
    cpu->SR.V = 0;
}
// DIVU
void _OP_divu(CPU30 *c30, const OP *ope) {
    cpu->SR.C = 0;
    if (cpu->s.data.w[0] == 0) {
        cpu->vector = 5;
        return;
    }
    cpu->dcycles += 16;

    uint32_t divisor = (uint32_t)(cpu->d.data.l);
    uint32_t dividend = (uint32_t)(cpu->s.data.w[0]);
    uint32_t quotient = divisor / dividend;
    uint32_t remainder = divisor % dividend;
    
    if (quotient > 0xFFFF) {
        cpu->SR.V = 1;
        cpu->wead = false;
        return;
    }
    cpu->result.w[0] = (WORD)(quotient & 0x0000FFFF);
    cpu->result.w[1] = (WORD)(remainder & 0x0000FFFF);
    cpu->SR.N = RW;
    cpu->SR.Z = RZW;
    cpu->SR.V = 0;
}
// MULSUL
void _OP_mulsul(CPU30 *c30, const OP *ope) {
    BYTE dh = cpu->s.data.w[0] & 0x0007;
    BYTE dl = (cpu->s.data.w[0] >> 12) & 0x0007;
    bool sz = (cpu->s.data.w[0] & 0x0400) != 0;
    
    cpu->SR.C = 0;
    cpu->dcycles += 30;
    if ((cpu->s.data.w[0] & 0x0800) == 0) {  // unsigned
        uint64_t a = (uint64_t)(cpu->d.data.l);
        uint64_t b = (uint64_t)(cpu->R[dl].l);
        uint64_t prod = a*b;
        if (sz) {
            cpu->SR.V = 0;
            cpu->SR.Z = (prod == 0) ? 1 : 0;
            cpu->SR.N = (prod & 0x8000000000000000L) ? 1 : 0;
            cpu->R[dh].l = (DWORD)((prod >> 32) & 0xFFFFFFFFL);
            cpu->R[dl].l = (DWORD)(prod & 0xFFFFFFFFL);
        } else {
            cpu->SR.V = (prod > 0xFFFFFFFFL) ? 1 : 0;       // and keep the result
            cpu->SR.Z = (prod == 0) ? 1 : 0;
            cpu->SR.N = (prod & 0x8000000000000000L) ? 1 : 0;
            cpu->R[dl].l = (DWORD)(prod & 0xFFFFFFFFL);
        }
    } else {                            // signed
        int64_t a = (int64_t)(cpu->d.data.sl);
        int64_t b = (int64_t)(cpu->R[dl].sl);
        int64_t prod = a*b;
        if (sz) {
            cpu->SR.V = 0;
            cpu->SR.Z = (prod == 0) ? 1 : 0;
            cpu->SR.N = (prod < 0) ? 1 : 0;
            cpu->R[dh].l = (DWORD)((((uint64_t)(prod)) >> 32) & 0xFFFFFFFFL);
            cpu->R[dl].l = (DWORD)(prod & 0xFFFFFFFFL);
        } else {
            cpu->SR.V = ((prod > 0x7FFFFFFFL) || (prod < -0x80000000L)) ? 1 : 0;    // and keep the result
            cpu->SR.Z = (prod == 0) ? 1 : 0;
            cpu->SR.N = (prod < 0) ? 1 : 0;
            cpu->R[dl].l = (DWORD)(prod & 0xFFFFFFFFL);
        }
    }
    cpu->dcycles += 16;
}
// MULU
void _OP_mulu(CPU30 *c30, const OP *ope) {
    cpu->result.l = ((DWORD)(cpu->s.data.w[0])) * ((DWORD)(cpu->d.data.w[0]));
    cpu->SR.Z = RZL;
    cpu->SR.N = RL;
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    cpu->dcycles += 16;
}
// MULS
void _OP_muls(CPU30 *c30, const OP *ope) {
    cpu->result.sl = ((SDWORD)(cpu->s.data.sw[0])) * ((SDWORD)(cpu->d.data.sw[0]));
    cpu->SR.Z = RZL;
    cpu->SR.N = RL;
    cpu->SR.V = 0;
    cpu->SR.C = 0;
    
    cpu->dcycles += 16;
}
// EXG An,An
void _OP_exgaa(CPU30 *c30, const OP *ope) {
    cpu->R[ope->eas.reg].l = cpu->d.data.l;
    cpu->result.l = cpu->s.data.l;
}
// EXG An,Dn
void _OP_exgad(CPU30 *c30, const OP *ope) {
    cpu->R[ope->eas.reg].l = cpu->d.data.l;
    cpu->result.l = cpu->s.data.l;
}
// EXG Dn,Dn
void _OP_exgdd(CPU30 *c30, const OP *ope) {
    cpu->R[ope->eas.reg].l = cpu->d.data.l;
    cpu->result.l = cpu->s.data.l;
}

// ASL #,Dn
void _OP_asl(CPU30 *c30, const OP *ope) {
    cpu->s.data.b[0] &= 0x3F;
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    MEM8 result = {0};
    switch (ope->ead.isize) {
        case 1:
            result.b[0] = cpu->d.data.b[0];
            if (cpu->s.data.b[0] != 0) {
                result.q <<= cpu->s.data.b[0];
                cpu->SR.C = cpu->SR.X = result.b[1] & 1;
                cpu->d.data.b[0] &= _shift_8_table[cpu->s.data.b[0] + 1];
                cpu->SR.V = ((cpu->d.data.b[0] == 0) || ((cpu->d.data.b[0] == _shift_8_table[cpu->s.data.b[0] + 1]) && (cpu->s.data.b[0] < 8))) ? 0 : 1;
            }
            cpu->result.b[0] = result.b[0];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            result.w[0] = cpu->d.data.w[0];
            if (cpu->s.data.b[0] != 0) {
                result.q <<= cpu->s.data.b[0];
                cpu->SR.C = cpu->SR.X = result.w[1] & 1;
                cpu->d.data.w[0] &= _shift_16_table[cpu->s.data.b[0] + 1];
                cpu->SR.V = ((cpu->d.data.w[0] == 0) || ((cpu->d.data.w[0] == _shift_16_table[cpu->s.data.b[0] + 1]) && (cpu->s.data.b[0] < 16))) ? 0 : 1;
            }
            cpu->result.w[0] = result.w[0];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            result.l[0] = cpu->d.data.l;
            if (cpu->s.data.b[0] != 0) {
                result.q <<= cpu->s.data.b[0];
                cpu->SR.C = cpu->SR.X = result.l[1] & 1;
                cpu->d.data.l &= _shift_32_table[cpu->s.data.b[0] + 1];
                cpu->SR.V = ((cpu->d.data.l == 0) || ((cpu->d.data.l == _shift_32_table[cpu->s.data.b[0] + 1]) && (cpu->s.data.b[0] < 32))) ? 0 : 1;
            }
            cpu->result.l = result.l[0];
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}
// ASR
void _OP_asr(CPU30 *c30, const OP *ope) {
    cpu->s.data.b[0] &= 0x3F;
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    MEM8 result = {0};
    switch (ope->ead.isize) {
        case 1:
            result.sb[7] = cpu->d.data.sb[0];
            if (cpu->s.data.b[0] != 0) {
                result.sq >>= cpu->s.data.b[0];
                cpu->SR.X = cpu->SR.C = (result.sb[6] < 0) ? 1 : 0;
            }
            cpu->result.sb[0] = result.sb[7];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            result.sw[3] = cpu->d.data.sw[0];
            if (cpu->s.data.b[0] != 0) {
                result.sq >>= cpu->s.data.b[0];
                cpu->SR.X = cpu->SR.C = (result.sw[2] < 0) ? 1 : 0;
            }
            cpu->result.sw[0] = result.sw[3];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            result.sl[1] = cpu->d.data.sl;
            if (cpu->s.data.b[0] != 0) {
                result.sq >>= cpu->s.data.b[0];
                cpu->SR.X = cpu->SR.C = (result.sl[0] < 0) ? 1 : 0;
            }
            cpu->result.sl = result.sl[1];
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}

void _OP_lsl(CPU30 *c30, const OP *ope) {
    cpu->s.data.b[0] &= 0x3F;
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    MEM8 result = {0};
    switch (ope->ead.isize) {
        case 1:
            result.b[0] = cpu->d.data.b[0];
            if (cpu->s.data.b[0] != 0) {
                result.q <<= cpu->s.data.b[0];
                cpu->SR.C = cpu->SR.X = result.b[1] & 1;
            }
            cpu->result.b[0] = result.b[0];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            result.w[0] = cpu->d.data.w[0];
            if (cpu->s.data.b[0] != 0) {
                result.q <<= cpu->s.data.b[0];
                cpu->SR.C = cpu->SR.X = result.w[1] & 1;
            }
            cpu->result.w[0] = result.w[0];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            result.l[0] = cpu->d.data.l;
            if (cpu->s.data.b[0] != 0) {
                result.q <<= cpu->s.data.b[0];
                cpu->SR.C = cpu->SR.X = result.l[1] & 1;
            }
            cpu->result.l = result.l[0];
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}

void _OP_lsr(CPU30 *c30, const OP *ope) {
    cpu->s.data.b[0] &= 0x3F;
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    MEM8 result = {0};
    switch (ope->ead.isize) {
        case 1:
            result.b[7] = cpu->d.data.b[0];
            if (cpu->s.data.b[0] != 0) {
                result.q >>= cpu->s.data.b[0];
                cpu->SR.X = cpu->SR.C = (result.sb[6] < 0) ? 1 : 0;
            }
            cpu->result.b[0] = result.b[7];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            result.w[3] = cpu->d.data.w[0];
            if (cpu->s.data.b[0] != 0) {
                result.q >>= cpu->s.data.b[0];
                cpu->SR.X = cpu->SR.C = (result.sw[2] < 0) ? 1 : 0;
            }
            cpu->result.w[0] = result.w[3];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            result.l[1] = cpu->d.data.l;
            if (cpu->s.data.b[0] != 0) {
                result.q >>= cpu->s.data.b[0];
                cpu->SR.X = cpu->SR.C = (result.sl[0] < 0) ? 1 : 0;
            }
            cpu->result.l = result.l[1];
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}

void _OP_roxl(CPU30 *c30, const OP *ope) { // seen with hp vue & netbsd
    cpu->s.data.b[0] &= 0x3F;
    cpu->SR.V = 0;

    cpu->result.l = cpu->d.data.l;
    while (cpu->s.data.b[0]--) {
        switch (ope->ead.isize) {
            case 1:
                cpu->SR.C = (cpu->result.b[0] & 0x80) ? 1 : 0;
                cpu->result.b[0] = (cpu->result.b[0] << 1) | cpu->SR.X;
                break;
            case 2:
                cpu->SR.C = (cpu->result.w[0] & 0x8000) ? 1 : 0;
                cpu->result.w[0] = (cpu->result.w[0] << 1) | cpu->SR.X;
                break;
            default:
                cpu->SR.C = (cpu->result.l & 0x80000000) ? 1 : 0;
                cpu->result.l = (cpu->result.l << 1) | cpu->SR.X;
                break;
        }
        cpu->SR.X = cpu->SR.C;
    }
    switch (ope->ead.isize) {
        case 1:
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
    cpu->SR.C = cpu->SR.X;
}

void _OP_roxr(CPU30 *c30, const OP *ope) {     // sometimes used do it !
    cpu->s.data.b[0] &= 0x3F;
    cpu->SR.V = 0;
    cpu->result.l = cpu->d.data.l;
    while (cpu->s.data.b[0]--) {
        switch (ope->ead.isize) {
            case 1:
                cpu->SR.C = (cpu->result.b[0] & 0x01) ? 1 : 0;
                cpu->result.b[0] = ((cpu->result.b[0] >> 1) & 0x7F) | (cpu->SR.X ? 0x80 : 0x00);
                break;
            case 2:
                cpu->SR.C = (cpu->result.w[0] & 0x0001) ? 1 : 0;
                cpu->result.w[0] = ((cpu->result.w[0] >> 1) & 0x7FFF) | (cpu->SR.X ? 0x8000 : 0x0000);
                break;
            default:
                cpu->SR.C = (cpu->result.l & 0x00000001) ? 1 : 0;
                cpu->result.l = ((cpu->result.l >> 1) & 0x7FFFFFFF) | (cpu->SR.X ? 0x80000000 : 0x00000000);
                break;
        }
        cpu->SR.X = cpu->SR.C;
    }
    switch (ope->ead.isize) {
        case 1:
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
    cpu->SR.C = cpu->SR.X;
}

void _OP_rol(CPU30 *c30, const OP *ope) {
    cpu->s.data.b[0] &= 0x3F;
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    MEM8 result = {0};
    switch (ope->ead.isize) {
        case 1:
            result.b[0] = result.b[1] = cpu->d.data.b[0];
            if (cpu->s.data.b[0] != 0) {
                result.q <<= cpu->s.data.b[0] & 7;
                cpu->SR.C = result.b[1] & 1;
            }
            cpu->result.b[0] = result.b[1];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            result.w[0] = result.w[1] = cpu->d.data.w[0];
            if (cpu->s.data.b[0] != 0) {
                result.q <<= cpu->s.data.b[0] & 15;
                cpu->SR.C = result.w[1] & 1;
            }
            cpu->result.w[0] = result.w[1];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            result.l[0] = result.l[1] = cpu->d.data.l;
            if (cpu->s.data.b[0] != 0) {
                result.q <<= cpu->s.data.b[0] & 31;
                cpu->SR.C = result.l[1] & 1;
            }
            cpu->result.l = result.l[1];
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}

void _OP_ror(CPU30 *c30, const OP *ope) {
    cpu->s.data.b[0] &= 0x3F;
    cpu->SR.C = 0;
    cpu->SR.V = 0;
    MEM8 result = {0};
    switch (ope->ead.isize) {
        case 1:
            result.b[0] = result.b[1] = cpu->d.data.b[0];
            if (cpu->s.data.b[0] != 0) {
                result.q >>= cpu->s.data.b[0] & 7;
                cpu->SR.C = result.b[0] >> 7;
            }
            cpu->result.b[0] = result.b[0];
            cpu->SR.Z = RZB;
            cpu->SR.N = RB;
            break;
        case 2:
            result.w[0] = result.w[1] = cpu->d.data.w[0];
            if (cpu->s.data.b[0] != 0) {
                result.q >>= cpu->s.data.b[0] & 15;
                cpu->SR.C = result.w[0] >> 15;
            }
            cpu->result.w[0] = result.w[0];
            cpu->SR.Z = RZW;
            cpu->SR.N = RW;
            break;
        default:
            result.l[0] = result.l[1] = cpu->d.data.l;
            if (cpu->s.data.b[0] != 0) {
                result.q >>= cpu->s.data.b[0] & 31;
                cpu->SR.C = result.l[0] >> 31;
            }
            cpu->result.l = result.l[0];
            cpu->SR.Z = RZL;
            cpu->SR.N = RL;
            break;
    }
}
// ASL Ea
void _OP_aslm(CPU30 *c30, const OP *ope) {
    cpu->SR.C = (cpu->s.data.w[0] & 0x8000) ? 1 : 0;
    cpu->result.w[0] = cpu->s.data.w[0] << 1;
    cpu->SR.X = cpu->SR.C;
    cpu->SR.Z = RZW;
    cpu->SR.N = RW;
    cpu->SR.V = (cpu->SR.C != cpu->SR.N);
}
// ASR Ea
void _OP_asrm(CPU30 *c30, const OP *ope) {
    cpu->SR.C = (cpu->s.data.w[0] & 0x0001) ? 1 : 0;
    cpu->result.sw[0] = cpu->s.data.sw[0] >> 1;
    cpu->SR.X = cpu->SR.C;
    cpu->SR.Z = RZW;
    cpu->SR.N = RW;
    cpu->SR.V = 0;
}
// LSL Ea
void _OP_lslm(CPU30 *c30, const OP *ope) {
    cpu->SR.C = (cpu->s.data.w[0] & 0x8000) ? 1 : 0;
    cpu->result.w[0] = (cpu->s.data.w[0] << 1);
    cpu->SR.X = cpu->SR.C;
    cpu->SR.Z = RZW;
    cpu->SR.N = RW;
    cpu->SR.V = 0;
}
// LSR Ea
void _OP_lsrm(CPU30 *c30, const OP *ope) {
    cpu->SR.C = (cpu->s.data.w[0] & 0x0001) ? 1 : 0;
    cpu->result.w[0] = (cpu->s.data.w[0] >> 1); // & 0x7FFF;
    cpu->SR.X = cpu->SR.C;
    cpu->SR.Z = RZW;
    cpu->SR.N = RW;
    cpu->SR.V = 0;
}
// ROXL Ea
void _OP_roxlm(CPU30 *c30, const OP *ope) {
    cpu->SR.C = (cpu->s.data.w[0] & 0x8000) ? 1 : 0;
    cpu->result.w[0] = (cpu->s.data.w[0] << 1) | (cpu->SR.X ? 1 : 0);
    cpu->SR.X = cpu->SR.C;
    cpu->SR.Z = RZW;
    cpu->SR.N = RW;
    cpu->SR.V = 0;
}
// ROXR Ea
void _OP_roxrm(CPU30 *c30, const OP *ope) {
    cpu->SR.C = (cpu->s.data.w[0] & 0x0001) ? 1 : 0;
    cpu->result.w[0] = (cpu->s.data.w[0] >> 1) | (cpu->SR.X ? 0x8000 : 0x0000);
    cpu->SR.X = cpu->SR.C;
    cpu->SR.Z = RZW;
    cpu->SR.N = RW;
    cpu->SR.V = 0;
}
// ROL Ea
void _OP_rolm(CPU30 *c30, const OP *ope) {
    cpu->SR.C = (cpu->s.data.w[0] & 0x8000) ? 1 : 0;
    cpu->result.w[0] = (cpu->s.data.w[0] << 1) | (cpu->SR.C ? 1 : 0);
    cpu->SR.Z = RZW;
    cpu->SR.N = RW;
    cpu->SR.V = 0;
}
// ROR Ea
void _OP_rorm(CPU30 *c30, const OP *ope) {
    cpu->SR.C = (cpu->s.data.w[0] & 0x0001) ? 1 : 0;
    cpu->result.w[0] = (cpu->s.data.w[0] >> 1) | (cpu->SR.C ? 0x8000 : 0x0000);
    cpu->SR.Z = RZW;
    cpu->SR.N = RW;
    cpu->SR.V = 0;
}

// NIL op
void _OP_nil(CPU30 *c30, const OP *ope) {
}



// Decode descriptor: old complete layout (EA with constant, sd, quick,
// opcode), filled by decodeOp then qg_bind, and reduced to OP (32 bytes) by op_pack.


//
// Generated fast functions (_QG_): the body of the generic path of Cpu30_DoOp
// (EA computation/read, operation, write), with constant addressing
// modes: ea30_do / ea30_write are expanded without a switch. The result, the
// accesses and the cycles are exactly those of the generic path.
//   _QG1_<s>      : "sd" operations (a single EA: eas, read then written back)
//   _QG2_<s>_<d>  : two-EA operations (eas then ead)
// The operation itself is the old _OP_xxx, stored in ope->gop by
// Cpu30_InitOps (qg_bind); ope->op points to the generated function.
//

#define QG1(SN, SM) \
static void _QG1_##SN(CPU30 *c30, const OP *op) { \
    if (SM != EA_NONE) { \
        ea30_do(c30, SM, &op->eas, &cpu->s, !(cpu->wead), op->reas); \
        if (cpu->bus != BUS_OK) return; \
    } \
    op->gop(c30, op); \
    if (cpu->bus != BUS_OK) return; \
    if (cpu->vector != 0) return; \
    if (cpu->wead) ea30_write(c30, SM, &op->eas, &cpu->s); \
}
#define QG2(SN, DN, SM, DM) \
static void _QG2_##SN##_##DN(CPU30 *c30, const OP *op) { \
    if (SM != EA_NONE) { \
        ea30_do(c30, SM, &op->eas, &cpu->s, true, op->reas); \
        if (cpu->bus != BUS_OK) return; \
    } \
    if (DM != EA_NONE) { \
        ea30_do(c30, DM, &op->ead, &cpu->d, !(cpu->wead), op->read); \
        if (cpu->bus != BUS_OK) return; \
    } \
    op->gop(c30, op); \
    if (cpu->bus != BUS_OK) return; \
    if (cpu->vector != 0) return; \
    if (cpu->wead) ea30_write(c30, DM, &op->ead, &cpu->d); \
}

QG1(NONE, EA_NONE)
QG1(D, EA_D)
QG1(A, EA_A)
QG1(IA, EA_IA)
QG1(IAI, EA_IAI)
QG1(IAD, EA_IAD)
QG1(IDA, EA_IDA)
QG1(IDAX, EA_IDAX)
QG1(IXW, EA_IXW)
QG1(IXL, EA_IXL)
QG1(IDP, EA_IDP)
QG1(IDPX, EA_IDPX)
QG1(IMM, EA_IMM)
QG1(BCC, EA_BCC)
QG1(DBCC, EA_DBCC)
QG1(CCR, EA_CCR)
QG1(SR, EA_SR)
QG1(USP, EA_USP)
QG2(NONE, NONE, EA_NONE, EA_NONE)
QG2(NONE, D, EA_NONE, EA_D)
QG2(NONE, A, EA_NONE, EA_A)
QG2(NONE, IA, EA_NONE, EA_IA)
QG2(NONE, IAI, EA_NONE, EA_IAI)
QG2(NONE, IAD, EA_NONE, EA_IAD)
QG2(NONE, IDA, EA_NONE, EA_IDA)
QG2(NONE, IDAX, EA_NONE, EA_IDAX)
QG2(NONE, IXW, EA_NONE, EA_IXW)
QG2(NONE, IXL, EA_NONE, EA_IXL)
QG2(NONE, IDP, EA_NONE, EA_IDP)
QG2(NONE, IDPX, EA_NONE, EA_IDPX)
QG2(NONE, IMM, EA_NONE, EA_IMM)
QG2(NONE, BCC, EA_NONE, EA_BCC)
QG2(NONE, DBCC, EA_NONE, EA_DBCC)
QG2(NONE, CCR, EA_NONE, EA_CCR)
QG2(NONE, SR, EA_NONE, EA_SR)
QG2(NONE, USP, EA_NONE, EA_USP)
QG2(D, NONE, EA_D, EA_NONE)
QG2(D, D, EA_D, EA_D)
QG2(D, A, EA_D, EA_A)
QG2(D, IA, EA_D, EA_IA)
QG2(D, IAI, EA_D, EA_IAI)
QG2(D, IAD, EA_D, EA_IAD)
QG2(D, IDA, EA_D, EA_IDA)
QG2(D, IDAX, EA_D, EA_IDAX)
QG2(D, IXW, EA_D, EA_IXW)
QG2(D, IXL, EA_D, EA_IXL)
QG2(D, IDP, EA_D, EA_IDP)
QG2(D, IDPX, EA_D, EA_IDPX)
QG2(D, IMM, EA_D, EA_IMM)
QG2(D, BCC, EA_D, EA_BCC)
QG2(D, DBCC, EA_D, EA_DBCC)
QG2(D, CCR, EA_D, EA_CCR)
QG2(D, SR, EA_D, EA_SR)
QG2(D, USP, EA_D, EA_USP)
QG2(A, NONE, EA_A, EA_NONE)
QG2(A, D, EA_A, EA_D)
QG2(A, A, EA_A, EA_A)
QG2(A, IA, EA_A, EA_IA)
QG2(A, IAI, EA_A, EA_IAI)
QG2(A, IAD, EA_A, EA_IAD)
QG2(A, IDA, EA_A, EA_IDA)
QG2(A, IDAX, EA_A, EA_IDAX)
QG2(A, IXW, EA_A, EA_IXW)
QG2(A, IXL, EA_A, EA_IXL)
QG2(A, IDP, EA_A, EA_IDP)
QG2(A, IDPX, EA_A, EA_IDPX)
QG2(A, IMM, EA_A, EA_IMM)
QG2(A, BCC, EA_A, EA_BCC)
QG2(A, DBCC, EA_A, EA_DBCC)
QG2(A, CCR, EA_A, EA_CCR)
QG2(A, SR, EA_A, EA_SR)
QG2(A, USP, EA_A, EA_USP)
QG2(IA, NONE, EA_IA, EA_NONE)
QG2(IA, D, EA_IA, EA_D)
QG2(IA, A, EA_IA, EA_A)
QG2(IA, IA, EA_IA, EA_IA)
QG2(IA, IAI, EA_IA, EA_IAI)
QG2(IA, IAD, EA_IA, EA_IAD)
QG2(IA, IDA, EA_IA, EA_IDA)
QG2(IA, IDAX, EA_IA, EA_IDAX)
QG2(IA, IXW, EA_IA, EA_IXW)
QG2(IA, IXL, EA_IA, EA_IXL)
QG2(IA, IDP, EA_IA, EA_IDP)
QG2(IA, IDPX, EA_IA, EA_IDPX)
QG2(IA, IMM, EA_IA, EA_IMM)
QG2(IA, BCC, EA_IA, EA_BCC)
QG2(IA, DBCC, EA_IA, EA_DBCC)
QG2(IA, CCR, EA_IA, EA_CCR)
QG2(IA, SR, EA_IA, EA_SR)
QG2(IA, USP, EA_IA, EA_USP)
QG2(IAI, NONE, EA_IAI, EA_NONE)
QG2(IAI, D, EA_IAI, EA_D)
QG2(IAI, A, EA_IAI, EA_A)
QG2(IAI, IA, EA_IAI, EA_IA)
QG2(IAI, IAI, EA_IAI, EA_IAI)
QG2(IAI, IAD, EA_IAI, EA_IAD)
QG2(IAI, IDA, EA_IAI, EA_IDA)
QG2(IAI, IDAX, EA_IAI, EA_IDAX)
QG2(IAI, IXW, EA_IAI, EA_IXW)
QG2(IAI, IXL, EA_IAI, EA_IXL)
QG2(IAI, IDP, EA_IAI, EA_IDP)
QG2(IAI, IDPX, EA_IAI, EA_IDPX)
QG2(IAI, IMM, EA_IAI, EA_IMM)
QG2(IAI, BCC, EA_IAI, EA_BCC)
QG2(IAI, DBCC, EA_IAI, EA_DBCC)
QG2(IAI, CCR, EA_IAI, EA_CCR)
QG2(IAI, SR, EA_IAI, EA_SR)
QG2(IAI, USP, EA_IAI, EA_USP)
QG2(IAD, NONE, EA_IAD, EA_NONE)
QG2(IAD, D, EA_IAD, EA_D)
QG2(IAD, A, EA_IAD, EA_A)
QG2(IAD, IA, EA_IAD, EA_IA)
QG2(IAD, IAI, EA_IAD, EA_IAI)
QG2(IAD, IAD, EA_IAD, EA_IAD)
QG2(IAD, IDA, EA_IAD, EA_IDA)
QG2(IAD, IDAX, EA_IAD, EA_IDAX)
QG2(IAD, IXW, EA_IAD, EA_IXW)
QG2(IAD, IXL, EA_IAD, EA_IXL)
QG2(IAD, IDP, EA_IAD, EA_IDP)
QG2(IAD, IDPX, EA_IAD, EA_IDPX)
QG2(IAD, IMM, EA_IAD, EA_IMM)
QG2(IAD, BCC, EA_IAD, EA_BCC)
QG2(IAD, DBCC, EA_IAD, EA_DBCC)
QG2(IAD, CCR, EA_IAD, EA_CCR)
QG2(IAD, SR, EA_IAD, EA_SR)
QG2(IAD, USP, EA_IAD, EA_USP)
QG2(IDA, NONE, EA_IDA, EA_NONE)
QG2(IDA, D, EA_IDA, EA_D)
QG2(IDA, A, EA_IDA, EA_A)
QG2(IDA, IA, EA_IDA, EA_IA)
QG2(IDA, IAI, EA_IDA, EA_IAI)
QG2(IDA, IAD, EA_IDA, EA_IAD)
QG2(IDA, IDA, EA_IDA, EA_IDA)
QG2(IDA, IDAX, EA_IDA, EA_IDAX)
QG2(IDA, IXW, EA_IDA, EA_IXW)
QG2(IDA, IXL, EA_IDA, EA_IXL)
QG2(IDA, IDP, EA_IDA, EA_IDP)
QG2(IDA, IDPX, EA_IDA, EA_IDPX)
QG2(IDA, IMM, EA_IDA, EA_IMM)
QG2(IDA, BCC, EA_IDA, EA_BCC)
QG2(IDA, DBCC, EA_IDA, EA_DBCC)
QG2(IDA, CCR, EA_IDA, EA_CCR)
QG2(IDA, SR, EA_IDA, EA_SR)
QG2(IDA, USP, EA_IDA, EA_USP)
QG2(IDAX, NONE, EA_IDAX, EA_NONE)
QG2(IDAX, D, EA_IDAX, EA_D)
QG2(IDAX, A, EA_IDAX, EA_A)
QG2(IDAX, IA, EA_IDAX, EA_IA)
QG2(IDAX, IAI, EA_IDAX, EA_IAI)
QG2(IDAX, IAD, EA_IDAX, EA_IAD)
QG2(IDAX, IDA, EA_IDAX, EA_IDA)
QG2(IDAX, IDAX, EA_IDAX, EA_IDAX)
QG2(IDAX, IXW, EA_IDAX, EA_IXW)
QG2(IDAX, IXL, EA_IDAX, EA_IXL)
QG2(IDAX, IDP, EA_IDAX, EA_IDP)
QG2(IDAX, IDPX, EA_IDAX, EA_IDPX)
QG2(IDAX, IMM, EA_IDAX, EA_IMM)
QG2(IDAX, BCC, EA_IDAX, EA_BCC)
QG2(IDAX, DBCC, EA_IDAX, EA_DBCC)
QG2(IDAX, CCR, EA_IDAX, EA_CCR)
QG2(IDAX, SR, EA_IDAX, EA_SR)
QG2(IDAX, USP, EA_IDAX, EA_USP)
QG2(IXW, NONE, EA_IXW, EA_NONE)
QG2(IXW, D, EA_IXW, EA_D)
QG2(IXW, A, EA_IXW, EA_A)
QG2(IXW, IA, EA_IXW, EA_IA)
QG2(IXW, IAI, EA_IXW, EA_IAI)
QG2(IXW, IAD, EA_IXW, EA_IAD)
QG2(IXW, IDA, EA_IXW, EA_IDA)
QG2(IXW, IDAX, EA_IXW, EA_IDAX)
QG2(IXW, IXW, EA_IXW, EA_IXW)
QG2(IXW, IXL, EA_IXW, EA_IXL)
QG2(IXW, IDP, EA_IXW, EA_IDP)
QG2(IXW, IDPX, EA_IXW, EA_IDPX)
QG2(IXW, IMM, EA_IXW, EA_IMM)
QG2(IXW, BCC, EA_IXW, EA_BCC)
QG2(IXW, DBCC, EA_IXW, EA_DBCC)
QG2(IXW, CCR, EA_IXW, EA_CCR)
QG2(IXW, SR, EA_IXW, EA_SR)
QG2(IXW, USP, EA_IXW, EA_USP)
QG2(IXL, NONE, EA_IXL, EA_NONE)
QG2(IXL, D, EA_IXL, EA_D)
QG2(IXL, A, EA_IXL, EA_A)
QG2(IXL, IA, EA_IXL, EA_IA)
QG2(IXL, IAI, EA_IXL, EA_IAI)
QG2(IXL, IAD, EA_IXL, EA_IAD)
QG2(IXL, IDA, EA_IXL, EA_IDA)
QG2(IXL, IDAX, EA_IXL, EA_IDAX)
QG2(IXL, IXW, EA_IXL, EA_IXW)
QG2(IXL, IXL, EA_IXL, EA_IXL)
QG2(IXL, IDP, EA_IXL, EA_IDP)
QG2(IXL, IDPX, EA_IXL, EA_IDPX)
QG2(IXL, IMM, EA_IXL, EA_IMM)
QG2(IXL, BCC, EA_IXL, EA_BCC)
QG2(IXL, DBCC, EA_IXL, EA_DBCC)
QG2(IXL, CCR, EA_IXL, EA_CCR)
QG2(IXL, SR, EA_IXL, EA_SR)
QG2(IXL, USP, EA_IXL, EA_USP)
QG2(IDP, NONE, EA_IDP, EA_NONE)
QG2(IDP, D, EA_IDP, EA_D)
QG2(IDP, A, EA_IDP, EA_A)
QG2(IDP, IA, EA_IDP, EA_IA)
QG2(IDP, IAI, EA_IDP, EA_IAI)
QG2(IDP, IAD, EA_IDP, EA_IAD)
QG2(IDP, IDA, EA_IDP, EA_IDA)
QG2(IDP, IDAX, EA_IDP, EA_IDAX)
QG2(IDP, IXW, EA_IDP, EA_IXW)
QG2(IDP, IXL, EA_IDP, EA_IXL)
QG2(IDP, IDP, EA_IDP, EA_IDP)
QG2(IDP, IDPX, EA_IDP, EA_IDPX)
QG2(IDP, IMM, EA_IDP, EA_IMM)
QG2(IDP, BCC, EA_IDP, EA_BCC)
QG2(IDP, DBCC, EA_IDP, EA_DBCC)
QG2(IDP, CCR, EA_IDP, EA_CCR)
QG2(IDP, SR, EA_IDP, EA_SR)
QG2(IDP, USP, EA_IDP, EA_USP)
QG2(IDPX, NONE, EA_IDPX, EA_NONE)
QG2(IDPX, D, EA_IDPX, EA_D)
QG2(IDPX, A, EA_IDPX, EA_A)
QG2(IDPX, IA, EA_IDPX, EA_IA)
QG2(IDPX, IAI, EA_IDPX, EA_IAI)
QG2(IDPX, IAD, EA_IDPX, EA_IAD)
QG2(IDPX, IDA, EA_IDPX, EA_IDA)
QG2(IDPX, IDAX, EA_IDPX, EA_IDAX)
QG2(IDPX, IXW, EA_IDPX, EA_IXW)
QG2(IDPX, IXL, EA_IDPX, EA_IXL)
QG2(IDPX, IDP, EA_IDPX, EA_IDP)
QG2(IDPX, IDPX, EA_IDPX, EA_IDPX)
QG2(IDPX, IMM, EA_IDPX, EA_IMM)
QG2(IDPX, BCC, EA_IDPX, EA_BCC)
QG2(IDPX, DBCC, EA_IDPX, EA_DBCC)
QG2(IDPX, CCR, EA_IDPX, EA_CCR)
QG2(IDPX, SR, EA_IDPX, EA_SR)
QG2(IDPX, USP, EA_IDPX, EA_USP)
QG2(IMM, NONE, EA_IMM, EA_NONE)
QG2(IMM, D, EA_IMM, EA_D)
QG2(IMM, A, EA_IMM, EA_A)
QG2(IMM, IA, EA_IMM, EA_IA)
QG2(IMM, IAI, EA_IMM, EA_IAI)
QG2(IMM, IAD, EA_IMM, EA_IAD)
QG2(IMM, IDA, EA_IMM, EA_IDA)
QG2(IMM, IDAX, EA_IMM, EA_IDAX)
QG2(IMM, IXW, EA_IMM, EA_IXW)
QG2(IMM, IXL, EA_IMM, EA_IXL)
QG2(IMM, IDP, EA_IMM, EA_IDP)
QG2(IMM, IDPX, EA_IMM, EA_IDPX)
QG2(IMM, IMM, EA_IMM, EA_IMM)
QG2(IMM, BCC, EA_IMM, EA_BCC)
QG2(IMM, DBCC, EA_IMM, EA_DBCC)
QG2(IMM, CCR, EA_IMM, EA_CCR)
QG2(IMM, SR, EA_IMM, EA_SR)
QG2(IMM, USP, EA_IMM, EA_USP)
QG2(BCC, NONE, EA_BCC, EA_NONE)
QG2(BCC, D, EA_BCC, EA_D)
QG2(BCC, A, EA_BCC, EA_A)
QG2(BCC, IA, EA_BCC, EA_IA)
QG2(BCC, IAI, EA_BCC, EA_IAI)
QG2(BCC, IAD, EA_BCC, EA_IAD)
QG2(BCC, IDA, EA_BCC, EA_IDA)
QG2(BCC, IDAX, EA_BCC, EA_IDAX)
QG2(BCC, IXW, EA_BCC, EA_IXW)
QG2(BCC, IXL, EA_BCC, EA_IXL)
QG2(BCC, IDP, EA_BCC, EA_IDP)
QG2(BCC, IDPX, EA_BCC, EA_IDPX)
QG2(BCC, IMM, EA_BCC, EA_IMM)
QG2(BCC, BCC, EA_BCC, EA_BCC)
QG2(BCC, DBCC, EA_BCC, EA_DBCC)
QG2(BCC, CCR, EA_BCC, EA_CCR)
QG2(BCC, SR, EA_BCC, EA_SR)
QG2(BCC, USP, EA_BCC, EA_USP)
QG2(DBCC, NONE, EA_DBCC, EA_NONE)
QG2(DBCC, D, EA_DBCC, EA_D)
QG2(DBCC, A, EA_DBCC, EA_A)
QG2(DBCC, IA, EA_DBCC, EA_IA)
QG2(DBCC, IAI, EA_DBCC, EA_IAI)
QG2(DBCC, IAD, EA_DBCC, EA_IAD)
QG2(DBCC, IDA, EA_DBCC, EA_IDA)
QG2(DBCC, IDAX, EA_DBCC, EA_IDAX)
QG2(DBCC, IXW, EA_DBCC, EA_IXW)
QG2(DBCC, IXL, EA_DBCC, EA_IXL)
QG2(DBCC, IDP, EA_DBCC, EA_IDP)
QG2(DBCC, IDPX, EA_DBCC, EA_IDPX)
QG2(DBCC, IMM, EA_DBCC, EA_IMM)
QG2(DBCC, BCC, EA_DBCC, EA_BCC)
QG2(DBCC, DBCC, EA_DBCC, EA_DBCC)
QG2(DBCC, CCR, EA_DBCC, EA_CCR)
QG2(DBCC, SR, EA_DBCC, EA_SR)
QG2(DBCC, USP, EA_DBCC, EA_USP)
QG2(CCR, NONE, EA_CCR, EA_NONE)
QG2(CCR, D, EA_CCR, EA_D)
QG2(CCR, A, EA_CCR, EA_A)
QG2(CCR, IA, EA_CCR, EA_IA)
QG2(CCR, IAI, EA_CCR, EA_IAI)
QG2(CCR, IAD, EA_CCR, EA_IAD)
QG2(CCR, IDA, EA_CCR, EA_IDA)
QG2(CCR, IDAX, EA_CCR, EA_IDAX)
QG2(CCR, IXW, EA_CCR, EA_IXW)
QG2(CCR, IXL, EA_CCR, EA_IXL)
QG2(CCR, IDP, EA_CCR, EA_IDP)
QG2(CCR, IDPX, EA_CCR, EA_IDPX)
QG2(CCR, IMM, EA_CCR, EA_IMM)
QG2(CCR, BCC, EA_CCR, EA_BCC)
QG2(CCR, DBCC, EA_CCR, EA_DBCC)
QG2(CCR, CCR, EA_CCR, EA_CCR)
QG2(CCR, SR, EA_CCR, EA_SR)
QG2(CCR, USP, EA_CCR, EA_USP)
QG2(SR, NONE, EA_SR, EA_NONE)
QG2(SR, D, EA_SR, EA_D)
QG2(SR, A, EA_SR, EA_A)
QG2(SR, IA, EA_SR, EA_IA)
QG2(SR, IAI, EA_SR, EA_IAI)
QG2(SR, IAD, EA_SR, EA_IAD)
QG2(SR, IDA, EA_SR, EA_IDA)
QG2(SR, IDAX, EA_SR, EA_IDAX)
QG2(SR, IXW, EA_SR, EA_IXW)
QG2(SR, IXL, EA_SR, EA_IXL)
QG2(SR, IDP, EA_SR, EA_IDP)
QG2(SR, IDPX, EA_SR, EA_IDPX)
QG2(SR, IMM, EA_SR, EA_IMM)
QG2(SR, BCC, EA_SR, EA_BCC)
QG2(SR, DBCC, EA_SR, EA_DBCC)
QG2(SR, CCR, EA_SR, EA_CCR)
QG2(SR, SR, EA_SR, EA_SR)
QG2(SR, USP, EA_SR, EA_USP)
QG2(USP, NONE, EA_USP, EA_NONE)
QG2(USP, D, EA_USP, EA_D)
QG2(USP, A, EA_USP, EA_A)
QG2(USP, IA, EA_USP, EA_IA)
QG2(USP, IAI, EA_USP, EA_IAI)
QG2(USP, IAD, EA_USP, EA_IAD)
QG2(USP, IDA, EA_USP, EA_IDA)
QG2(USP, IDAX, EA_USP, EA_IDAX)
QG2(USP, IXW, EA_USP, EA_IXW)
QG2(USP, IXL, EA_USP, EA_IXL)
QG2(USP, IDP, EA_USP, EA_IDP)
QG2(USP, IDPX, EA_USP, EA_IDPX)
QG2(USP, IMM, EA_USP, EA_IMM)
QG2(USP, BCC, EA_USP, EA_BCC)
QG2(USP, DBCC, EA_USP, EA_DBCC)
QG2(USP, CCR, EA_USP, EA_CCR)
QG2(USP, SR, EA_USP, EA_SR)
QG2(USP, USP, EA_USP, EA_USP)
#undef QG1
#undef QG2

// index of the supported modes (-1: mode not handled, the instruction stays on the generic path)
const Top68k qg1_tab[18] = {
    _QG1_NONE, _QG1_D, _QG1_A, _QG1_IA, _QG1_IAI, _QG1_IAD, _QG1_IDA, _QG1_IDAX, _QG1_IXW, _QG1_IXL, _QG1_IDP, _QG1_IDPX, _QG1_IMM, _QG1_BCC, _QG1_DBCC, _QG1_CCR, _QG1_SR, _QG1_USP
};
const Top68k qg2_tab[18][18] = {
    { _QG2_NONE_NONE, _QG2_NONE_D, _QG2_NONE_A, _QG2_NONE_IA, _QG2_NONE_IAI, _QG2_NONE_IAD, _QG2_NONE_IDA, _QG2_NONE_IDAX, _QG2_NONE_IXW, _QG2_NONE_IXL, _QG2_NONE_IDP, _QG2_NONE_IDPX, _QG2_NONE_IMM, _QG2_NONE_BCC, _QG2_NONE_DBCC, _QG2_NONE_CCR, _QG2_NONE_SR, _QG2_NONE_USP },
    { _QG2_D_NONE, _QG2_D_D, _QG2_D_A, _QG2_D_IA, _QG2_D_IAI, _QG2_D_IAD, _QG2_D_IDA, _QG2_D_IDAX, _QG2_D_IXW, _QG2_D_IXL, _QG2_D_IDP, _QG2_D_IDPX, _QG2_D_IMM, _QG2_D_BCC, _QG2_D_DBCC, _QG2_D_CCR, _QG2_D_SR, _QG2_D_USP },
    { _QG2_A_NONE, _QG2_A_D, _QG2_A_A, _QG2_A_IA, _QG2_A_IAI, _QG2_A_IAD, _QG2_A_IDA, _QG2_A_IDAX, _QG2_A_IXW, _QG2_A_IXL, _QG2_A_IDP, _QG2_A_IDPX, _QG2_A_IMM, _QG2_A_BCC, _QG2_A_DBCC, _QG2_A_CCR, _QG2_A_SR, _QG2_A_USP },
    { _QG2_IA_NONE, _QG2_IA_D, _QG2_IA_A, _QG2_IA_IA, _QG2_IA_IAI, _QG2_IA_IAD, _QG2_IA_IDA, _QG2_IA_IDAX, _QG2_IA_IXW, _QG2_IA_IXL, _QG2_IA_IDP, _QG2_IA_IDPX, _QG2_IA_IMM, _QG2_IA_BCC, _QG2_IA_DBCC, _QG2_IA_CCR, _QG2_IA_SR, _QG2_IA_USP },
    { _QG2_IAI_NONE, _QG2_IAI_D, _QG2_IAI_A, _QG2_IAI_IA, _QG2_IAI_IAI, _QG2_IAI_IAD, _QG2_IAI_IDA, _QG2_IAI_IDAX, _QG2_IAI_IXW, _QG2_IAI_IXL, _QG2_IAI_IDP, _QG2_IAI_IDPX, _QG2_IAI_IMM, _QG2_IAI_BCC, _QG2_IAI_DBCC, _QG2_IAI_CCR, _QG2_IAI_SR, _QG2_IAI_USP },
    { _QG2_IAD_NONE, _QG2_IAD_D, _QG2_IAD_A, _QG2_IAD_IA, _QG2_IAD_IAI, _QG2_IAD_IAD, _QG2_IAD_IDA, _QG2_IAD_IDAX, _QG2_IAD_IXW, _QG2_IAD_IXL, _QG2_IAD_IDP, _QG2_IAD_IDPX, _QG2_IAD_IMM, _QG2_IAD_BCC, _QG2_IAD_DBCC, _QG2_IAD_CCR, _QG2_IAD_SR, _QG2_IAD_USP },
    { _QG2_IDA_NONE, _QG2_IDA_D, _QG2_IDA_A, _QG2_IDA_IA, _QG2_IDA_IAI, _QG2_IDA_IAD, _QG2_IDA_IDA, _QG2_IDA_IDAX, _QG2_IDA_IXW, _QG2_IDA_IXL, _QG2_IDA_IDP, _QG2_IDA_IDPX, _QG2_IDA_IMM, _QG2_IDA_BCC, _QG2_IDA_DBCC, _QG2_IDA_CCR, _QG2_IDA_SR, _QG2_IDA_USP },
    { _QG2_IDAX_NONE, _QG2_IDAX_D, _QG2_IDAX_A, _QG2_IDAX_IA, _QG2_IDAX_IAI, _QG2_IDAX_IAD, _QG2_IDAX_IDA, _QG2_IDAX_IDAX, _QG2_IDAX_IXW, _QG2_IDAX_IXL, _QG2_IDAX_IDP, _QG2_IDAX_IDPX, _QG2_IDAX_IMM, _QG2_IDAX_BCC, _QG2_IDAX_DBCC, _QG2_IDAX_CCR, _QG2_IDAX_SR, _QG2_IDAX_USP },
    { _QG2_IXW_NONE, _QG2_IXW_D, _QG2_IXW_A, _QG2_IXW_IA, _QG2_IXW_IAI, _QG2_IXW_IAD, _QG2_IXW_IDA, _QG2_IXW_IDAX, _QG2_IXW_IXW, _QG2_IXW_IXL, _QG2_IXW_IDP, _QG2_IXW_IDPX, _QG2_IXW_IMM, _QG2_IXW_BCC, _QG2_IXW_DBCC, _QG2_IXW_CCR, _QG2_IXW_SR, _QG2_IXW_USP },
    { _QG2_IXL_NONE, _QG2_IXL_D, _QG2_IXL_A, _QG2_IXL_IA, _QG2_IXL_IAI, _QG2_IXL_IAD, _QG2_IXL_IDA, _QG2_IXL_IDAX, _QG2_IXL_IXW, _QG2_IXL_IXL, _QG2_IXL_IDP, _QG2_IXL_IDPX, _QG2_IXL_IMM, _QG2_IXL_BCC, _QG2_IXL_DBCC, _QG2_IXL_CCR, _QG2_IXL_SR, _QG2_IXL_USP },
    { _QG2_IDP_NONE, _QG2_IDP_D, _QG2_IDP_A, _QG2_IDP_IA, _QG2_IDP_IAI, _QG2_IDP_IAD, _QG2_IDP_IDA, _QG2_IDP_IDAX, _QG2_IDP_IXW, _QG2_IDP_IXL, _QG2_IDP_IDP, _QG2_IDP_IDPX, _QG2_IDP_IMM, _QG2_IDP_BCC, _QG2_IDP_DBCC, _QG2_IDP_CCR, _QG2_IDP_SR, _QG2_IDP_USP },
    { _QG2_IDPX_NONE, _QG2_IDPX_D, _QG2_IDPX_A, _QG2_IDPX_IA, _QG2_IDPX_IAI, _QG2_IDPX_IAD, _QG2_IDPX_IDA, _QG2_IDPX_IDAX, _QG2_IDPX_IXW, _QG2_IDPX_IXL, _QG2_IDPX_IDP, _QG2_IDPX_IDPX, _QG2_IDPX_IMM, _QG2_IDPX_BCC, _QG2_IDPX_DBCC, _QG2_IDPX_CCR, _QG2_IDPX_SR, _QG2_IDPX_USP },
    { _QG2_IMM_NONE, _QG2_IMM_D, _QG2_IMM_A, _QG2_IMM_IA, _QG2_IMM_IAI, _QG2_IMM_IAD, _QG2_IMM_IDA, _QG2_IMM_IDAX, _QG2_IMM_IXW, _QG2_IMM_IXL, _QG2_IMM_IDP, _QG2_IMM_IDPX, _QG2_IMM_IMM, _QG2_IMM_BCC, _QG2_IMM_DBCC, _QG2_IMM_CCR, _QG2_IMM_SR, _QG2_IMM_USP },
    { _QG2_BCC_NONE, _QG2_BCC_D, _QG2_BCC_A, _QG2_BCC_IA, _QG2_BCC_IAI, _QG2_BCC_IAD, _QG2_BCC_IDA, _QG2_BCC_IDAX, _QG2_BCC_IXW, _QG2_BCC_IXL, _QG2_BCC_IDP, _QG2_BCC_IDPX, _QG2_BCC_IMM, _QG2_BCC_BCC, _QG2_BCC_DBCC, _QG2_BCC_CCR, _QG2_BCC_SR, _QG2_BCC_USP },
    { _QG2_DBCC_NONE, _QG2_DBCC_D, _QG2_DBCC_A, _QG2_DBCC_IA, _QG2_DBCC_IAI, _QG2_DBCC_IAD, _QG2_DBCC_IDA, _QG2_DBCC_IDAX, _QG2_DBCC_IXW, _QG2_DBCC_IXL, _QG2_DBCC_IDP, _QG2_DBCC_IDPX, _QG2_DBCC_IMM, _QG2_DBCC_BCC, _QG2_DBCC_DBCC, _QG2_DBCC_CCR, _QG2_DBCC_SR, _QG2_DBCC_USP },
    { _QG2_CCR_NONE, _QG2_CCR_D, _QG2_CCR_A, _QG2_CCR_IA, _QG2_CCR_IAI, _QG2_CCR_IAD, _QG2_CCR_IDA, _QG2_CCR_IDAX, _QG2_CCR_IXW, _QG2_CCR_IXL, _QG2_CCR_IDP, _QG2_CCR_IDPX, _QG2_CCR_IMM, _QG2_CCR_BCC, _QG2_CCR_DBCC, _QG2_CCR_CCR, _QG2_CCR_SR, _QG2_CCR_USP },
    { _QG2_SR_NONE, _QG2_SR_D, _QG2_SR_A, _QG2_SR_IA, _QG2_SR_IAI, _QG2_SR_IAD, _QG2_SR_IDA, _QG2_SR_IDAX, _QG2_SR_IXW, _QG2_SR_IXL, _QG2_SR_IDP, _QG2_SR_IDPX, _QG2_SR_IMM, _QG2_SR_BCC, _QG2_SR_DBCC, _QG2_SR_CCR, _QG2_SR_SR, _QG2_SR_USP },
    { _QG2_USP_NONE, _QG2_USP_D, _QG2_USP_A, _QG2_USP_IA, _QG2_USP_IAI, _QG2_USP_IAD, _QG2_USP_IDA, _QG2_USP_IDAX, _QG2_USP_IXW, _QG2_USP_IXL, _QG2_USP_IDP, _QG2_USP_IDPX, _QG2_USP_IMM, _QG2_USP_BCC, _QG2_USP_DBCC, _QG2_USP_CCR, _QG2_USP_SR, _QG2_USP_USP },
};


#ifdef QF_FUSED
#include "cpu30_qf.inc"
#endif
