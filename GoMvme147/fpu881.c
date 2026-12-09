//
//  fpu881.c (ex mc68881.c)
//  Mvme147
//
//  Created by Olivier De Smet on 12/01/2017. & Claude
//
//  MC68881/MC68882 floating point coprocessor
//
//  - the registers are kept in the exact 68881 extended format (FPX : 64 bits mantissa, 15 bits exponent),
//    independently of the host long double (a 64 bits double on arm64)
//  - exact (integer) emulation : FMOVE, FMOVEM, FMOVECR, FABS, FNEG, FTST, FCMP, FINT, FINTRZ, FGETEXP, FGETMAN,
//    FSCALE, FMOD, FREM, FADD, FSUB, FMUL, FDIV, FSGLMUL, FSGLDIV, FSQRT and all the conversions to and from
//    memory (B W L S D X P) : one rounding with the mode and precision of FPCR, extended exponent range,
//    denormals, exceptions INEX1 INEX2 DZ UNFL OVFL OPERR SNAN
//  - the transcendental functions use the host FPU in double precision (53 bits, double exponent range)
//  - exceptions : reported as on the real chip, pre-instruction (at the start of the next FPU instruction,
//    except FSAVE / FRESTORE), the stacked PC is the address of that instruction, FPIAR the faulting one
//  - FSAVE / FRESTORE : NULL, IDLE (with the pending exception, BIU flags bit 27) and BUSY frames (an FSAVE
//    that immediately follows a long operation, as the real chip still computes it)
//  - not done : mid-instruction exceptions
//
//  Compile this file with strict floating point semantics (clang : -ffp-model=strict), otherwise the compiler
//  may move or fold the host operations around fetestexcept().
//

#include <stdio.h>
#include <string.h>

#include "system.h"
#include "mem30.h"

#include <math.h>
#include <float.h>

#include <fenv.h>

#pragma STDC FENV_ACCESS ON

// #define DEBUG_881                 // trace of every result
// #define DEBUG_881_EXC             // trace of the exceptions (pending, taken)

// #define DEBUG_DESASS_SR           // to keep desassOne on FSAVE/RESTORE
// #define DEBUG_DESASS_FMOVEM       // to keep desassOne
// #define DEBUG_DESASS_FMOVECR      // to keep desassOne


//#define DEBUG_FMOVEM        // to get desassOne
//#define DEBUG_FMOVEMF     // to get all regs moved

// #define MC68882                  // default model if the configuration has no FPU line
                                    // (System.is68882, FPU 68881|68882 line of the configuration file)

#ifndef MC68881_TRAPS
#define MC68881_TRAPS 1             // 0 : the exceptions are reported in FPSR, but never trapped (to test)
#endif
#ifndef MC68881_INEX_TRAP
#define MC68881_INEX_TRAP 1         // 0 : INEX1/INEX2 are reported in FPSR, but never trapped even if enabled in FPCR
#endif

static MC68881 *fpu;

//     ".L ", ".S ", ".X ", ".P ", ".W ", ".D ", ".B ", ".P{Dn} "
static WORD __conv_cycles[] = {        // read/write cycle already counted
       27,   19,     23,   837,     27,   25,    27,     837
};

// 68030 memory accesses: direct calls (inlined fast path, see mem30.h)
#define putData put30
#define getData get30

static void __op_fmove2(const OP *ope);

typedef unsigned __int128 U128;

//
// exceptions of the current operation, same bit order as the FPSR exception status byte (FPSR bits 15-8)
//
enum {
    XF_INEX1 = 0x01,
    XF_INEX2 = 0x02,
    XF_DZ    = 0x04,
    XF_UNFL  = 0x08,
    XF_OVFL  = 0x10,
    XF_OPERR = 0x20,
    XF_SNAN  = 0x40,
    XF_BSUN  = 0x80
};
static int xf;

// FP register numbers (or lists) of the current FPU instruction, taken from the decoded
// extension word (opf): the instruction EA (ope->eas / ope->ead) is never modified
#define FP_REGS     (System.Cpu.opf->regs)   // source FPm, FMOVEM/FMOVE CR list to <ea>, FMOVECR offset
#define FP_REGD     (System.Cpu.opf->regd)   // destination FPn, FMOVEM/FMOVE CR list from <ea>

static FPX g_src;                   // source operand read from <ea> by Fpu_read_ea()
static int g_read_xf;               // exceptions of the <ea> conversion (INEX1 for a packed decimal source)
static FPX g_dst;                   // value to write to <ea> by Fpu_write_ea() (FMOVE FPn,<ea>)
static int g_abort;                 // the instruction is aborted : pre-instruction exception taken

//
// FPX helpers
//
#define FPX_EXP(x)      ((x).se & 0x7FFF)
#define FPX_SIGN(x)     (((x).se >> 15) & 1)
#define M_INT           0x8000000000000000ULL       // explicit integer bit
#define M_QUIET         0x4000000000000000ULL       // quiet bit of a NaN

static const FPX FPX_DEFNAN = { 0xFFFFFFFFFFFFFFFFULL, 0x7FFF };   // default NaN of the 68881

static inline FPX fpx_make(int s, int bexp, QWORD m) {
    FPX r;
    r.m = m;
    r.se = (WORD)((s << 15) | (bexp & 0x7FFF));
    return r;
}
static inline FPX fpx_zero(int s)                   { return fpx_make(s, 0, 0); }
static inline FPX fpx_inf(int s)                    { return fpx_make(s, 0x7FFF, M_INT); }
static inline bool fpx_isnan(FPX x)                 { return FPX_EXP(x) == 0x7FFF && (x.m << 1) != 0; }
static inline bool fpx_isinf(FPX x)                 { return FPX_EXP(x) == 0x7FFF && (x.m << 1) == 0; }
static inline bool fpx_issnan(FPX x)                { return fpx_isnan(x) && !(x.m & M_QUIET); }
static inline bool fpx_iszero(FPX x)                { return FPX_EXP(x) != 0x7FFF && x.m == 0; }
static inline FPX fpx_quiet(FPX x)                  { x.m |= M_QUIET; return x; }

// finite value (not inf, not NaN) : value = (-1)^s * m * 2^e  (e is the exponent of the mantissa lsb)
static inline void fpx_unpack(FPX x, int *s, QWORD *m, int *e) {
    int be = FPX_EXP(x);
    *s = FPX_SIGN(x);
    *m = x.m;
    *e = be - 16383 - 63;                           // 68881: biased exponent 0 is 2^-16383 for every mantissa
                                                    // (denormal if the integer bit is 0; with the integer bit set it is a
                                                    // normalized number, the smallest one). Not the x87 convention (-16382).
}

static inline int msb128(U128 v) {                  // v != 0
    QWORD hi = (QWORD)(v >> 64);
    if (hi)
        return 127 - __builtin_clzll(hi);
    return 63 - __builtin_clzll((QWORD)v);
}

static inline int rmode(void) {                     // 0 : to nearest, 1 : to zero, 2 : to minus inf, 3 : to plus inf
    return fpu->FPCR.MC.rnd;
}

//
// m >> sh rounded with the mode (s is the sign of the value), *inex if bits are lost
//
static U128 shift_round(U128 m, int sh, int s, int mode, bool *inex) {
    U128 kept;
    bool guard, sticky;
    if (sh <= 0) {
        *inex = false;
        return m << (-sh);                          // the caller makes sure that nothing is lost
    }
    if (sh > 128) {
        kept = 0; guard = false; sticky = (m != 0);
    } else if (sh == 128) {
        kept = 0; guard = (m >> 127) & 1; sticky = (m << 1) != 0;
    } else {
        kept = m >> sh;
        guard = (m >> (sh - 1)) & 1;
        sticky = (sh > 1) ? ((m & ((((U128)1) << (sh - 1)) - 1)) != 0) : false;
    }
    *inex = guard || sticky;
    bool up = false;
    switch (mode) {
        case 0: up = guard && (sticky || (kept & 1)); break;
        case 1: up = false; break;
        case 2: up = s && *inex; break;
        case 3: up = !s && *inex; break;
    }
    return kept + (up ? 1 : 0);
}

//
// round (-1)^s * m * 2^e to p bits of mantissa (p <= 64), the exponent of the leading bit being in [emin, emax]
// (denormals under emin). Sets the exceptions in xf (INEX2, UNFL, OVFL).
// returns : 0 zero, 1 finite (*rm = mantissa with the leading bit at p-1 if normal, *rE = exponent of bit p-1), 2 infinity
//
enum { R_ZERO, R_FIN, R_INF };
static int round_unp(int s, U128 m, int e, int p, int emin, int emax, int mode, QWORD *rm, int *rE) {
    if (m == 0) {
        *rm = 0; *rE = emin;
        return R_ZERO;
    }
    int E = e + msb128(m);                          // exponent of the leading bit
    bool tiny = E < emin;
    int lsb = (tiny ? emin : E) - (p - 1);          // exponent of the lsb of the result
    bool inex;
    U128 k = shift_round(m, lsb - e, s, mode, &inex);
    if (k >> p) {                                   // carry out of the rounding : k == 2^p
        k >>= 1;
        lsb++;
    }
    if (inex)
        xf |= XF_INEX2;
    if (tiny)
        xf |= XF_UNFL;                              // 68881 : too small to be a normalized number (AE.UNFL needs INEX2 too)
    if (k == 0) {
        *rm = 0; *rE = emin;
        return R_ZERO;
    }
    int Elead = lsb + (p - 1);
    if (Elead > emax) {                             // overflow
        xf |= XF_OVFL | XF_INEX2;
        if ((mode == 0) || (mode == 2 && s) || (mode == 3 && !s)) {
            *rm = 0; *rE = 0;
            return R_INF;
        }
        *rm = (p == 64) ? ~0ULL : ((1ULL << p) - 1);   // largest finite number
        *rE = emax;
        return R_FIN;
    }
    *rm = (QWORD)k;
    *rE = Elead;
    return R_FIN;
}

//
// (-1)^s * m * 2^e to FPX, mantissa rounded to p bits (64 : extended, 24/53 : precision control), extended exponent range
//
static FPX fpx_pack(int s, U128 m, int e, int p, int mode) {
    QWORD rm;
    int E;
    int c = round_unp(s, m, e, p, -16383, 16383, mode, &rm, &E);  // emin -16383: biased 0 with the integer bit set
    if (c == R_ZERO)
        return fpx_zero(s);
    if (c == R_INF)
        return fpx_inf(s);
    QWORD m64 = rm << (64 - p);
    if (!(m64 & M_INT))                             // denormal (E == emin)
        return fpx_make(s, 0, m64);
    return fpx_make(s, E + 16383, m64);
}

// normalized copy of a finite value (unnormalized numbers are normalized, denormals stay denormals)
static FPX fpx_norm(FPX x) {
    int s, e;
    QWORD m;
    if (fpx_isnan(x) || fpx_isinf(x))
        return x;
    fpx_unpack(x, &s, &m, &e);
    int sv = xf;
    FPX r = fpx_pack(s, m, e, 64, 0);
    xf = sv | (xf & XF_UNFL);                       // exact : only UNFL (denormal result) can be reported
    return r;
}

// rounding precision of FPCR (single or double mantissa, extended exponent range)
static FPX fpx_prec(FPX x) {
    int pr = fpu->FPCR.MC.prec;
    if ((pr != 1 && pr != 2) || fpx_isnan(x) || fpx_isinf(x) || fpx_iszero(x))
        return x;
    int s, e;
    QWORD m;
    fpx_unpack(x, &s, &m, &e);
    return fpx_pack(s, m, e, (pr == 1) ? 24 : 53, rmode());
}

//
// conversions with the host formats (bits) : single, double
//
static FPX double_to_fpx(double d) {                // exact
    QWORD b;
    memcpy(&b, &d, 8);
    int s = (int)(b >> 63);
    int be = (int)((b >> 52) & 0x7FF);
    QWORD f = b & 0x000FFFFFFFFFFFFFULL;
    if (be == 0x7FF) {
        if (f == 0)
            return fpx_inf(s);
        return fpx_make(s, 0x7FFF, M_INT | (f << 11));
    }
    if (be == 0) {
        if (f == 0)
            return fpx_zero(s);
        int sv = xf;
        FPX r = fpx_pack(s, f, -1074, 64, 0);       // double denormal : normal number in extended
        xf = sv;
        return r;
    }
    return fpx_make(s, be - 1023 + 16383, M_INT | (f << 11));
}

static FPX single_to_fpx(DWORD b) {                 // exact
    int s = (int)(b >> 31);
    int be = (int)((b >> 23) & 0xFF);
    QWORD f = b & 0x007FFFFF;
    if (be == 0xFF) {
        if (f == 0)
            return fpx_inf(s);
        return fpx_make(s, 0x7FFF, M_INT | (f << 40));
    }
    if (be == 0) {
        if (f == 0)
            return fpx_zero(s);
        int sv = xf;
        FPX r = fpx_pack(s, f, -149, 64, 0);
        xf = sv;
        return r;
    }
    return fpx_make(s, be - 127 + 16383, M_INT | (f << 40));
}

// FPX to an IEEE format (p bits of mantissa with the hidden bit, ebits of exponent), rounded with the mode,
// exceptions in xf. A signalling NaN is quieted (SNAN).
static QWORD fpx_to_ieee(FPX x, int p, int ebits, int mode) {
    const int bias = (1 << (ebits - 1)) - 1;
    const int fbits = p - 1;
    const QWORD fmask = (1ULL << fbits) - 1;
    const QWORD sbit = 1ULL << (fbits + ebits);
    const QWORD einf = ((1ULL << ebits) - 1) << fbits;
    int s = FPX_SIGN(x);
    if (fpx_isnan(x)) {
        if (fpx_issnan(x))
            xf |= XF_SNAN;
        QWORD f = ((x.m << 1) >> (64 - fbits)) | (1ULL << (fbits - 1));    // quiet NaN, upper fraction bits kept
        return (s ? sbit : 0) | einf | f;
    }
    if (fpx_isinf(x))
        return (s ? sbit : 0) | einf;
    int e;
    QWORD m, rm;
    int E;
    fpx_unpack(x, &s, &m, &e);
    int c = round_unp(s, m, e, p, 1 - bias, bias, mode, &rm, &E);
    if (c == R_ZERO)
        return s ? sbit : 0;
    if (c == R_INF)
        return (s ? sbit : 0) | einf;
    if (!(rm >> fbits))                             // denormal
        return (s ? sbit : 0) | rm;
    return (s ? sbit : 0) | ((QWORD)(E + bias) << fbits) | (rm & fmask);
}

// approximate value for the host (operands of the host operations, R[] copy) : no exception
static double fpx_to_double_q(FPX x) {
    int sv = xf;
    QWORD b = fpx_to_ieee(x, 53, 11, 0);
    xf = sv;
    double d;
    memcpy(&d, &b, 8);
    return d;
}

// integer conversion : rounded with the mode, OPERR and saturation if out of [lo, hi], or NaN, or infinity
static SQWORD fpx_to_int(FPX a, SQWORD lo, SQWORD hi, int mode) {
    if (fpx_isnan(a) || fpx_isinf(a)) {
        xf |= XF_OPERR;
        if (fpx_issnan(a))
            xf |= XF_SNAN;
        return FPX_SIGN(a) ? lo : hi;
    }
    int s, e;
    QWORD m;
    fpx_unpack(a, &s, &m, &e);
    if (m == 0)
        return 0;
    if (e >= 0) {                                   // >= 2^63 : out of range anyway
        xf |= XF_OPERR;
        return s ? lo : hi;
    }
    bool inex;
    U128 k = shift_round(m, -e, s, mode, &inex);
    if (inex)
        xf |= XF_INEX2;
    if (!s) {
        if (k > (U128)hi) {
            xf |= XF_OPERR;
            return hi;
        }
        return (SQWORD)k;
    }
    if (k > (U128)(-(lo))) {
        xf |= XF_OPERR;
        return lo;
    }
    return -(SQWORD)k;
}

static FPX int_to_fpx(SQWORD v) {                   // exact
    int s = v < 0;
    QWORD m = s ? (QWORD)(-(v + 1)) + 1 : (QWORD)v;
    return fpx_pack(s, m, 0, 64, 0);
}

// comparison of two values that are not NaN : -1, 0, 1 (+0 == -0)
static int fpx_cmp(FPX a, FPX b) {
    int sa = FPX_SIGN(a), sb = FPX_SIGN(b);
    bool za = fpx_iszero(a), zb = fpx_iszero(b);
    if (za && zb)
        return 0;
    if (za)
        return sb ? 1 : -1;
    if (zb)
        return sa ? -1 : 1;
    if (sa != sb)
        return sa ? -1 : 1;
    // same sign : compare the magnitudes (exponent of the leading bit, then normalized mantissa)
    int ea, eb;
    QWORD ma, mb;
    if (fpx_isinf(a)) { ea = 0x10000; ma = 0; } else { int s; fpx_unpack(a, &s, &ma, &ea); int n = msb128(ma); ea += n; ma <<= (63 - n); }
    if (fpx_isinf(b)) { eb = 0x10000; mb = 0; } else { int s; fpx_unpack(b, &s, &mb, &eb); int n = msb128(mb); eb += n; mb <<= (63 - n); }
    int c = (ea != eb) ? ((ea < eb) ? -1 : 1) : ((ma != mb) ? ((ma < mb) ? -1 : 1) : 0);
    return sa ? -c : c;
}

//
// operation frame
//
//
// pre-instruction exception : an enabled exception of an operation is reported when the next FPU instruction
// (arithmetic, FMOVE out, FBcc, FScc, FDBcc, FTRAPcc ; not FMOVE(M) control/FMOVEM/FSAVE/FRESTORE) starts.
// The instruction is not executed, the stacked PC is its address, after the handler (FSAVE, set bit 27 of the
// BIU flags, FRESTORE, RTE) it is executed again.
//
static int pre_exc(void) {
    if (!fpu->pending)
        return 0;
    fpu->vector = fpu->pending;
    fpu->taken = fpu->pending;
    fpu->pending = 0;
    System.Cpu.vector = (BYTE)fpu->vector;
    System.Cpu.PC = System.Cpu.savedPC;             // the instruction will be restarted
    g_abort = 1;
#ifdef DEBUG_881_EXC
    fprintf(stderr, "%08X: FPU pre-instruction exception, vector %d (FPCR %08X FPSR %08X FPIAR %08X)\n",
            System.Cpu.savedPC, fpu->vector, fpu->FPCR.l, fpu->FPSR.l, fpu->FPIAR.l);
#endif
    return 1;
}

static int op_begin(void) {                         // start of an arithmetic operation, 1 : aborted
    if (g_abort || pre_exc()) {
        if (System.Cpu.opf->ea != 3)                 // FMOVE out : Fpu_write_ea() must also be aborted
            g_abort = 0;
        return 1;
    }
    fpu->taken = 0;
    fpu->justreset = false; fpu->busy_reg = -1;
    xf = (System.Cpu.opf->ea == 2) ? g_read_xf : 0;  // exceptions of the source conversion (Fpu_read_ea)
    g_read_xf = 0;
    fpu->FPIAR.l = System.Cpu.savedPC;              // address of the floating point instruction
    return 0;
}

// start of a non arithmetic instruction (FMOVE(M) control, FMOVEM.X, FBcc, FScc, FDBcc, FTRAPcc), 1 : aborted
static int insn_begin(void) {
    if (pre_exc())
        return 1;
    g_abort = 0;
    fpu->taken = 0;
    fpu->justreset = false;
    fpu->busy_reg = -1;
    return 0;
}

static void op_end(void) {                          // FPSR exception status, accrued exceptions, trap
    fpu->FPSR.l = (fpu->FPSR.l & 0xFFFF00FF) | ((DWORD)(xf & 0xFF) << 8);
    DWORD ae = 0;
    if (xf & (XF_BSUN | XF_SNAN | XF_OPERR))
        ae |= 0x80;                                 // IOP
    if (xf & XF_OVFL)
        ae |= 0x40;                                 // OVFL
    if ((xf & XF_UNFL) && (xf & XF_INEX2))
        ae |= 0x20;                                 // UNFL
    if (xf & XF_DZ)
        ae |= 0x10;                                 // DZ
    if (xf & (XF_INEX1 | XF_INEX2 | XF_OVFL))
        ae |= 0x08;                                 // INEX
    fpu->FPSR.l |= ae;

    int en = (fpu->FPCR.l >> 8) & xf;               // enabled exceptions that occurred
#if !MC68881_INEX_TRAP
    en &= ~(XF_INEX1 | XF_INEX2);
#endif
#if !MC68881_TRAPS
    if (en)
        fprintf(stderr, "%08X: FPU exception %02X not trapped (FPCR %08X FPSR %08X)\n", System.Cpu.savedPC, en,
                fpu->FPCR.l, fpu->FPSR.l);
    en = 0;
#endif
    if (en) {                                       // priority : BSUN, SNAN, OPERR, OVFL, UNFL, DZ, INEX
        BYTE v;
        if (en & XF_BSUN)       v = 48;
        else if (en & XF_SNAN)  v = 54;
        else if (en & XF_OPERR) v = 52;
        else if (en & XF_OVFL)  v = 53;
        else if (en & XF_UNFL)  v = 51;
        else if (en & XF_DZ)    v = 50;
        else                    v = 49;
        fpu->pending = v;                           // reported at the start of the next FPU instruction
#ifdef DEBUG_881_EXC
        fprintf(stderr, "%08X: FPU exception, vector %d pending (FPCR %08X FPSR %08X)\n", System.Cpu.savedPC, v,
                fpu->FPCR.l, fpu->FPSR.l);
#endif
    }
}

static void set_cc(FPX r) {                         // condition codes N Z I NAN
    DWORD cc = 0;
    if (fpx_isnan(r))
        cc |= 1;
    else if (fpx_isinf(r))
        cc |= 2;
    else if (fpx_iszero(r))
        cc |= 4;
    if (FPX_SIGN(r))
        cc |= 8;                                    // negative, -0 and negative NaN included
    fpu->FPSR.l = (fpu->FPSR.l & 0xF0FFFFFF) | (cc << 24);
}

static void set_quotient(int sign, QWORD q) {
    fpu->FPSR.l = (fpu->FPSR.l & 0xFF00FFFF) | ((DWORD)(((sign & 1) << 7) | (q & 0x7F)) << 16);
}

static void set_reg(int n, FPX x) {
    fpu->X[n] = x;
    fpu->R[n] = (long double)fpx_to_double_q(x);
}

static void store_result(const OP *ope, FPX r) {          // result of an operation to FPn (precision control, CC)
    r = fpx_prec(r);
    set_reg(FP_REGD, r);
    set_cc(r);
    switch (System.Cpu.lastFop & 0x7F) {            // long operations : the real chip may still be busy
        case 0x00: case 0x18: case 0x1A:            // FMOVE FABS FNEG are fast
        case 0x40: case 0x44: case 0x58: case 0x5A: case 0x5C: case 0x5E:
            fpu->busy_reg = -1;
            break;
        default:
            fpu->busy_reg = FP_REGD;
            fpu->busy_pc  = System.Cpu.PC;
            fpu->busy_val = r;
            break;
    }
#ifdef DEBUG_881
    fprintf(stderr, "%08X: %04X FP%d <- %04X %016llX (%g) xf %02X FPCR %08X\n", System.Cpu.savedPC, System.Cpu.lastFop,
            FP_REGD, r.se, (unsigned long long)r.m, (double)fpu->R[FP_REGD], xf, fpu->FPCR.l);
#endif
}

// source operand : FPm (register to register) or the value read from <ea>
static FPX src_op(void) {
    return (System.Cpu.opf->ea == 1) ? fpu->X[System.Cpu.opf->regs] : g_src;
}

// NaN operands : true if the result is a NaN (in *r). If both are NaN, the destination one is used.
static bool nan_mono(FPX a, FPX *r) {
    if (!fpx_isnan(a))
        return false;
    if (fpx_issnan(a))
        xf |= XF_SNAN;
    *r = fpx_quiet(a);
    return true;
}
static bool nan_dyad(FPX d, FPX s, FPX *r) {
    bool dn = fpx_isnan(d), sn = fpx_isnan(s);
    if (!dn && !sn)
        return false;
    if ((dn && fpx_issnan(d)) || (sn && fpx_issnan(s)))
        xf |= XF_SNAN;
    *r = fpx_quiet(dn ? d : s);
    return true;
}

//
// host FPU : rounding mode of FPCR, exceptions mapped to the 68881 ones
//
static void host_begin(void) {
    static const int modes[4] = { FE_TONEAREST, FE_TOWARDZERO, FE_DOWNWARD, FE_UPWARD };
    fesetround(modes[rmode()]);
    feclearexcept(FE_ALL_EXCEPT);
}
static void host_end(void) {
    int f = fetestexcept(FE_ALL_EXCEPT);
    fesetround(FE_TONEAREST);
    if (f & FE_INVALID)   xf |= XF_OPERR;
    if (f & FE_DIVBYZERO) xf |= XF_DZ;
    if (f & FE_OVERFLOW)  xf |= XF_OVFL;
    if (f & FE_UNDERFLOW) xf |= XF_UNFL;
    if (f & FE_INEXACT)   xf |= XF_INEX2;
}
static FPX host_result(double r) {                  // a NaN made by the host (invalid operation) is the default NaN
    return isnan(r) ? FPX_DEFNAN : double_to_fpx(r);
}

typedef double (*host1_f)(double);

static void mono_host(const OP *ope, host1_f f) {         // monadic operation done by the host
    if (op_begin()) return;
    FPX a = src_op(), r;
    if (!nan_mono(a, &r)) {
        volatile double x = fpx_to_double_q(a);
        host_begin();
        volatile double y = f(x);
        host_end();
        r = host_result(y);
    }
    store_result(ope, r);
    op_end();
}

static double h_tentox(double a)        { return pow(10.0, a); }

//
// operations
//
static void __op_fmove1(const OP *ope) {          // FMOVE <ea>,FPn  FMOVE FPm,FPn
    if (op_begin()) return;
    FPX a = src_op(), r;
    if (!nan_mono(a, &r))
        r = fpx_norm(a);
    store_result(ope, r);
    op_end();
}
static void __op_ftest(const OP *ope) {           // no write
    if (op_begin()) return;
    FPX a = src_op(), r;
    if (!nan_mono(a, &r))
        r = fpx_norm(a);
    set_cc(r);
    op_end();
}
static void __op_fabs(const OP *ope) {
    if (op_begin()) return;
    FPX a = src_op(), r;
    if (!nan_mono(a, &r)) {
        r = fpx_norm(a);
        r.se &= 0x7FFF;
    }
    store_result(ope, r);
    op_end();
}
static void __op_fneg(const OP *ope) {
    if (op_begin()) return;
    FPX a = src_op(), r;
    if (!nan_mono(a, &r)) {
        r = fpx_norm(a);
        r.se ^= 0x8000;
    }
    store_result(ope, r);
    op_end();
}
static void fint_common(const OP *ope, int mode) {        // FINT (mode of FPCR), FINTRZ (to zero)
    if (op_begin()) return;
    FPX a = src_op(), r;
    if (!nan_mono(a, &r)) {
        if (fpx_isinf(a) || fpx_iszero(a)) {
            r = a;
        } else {
            int s, e;
            QWORD m;
            fpx_unpack(a, &s, &m, &e);
            if (e >= 0) {                           // already an integer
                r = fpx_norm(a);
            } else {
                bool inex;
                U128 k = shift_round(m, -e, s, mode, &inex);
                if (inex)
                    xf |= XF_INEX2;
                r = fpx_pack(s, k, 0, 64, mode);    // a zero result keeps the sign
            }
        }
    }
    store_result(ope, r);
    op_end();
}
static void __op_fint(const OP *ope)   { fint_common(ope, rmode()); }
static void __op_fintrz(const OP *ope) { fint_common(ope, 1); }

static void __op_fgetexp(const OP *ope) {
    if (op_begin()) return;
    FPX a = src_op(), r;
    if (!nan_mono(a, &r)) {
        if (fpx_isinf(a)) {
            xf |= XF_OPERR;
            r = FPX_DEFNAN;
        } else if (fpx_iszero(a)) {
            r = a;
        } else {
            int s, e;
            QWORD m;
            fpx_unpack(a, &s, &m, &e);
            r = int_to_fpx(e + msb128(m));          // unbiased exponent of the leading bit
        }
    }
    store_result(ope, r);
    op_end();
}
static void __op_fgetman(const OP *ope) {
    if (op_begin()) return;
    FPX a = src_op(), r;
    if (!nan_mono(a, &r)) {
        if (fpx_isinf(a)) {
            xf |= XF_OPERR;
            r = FPX_DEFNAN;
        } else if (fpx_iszero(a)) {
            r = a;
        } else {
            int s, e;
            QWORD m;
            fpx_unpack(a, &s, &m, &e);
            m <<= (63 - msb128(m));
            r = fpx_make(s, 0x3FFF, m);             // mantissa in [1, 2[
        }
    }
    store_result(ope, r);
    op_end();
}

static void __op_fsinh(const OP *ope)   { mono_host(ope, sinh); }
static void __op_flognp1(const OP *ope) { mono_host(ope, log1p); }
static void __op_fetoxm1(const OP *ope) { mono_host(ope, expm1); }
static void __op_ftanh(const OP *ope)   { mono_host(ope, tanh); }
static void __op_fatan(const OP *ope)   { mono_host(ope, atan); }
static void __op_fasin(const OP *ope)   { mono_host(ope, asin); }
static void __op_fatanh(const OP *ope)  { mono_host(ope, atanh); }
static void __op_fsin(const OP *ope)    { mono_host(ope, sin); }
static void __op_ftan(const OP *ope)    { mono_host(ope, tan); }
static void __op_fetox(const OP *ope)   { mono_host(ope, exp); }
static void __op_ftwotox(const OP *ope) { mono_host(ope, exp2); }
static void __op_ftentox(const OP *ope) { mono_host(ope, h_tentox); }
static void __op_flogn(const OP *ope)   { mono_host(ope, log); }      // log(0) : -inf DZ, log(<0) : NaN OPERR
static void __op_flog10(const OP *ope)  { mono_host(ope, log10); }
static void __op_flog2(const OP *ope)   { mono_host(ope, log2); }
static void __op_fcosh(const OP *ope)   { mono_host(ope, cosh); }     // cosh(inf) = +inf, no exception
static void __op_facos(const OP *ope)   { mono_host(ope, acos); }
static void __op_fcos(const OP *ope)    { mono_host(ope, cos); }

static void __op_fsincos(const OP *ope) {         // FSINCOS <ea>,FPc:FPs : sine to FPs (bits 9-7), cosine to FPc (opmode bits 2-0)
    if (op_begin()) return;
    int c = System.Cpu.lastFop & 7;
    FPX a = src_op(), rs, rc;
    if (nan_mono(a, &rs)) {
        rc = rs;
    } else {
        volatile double x = fpx_to_double_q(a);
        host_begin();
        volatile double ys = sin(x);
        volatile double yc = cos(x);
        host_end();
        rs = host_result(ys);
        rc = host_result(yc);
    }
    rc = fpx_prec(rc);
    set_reg(c, rc);
    store_result(ope, rs);                  // written last : FPs wins if FPs == FPc, CC from the sine
    op_end();
}

//
// FADD FSUB FMUL FDIV FSGLMUL FSGLDIV : done exactly with integers (the whole extended exponent range,
// a 64 bit mantissa, one rounding to the precision of FPCR) : the host double can not do it
// (values out of the double range, 64 bit mantissas)
//
static int prec_bits(void) {                        // rounding precision of FPCR
    int pr = fpu->FPCR.MC.prec;
    return (pr == 1) ? 24 : (pr == 2) ? 53 : 64;
}

static FPX fpx_add(FPX d, FPX s, int p) {           // d + s (no NaN)
    int sd = FPX_SIGN(d), ss = FPX_SIGN(s);
    if (fpx_isinf(d) || fpx_isinf(s)) {
        if (fpx_isinf(d) && fpx_isinf(s) && sd != ss) {
            xf |= XF_OPERR;                         // inf - inf
            return FPX_DEFNAN;
        }
        return fpx_isinf(d) ? fpx_inf(sd) : fpx_inf(ss);
    }
    if (fpx_iszero(d) && fpx_iszero(s))
        return fpx_zero((sd == ss) ? sd : (rmode() == 2));
    int ed, es;
    QWORD md, ms;
    fpx_unpack(d, &sd, &md, &ed);
    fpx_unpack(s, &ss, &ms, &es);
    if (md == 0) { md = ms; ed = es; sd = ss; ms = 0; es = ed; }       // zero + x : x (rounded to p)
    if (ms == 0)
        return fpx_pack(sd, md, ed, p, rmode());
    // a : the operand of the largest exponent
    int sa = sd, ea = ed, sb = ss, eb = es;
    QWORD ma = md, mb = ms;
    if (es > ed) { sa = ss; ea = es; ma = ms; sb = sd; eb = ed; mb = md; }
    U128 A = (U128)ma << 62, B = (U128)mb << 62;   // 126 bits, room for the carry
    int sh = ea - eb;
    if (sh > 0) {
        if (sh >= 126) {
            B = 1;                                  // only a sticky bit (B != 0)
        } else {
            bool st = (B & ((((U128)1) << sh) - 1)) != 0;
            B = (B >> sh) | (st ? 1 : 0);
        }
    }
    int e = ea - 62, sr;
    U128 R;
    if (sa == sb) {
        R = A + B; sr = sa;
    } else if (A >= B) {
        R = A - B; sr = sa;
    } else {
        R = B - A; sr = sb;
    }
    if (R == 0)
        return fpx_zero(rmode() == 2);              // x + (-x) : +0, -0 when rounding to minus infinity
    return fpx_pack(sr, R, e, p, rmode());
}

static FPX fpx_mul(FPX d, FPX s, int p) {           // d * s (no NaN)
    int sg = FPX_SIGN(d) ^ FPX_SIGN(s);
    if (fpx_isinf(d) || fpx_isinf(s)) {
        if (fpx_iszero(d) || fpx_iszero(s)) {
            xf |= XF_OPERR;                         // inf * 0
            return FPX_DEFNAN;
        }
        return fpx_inf(sg);
    }
    if (fpx_iszero(d) || fpx_iszero(s))
        return fpx_zero(sg);
    int s1, s2, e1, e2;
    QWORD m1, m2;
    fpx_unpack(d, &s1, &m1, &e1);
    fpx_unpack(s, &s2, &m2, &e2);
    return fpx_pack(sg, (U128)m1 * m2, e1 + e2, p, rmode());           // exact product, one rounding
}

static FPX fpx_div(FPX d, FPX s, int p) {           // d / s (no NaN)
    int sg = FPX_SIGN(d) ^ FPX_SIGN(s);
    if (fpx_isinf(d)) {
        if (fpx_isinf(s)) {
            xf |= XF_OPERR;                         // inf / inf
            return FPX_DEFNAN;
        }
        return fpx_inf(sg);
    }
    if (fpx_isinf(s))
        return fpx_zero(sg);
    if (fpx_iszero(s)) {
        if (fpx_iszero(d)) {
            xf |= XF_OPERR;                         // 0 / 0
            return FPX_DEFNAN;
        }
        xf |= XF_DZ;                                // x / 0
        return fpx_inf(sg);
    }
    if (fpx_iszero(d))
        return fpx_zero(sg);
    int s1, s2, e1, e2;
    QWORD m1, m2;
    fpx_unpack(d, &s1, &m1, &e1);
    fpx_unpack(s, &s2, &m2, &e2);
    int n1 = __builtin_clzll(m1), n2 = __builtin_clzll(m2);           // normalize (denormals, unnormals)
    m1 <<= n1; e1 -= n1;
    m2 <<= n2; e2 -= n2;
    U128 num = (U128)m1 << 64;
    U128 q = num / m2;                              // 64 or 65 bits
    U128 r = (num % m2) << 2;                       // 2 more quotient bits (r < 2^66)
    q = (q << 2) | (r / m2);
    bool rem = (r % m2) != 0;
    q = (q << 1) | (rem ? 1 : 0);                   // sticky bit
    return fpx_pack(sg, q, e1 - 64 - 2 - e2 - 1, p, rmode());
}

static FPX fpx_sqrt(FPX a, int p) {                 // exact square root, one rounding (no NaN)
    if (fpx_iszero(a))
        return a;                                   // sqrt(-0) = -0
    if (FPX_SIGN(a)) {
        xf |= XF_OPERR;                             // sqrt(negative), sqrt(-inf)
        return FPX_DEFNAN;
    }
    if (fpx_isinf(a))
        return a;
    int s, e;
    QWORD m;
    fpx_unpack(a, &s, &m, &e);
    int n = __builtin_clzll(m);
    m <<= n; e -= n;                                // m in [2^63, 2^64)
    U128 v = (U128)m << 64;                         // value = v * 2^(e-64)
    int ev = e - 64;
    if (ev & 1) { v >>= 1; ev++; }                  // even exponent (the lost bit is 0 : m << 64)
    // integer square root of v (< 2^128) : r < 2^64
    U128 r = 0, rem = 0;
    for (int i = 126; i >= -4; i -= 2) {            // bit by bit, 2 more bits (66) for the rounding
        rem = (rem << 2) | ((i >= 0) ? ((v >> i) & 3) : 0);
        U128 t = (r << 2) | 1;
        r <<= 1;
        if (rem >= t) { rem -= t; r |= 1; }
    }
    r = (r << 1) | (rem != 0 ? 1 : 0);              // sticky bit
    return fpx_pack(0, r, ev / 2 - 3, p, rmode());
}
static void __op_fsqrt(const OP *ope) {
    if (op_begin()) return;
    FPX a = src_op(), r;
    if (!nan_mono(a, &r))
        r = fpx_sqrt(a, prec_bits());
    store_result(ope, r);
    op_end();
}

typedef FPX (*exact2_f)(FPX, FPX, int);
static void dyad_exact(const OP *ope, exact2_f f, int prec24) {   // FPn = f(FPn, src)
    if (op_begin()) return;
    FPX s = src_op(), d = fpu->X[FP_REGD], r;
    if (!nan_dyad(d, s, &r))
        r = f(d, s, prec24 ? 24 : prec_bits());
    if (prec24) {                                   // FSGLMUL FSGLDIV : no rounding to the FPCR precision
        int pr = fpu->FPCR.MC.prec;
        fpu->FPCR.MC.prec = 0;
        store_result(ope, r);
        fpu->FPCR.MC.prec = pr;
    } else {
        store_result(ope, r);
    }
    op_end();
}
static FPX fpx_sub(FPX d, FPX s, int p) { s.se ^= 0x8000; return fpx_add(d, s, p); }

static void __op_fadd(const OP *ope)    { dyad_exact(ope, fpx_add, 0); }
static void __op_fsub(const OP *ope)    { dyad_exact(ope, fpx_sub, 0); }
static void __op_fmul(const OP *ope)    { dyad_exact(ope, fpx_mul, 0); }
static void __op_fdiv(const OP *ope)    { dyad_exact(ope, fpx_div, 0); }
static void __op_fsglmul(const OP *ope) { dyad_exact(ope, fpx_mul, 1); }
static void __op_fsgldiv(const OP *ope) { dyad_exact(ope, fpx_div, 1); }

static void __op_fcmp(const OP *ope) {            // CC of FPn - src, no write
    if (op_begin()) return;
    FPX s = src_op(), d = fpu->X[FP_REGD], r;
    if (nan_dyad(d, s, &r)) {
        set_cc(r);
    } else {
        int c = fpx_cmp(d, s);
        DWORD cc = 0;
        if (c == 0) {
            cc |= 4;                                                    // Z
            if (fpx_isinf(d)) {
                if (FPX_SIGN(d)) cc |= 8;                               // -inf == -inf : N Z
            } else if (fpx_iszero(d) && FPX_SIGN(d) && !FPX_SIGN(s)) {
                cc |= 8;                                                // -0 - +0 = -0
            }
        } else {
            if (c < 0) cc |= 8;                                         // N
            if (fpx_isinf(d) || fpx_isinf(s)) cc |= 2;                  // I : infinite difference
        }
        fpu->FPSR.l = (fpu->FPSR.l & 0xF0FFFFFF) | (cc << 24);
    }
    op_end();
}

//
// FMOD (quotient truncated) and FREM (IEEE remainder, quotient rounded to nearest even) : exact long division,
// FPSR quotient byte = sign of the quotient and its 7 lsb
//
static void modrem_common(const OP *ope, bool rem) {
    if (op_begin()) return;
    FPX s = src_op(), d = fpu->X[FP_REGD], r;
    int qs = FPX_SIGN(d) ^ FPX_SIGN(s);
    QWORD q = 0;
    if (nan_dyad(d, s, &r)) {
        q = 0;
    } else if (fpx_iszero(s) || fpx_isinf(d)) {
        xf |= XF_OPERR;
        r = FPX_DEFNAN;
    } else if (fpx_isinf(s) || fpx_iszero(d)) {
        r = fpx_norm(d);
    } else {
        int sd, ss, ed, es;
        QWORD md, ms;
        fpx_unpack(d, &sd, &md, &ed);
        fpx_unpack(s, &ss, &ms, &es);
        int n = 63 - msb128(md); md <<= n; ed -= n;     // both mantissas normalized (bit 63 set)
        n = 63 - msb128(ms); ms <<= n; es -= n;
        int diff = ed - es;
        U128 rr;
        int re;
        bool neg = false;                                // the remainder has the opposite sign of the dividend
        if (diff < 0) {
            rr = md;
            re = ed;
            if (rem && diff == -1 && md > ms) {          // |d| > |s| / 2 : r = |d| - |s|, q = 1
                rr = ((U128)ms << 1) - md;
                q = 1;
                neg = true;
            }
        } else {
            rr = md;
            for (int i = 0; i <= diff; i++) {
                q <<= 1;
                if (rr >= ms) {
                    rr -= ms;
                    q |= 1;
                }
                if (i < diff)
                    rr <<= 1;
            }
            re = es;
            if (rem) {
                U128 r2 = rr << 1;
                if ((r2 > ms) || (r2 == ms && (q & 1))) {
                    rr = (U128)ms - rr;
                    q++;
                    neg = true;
                }
            }
        }
        int rs = sd ^ (neg ? 1 : 0);
        if (rr == 0)
            r = fpx_zero(sd);
        else
            r = fpx_pack(rs, rr, re, 64, rmode());       // exact
    }
    set_quotient(qs, q);
    store_result(ope, r);
    op_end();
}
static void __op_fmod(const OP *ope) { modrem_common(ope, false); }
static void __op_frem(const OP *ope) { modrem_common(ope, true); }

static void __op_fscale(const OP *ope) {          // FPn * 2^int(src), the integer part of src is truncated
    if (op_begin()) return;
    FPX s = src_op(), d = fpu->X[FP_REGD], r;
    if (!nan_dyad(d, s, &r)) {
        if (fpx_isinf(s)) {
            xf |= XF_OPERR;
            r = FPX_DEFNAN;
        } else if (fpx_isinf(d) || fpx_iszero(d) || fpx_iszero(s)) {
            r = fpx_norm(d);
        } else {
            int ss, es, sd, ed;
            QWORD ms, md;
            int n;
            fpx_unpack(s, &ss, &ms, &es);
            if (es >= 0) {
                n = 0x10000;                            // huge : the result overflows or underflows
            } else {
                bool inex;
                U128 k = shift_round(ms, -es, ss, 1, &inex);
                n = (k > 0x10000) ? 0x10000 : (int)k;
            }
            if (ss)
                n = -n;
            fpx_unpack(d, &sd, &md, &ed);
            r = fpx_pack(sd, md, ed + n, 64, rmode());
        }
    }
    store_result(ope, r);
    op_end();
}

static void __op_fmove2(const OP *ope) {          // FMOVE FPn,<ea> : the conversion and the write are done by Fpu_write_ea
    if (op_begin()) return;
    g_dst = fpu->X[FP_REGS];
    System.Cpu.d.fdata = (long double)fpx_to_double_q(g_dst);     // approximate, for the CPU core debug only
}

static bool evalFcc(BYTE cc) {
    if (cc & 0x10) {
        if (System.Fpu.FPSR.nan) {
            System.Fpu.FPSR.ES.bsun = 1;
            System.Fpu.FPSR.AE.iop = 1;             // BSUN accrues in IOP
            if (System.Fpu.FPCR.EE.bsun && System.Fpu.FPSR.ES.bsun) {
                System.Cpu.vector = 48;         // BSUN trap, taken before the instruction is executed
                System.Cpu.PC = System.Cpu.savedPC;
                return false;
            }
        }
    }
    switch (cc) {
        case 0x00:      // Misc  F False do not set BSUN
            return false;
            break;
        case 0x01:      // IEEE  EQ Equal do not set BSUN
            if (System.Fpu.FPSR.z)
                return true; else return false;
            break;
        case 0x02:      // IEEE  OGT Ordered Greater Than do not set BSUN
            if (!(System.Fpu.FPSR.nan || System.Fpu.FPSR.z || System.Fpu.FPSR.n))
                return true; else return false;
            break;
        case 0x03:      // IEEE  OGE Ordered Greater Than or Equal do not set BSUN
            if (System.Fpu.FPSR.z || !(System.Fpu.FPSR.nan || System.Fpu.FPSR.n))
                return true; else return false;
            break;
        case 0x04:      // IEEE  OLT Ordered Less Than do not set BSUN
            if (System.Fpu.FPSR.n && !(System.Fpu.FPSR.nan || System.Fpu.FPSR.z))
                return true; else return false;
            break;
        case 0x05:      // IEEE  OLE Ordered Less Than or Equal do not set BSUN
            if (System.Fpu.FPSR.z || (System.Fpu.FPSR.n && !System.Fpu.FPSR.nan))
                return true; else return false;
            break;
        case 0x06:      // IEEE  OGL Ordered Greater or Less Than do not set BSUN
            if (!(System.Fpu.FPSR.nan || System.Fpu.FPSR.z))
                return true; else return false;
            break;
        case 0x07:      // IEEE  OR Ordered do not set BSUN
            if (!System.Fpu.FPSR.nan)
                return true; else return false;
            break;
        case 0x08:      // IEEE  UN Unordered do not set BSUN
            if (System.Fpu.FPSR.nan)
                return true; else return false;
            break;
        case 0x09:      // IEEE  UEQ Unordered or Equal do not set BSUN
            if (System.Fpu.FPSR.nan || System.Fpu.FPSR.z)
                return true; else return false;
            break;
        case 0x0A:      // IEEE  UGT Unordered or Greater Than do not set BSUN
            if (System.Fpu.FPSR.nan || !(System.Fpu.FPSR.n || System.Fpu.FPSR.z))
                return true; else return false;
            break;
        case 0x0B:      // IEEE  UGE Unordered or Greater or Equal do not set BSUN
            if (System.Fpu.FPSR.nan || System.Fpu.FPSR.z || !System.Fpu.FPSR.n)
                return true; else return false;
            break;
        case 0x0C:      // IEEE  ULT Unordered or Less Than do not set BSUN
            if (System.Fpu.FPSR.nan || (System.Fpu.FPSR.n && !System.Fpu.FPSR.z))
                return true; else return false;
            break;
        case 0x0D:      // IEEE  ULE Unordered or Less or Equal do not set BSUN
            if (System.Fpu.FPSR.nan || System.Fpu.FPSR.z || System.Fpu.FPSR.n)
                return true; else return false;
            break;
        case 0x0E:      // IEEE  NE Not Equal do not set BSUN
            if (!System.Fpu.FPSR.z)
                return true; else return false;
            break;
        case 0x0F:      // Misc  T True do not set BSUN
            return true;
            break;
        case 0x10:      // Misc  SF Signalling False set BSUN
            return false;
            break;
        case 0x11:      // Misc  SEQ Signalling Equal set BSUN
            if (System.Fpu.FPSR.z)
                return true; else return false;
            break;
        case 0x12:      // /IEEE GT Greater Than set BSUN
            if (!(System.Fpu.FPSR.nan || System.Fpu.FPSR.z || System.Fpu.FPSR.n))
                return true; else return false;
            break;
        case 0x13:      // /IEEE GE Greater Than or Equal set BSUN
            if (System.Fpu.FPSR.z || !(System.Fpu.FPSR.nan || System.Fpu.FPSR.n))
                return true; else return false;
            break;
        case 0x14:      // /IEEE LT Less Than set BSUN
            if (System.Fpu.FPSR.n && !(System.Fpu.FPSR.nan || System.Fpu.FPSR.z))
                return true; else return false;
            break;
        case 0x15:      // /IEEE LE Less Than or Equal set BSUN
            if (System.Fpu.FPSR.z || (System.Fpu.FPSR.n && !System.Fpu.FPSR.nan))
                return true; else return false;
            break;
        case 0x16:      // /IEEE GL Greater or Less Than set BSUN
            if (!(System.Fpu.FPSR.nan || System.Fpu.FPSR.z))
                return true; else return false;
            break;
        case 0x17:      // /IEEE GLE Greater, Less or Equal set BSUN
            if (!System.Fpu.FPSR.nan)
                return true; else return false;
            break;
        case 0x18:      // /IEEE NGLE not(Greater, Less or Equal) set BSUN
            if (System.Fpu.FPSR.nan)
                return true; else return false;
            break;
        case 0x19:      // /IEEE NGL not(Greater or Less Than) set BSUN
            if (System.Fpu.FPSR.nan || System.Fpu.FPSR.z)
                return true; else return false;
            break;
        case 0x1A:      // /IEEE NLE not(Less Than or Equal) set BSUN
            if (System.Fpu.FPSR.nan || !(System.Fpu.FPSR.n || System.Fpu.FPSR.z))
                return true; else return false;
            break;
        case 0x1B:      // /IEEE NLT not Less Than set BSUN
            if (System.Fpu.FPSR.nan || System.Fpu.FPSR.z || !System.Fpu.FPSR.n)       // different than 0x0B ...
                return true; else return false;
            break;
        case 0x1C:      // /IEEE NGE not(Greater Than or Equal) set BSUN
            if (System.Fpu.FPSR.nan || (System.Fpu.FPSR.n && !System.Fpu.FPSR.z))
                return true; else return false;
            break;
        case 0x1D:      // /IEEE NGT not Greater Than set BSUN
            if (System.Fpu.FPSR.nan || System.Fpu.FPSR.z || System.Fpu.FPSR.n)
                return true; else return false;
            break;
        case 0x1E:      // Misc  SNE Signalling Not Equal set BSUN
            if (!System.Fpu.FPSR.z)
                return true; else return false;
            break;
        case 0x1F:      // Misc  ST Signalling True set BSUN
            return true;
            break;
        default:
            fprintf(stderr, "unkown cc %d\n", cc);
            return false;
    }
    return false;
}
static void __op_fmovefpcr1(const OP *ope) { // Fpu Ea, control regs
    if (insn_begin()) return;
#ifndef DEBUG_DESASS_FMOVECR
    System.Cpu.desassOne = 0;
#endif
    DWORD size = 0;
    switch (FP_REGD) {
        case 0:
        case 1:
        case 2:
        case 4:     // one reg to transfert
            size = 4;
            break;
        case 3:
        case 5:
        case 6:     // two regs to transfert
            size = 8;
            break;
        case 7:     // three regs to transfert
            size = 12;
            break;
        default:
            fprintf(stderr, "FMOVEM FPCRs, EA, illegal CR reg list %d\n", FP_REGD);
            size = 0;
            break;
    }
    if (ope->eas.imode == EA_IAD) {             // strange -(An) in source but anyway
        System.Cpu.s.addr.l -= size;                // one is already counted for
        System.Cpu.R[ope->eas.reg].l = System.Cpu.s.addr.l;
    }
    switch (FP_REGD) {
        case 0: // reserved by moto but actually as 1
        case 1: // to FPIAR
            switch (ope->eas.imode) {
                case EA_D:       // direct D
                case EA_A:       // direct A
                    System.Fpu.FPIAR.l = System.Cpu.s.data.l;
                    break;
                case EA_IMM:
                    System.Cpu.fc ^= 3;     // change address space
                    getData((BYTE *)(&System.Fpu.FPIAR.l), System.Cpu.PC, 4);
                    System.Cpu.fc ^= 3;     // back
                    if (System.bus != BUS_OK) return;
                    System.Cpu.PC += 4;
                    break;
                default:    // from mem
                    getData((BYTE *)(&System.Fpu.FPIAR.l), System.Cpu.s.addr.l, 4);
                    if (System.bus != BUS_OK) return;
                    System.Cpu.s.addr.l += 4;
                    break;
            }
#ifdef DEBUG_FMOVEMCR
            fprintf(stderr, "FPIAR<-%08X\n", System.Fpu.FPIAR.l);
#endif
            break;
        case 2: // to FPSR
            switch (ope->eas.imode) {
                case EA_A:       // direct A
                    System.Cpu.vector = 0xB;
                    fprintf(stderr, "MOVEM.L Ea, FPSR illegal Ea %d\n", ope->eas.imode);
                    break;
                case EA_D:       // direct D
                    System.Fpu.FPSR.l = System.Cpu.s.data.l;
                    break;
                case EA_IMM:
                    System.Cpu.fc ^= 3;     // change address space
                    getData((BYTE *)(&System.Fpu.FPSR.l), System.Cpu.PC, 4);
                    System.Cpu.fc ^= 3;     // change address space
                    if (System.bus != BUS_OK) return;
                    System.Cpu.PC += 4;
                    break;
                default:    // from mem
                    getData((BYTE *)(&System.Fpu.FPSR.l), System.Cpu.s.addr.l, 4);
                    if (System.bus != BUS_OK) return;
                    System.Cpu.s.addr.l += 4;
                    break;
            }
            System.Fpu.FPSR.l &= 0x0FFFFFF8;
#ifdef DEBUG_FMOVEMCR
            fprintf(stderr, "FPSR<-%08X\n", System.Fpu.FPSR.l);
#endif
            break;
        case 4: // to FPCR
            switch (ope->eas.imode) {
                case EA_A:       // direct A
                    System.Cpu.vector = 0xB;
                    fprintf(stderr, "MOVEM.L Ea, FPICR illegal Ea %d\n", ope->eas.imode);
                    break;
                case EA_D:       // direct D
                    System.Fpu.FPCR.l = System.Cpu.s.data.l;
                    break;
                case EA_IMM:
                    System.Cpu.fc ^= 3;     // change address space
                    getData((BYTE *)(&System.Fpu.FPCR.l), System.Cpu.PC, 4);
                    System.Cpu.fc ^= 3;     // change address space
                    if (System.bus != BUS_OK) return;
                    System.Cpu.PC += 4;
                    break;
                default:    // from mem
                    getData((BYTE *)(&System.Fpu.FPCR.l), System.Cpu.s.addr.l, 4);
                    if (System.bus != BUS_OK) return;
                    System.Cpu.s.addr.l += 4;
                    break;
            }
            System.Fpu.FPCR.l &= 0x0000FFF0;
#ifdef DEBUG_FMOVEMCR
            fprintf(stderr, "FPCR<-%08X\n", System.Fpu.FPCR.l);
#endif
            break;
        default:
            if (FP_REGD & 4) {     // to FPCR
                if (ope->eas.qual & EA_MEMORY) {
                    if (ope->eas.imode == EA_IMM) {
                        System.Cpu.fc ^= 3;     // change address space
                        getData((BYTE *)(&System.Fpu.FPCR.l), System.Cpu.PC, 4);
                        System.Cpu.fc ^= 3;     // change address space
                        if (System.bus != BUS_OK) return;
                        System.Cpu.PC += 4;
                    } else {
                        getData((BYTE *)(&System.Fpu.FPCR.l), System.Cpu.s.addr.l, 4);
                        if (System.bus != BUS_OK) return;
                        System.Cpu.s.addr.l += 4;
                    }
                } else {
                    System.Cpu.vector = 0xB;
                }
                System.Fpu.FPCR.l &= 0x0000FFF0;
#ifdef DEBUG_FMOVEMCR
                fprintf(stderr, "FPCR<-%08X ", System.Fpu.FPCR.l);
#endif
            }
            if (FP_REGD & 2) {     // to FPSR
                if (ope->eas.qual & EA_MEMORY) {
                    if (ope->eas.imode == EA_IMM) {
                        System.Cpu.fc ^= 3;     // change address space
                        getData((BYTE *)(&System.Fpu.FPSR.l), System.Cpu.PC, 4);
                        System.Cpu.fc ^= 3;     // change address space
                        if (System.bus != BUS_OK) return;
                        System.Cpu.PC += 4;
                    } else {
                        getData((BYTE *)(&System.Fpu.FPSR.l), System.Cpu.s.addr.l, 4);
                        if (System.bus != BUS_OK) return;
                        System.Cpu.s.addr.l += 4;
                    }
                } else {
                    System.Cpu.vector = 0xB;
                }
                System.Fpu.FPSR.l &= 0x0FFFFFF8;
#ifdef DEBUG_FMOVEMCR
                fprintf(stderr, "FPSR<-%08X ", System.Fpu.FPSR.l);
#endif
            }
            if (FP_REGD & 1) {     // to FPIAR
                if (ope->eas.qual & EA_MEMORY) {
                    if (ope->eas.imode == EA_IMM) {
                        System.Cpu.fc ^= 3;     // change address space
                        getData((BYTE *)(&System.Fpu.FPIAR.l), System.Cpu.PC, 4);
                        System.Cpu.fc ^= 3;     // change address space
                        if (System.bus != BUS_OK) return;
                        System.Cpu.PC += 4;
                    } else {
                        getData((BYTE *)(&System.Fpu.FPIAR.l), System.Cpu.s.addr.l, 4);
                        if (System.bus != BUS_OK) return;
                        System.Cpu.s.addr.l += 4;
                    }
                } else {
                    System.Cpu.vector = 0xB;
                }
#ifdef DEBUG_FMOVEMCR
                fprintf(stderr, "FPIAR<-%08X ", System.Fpu.FPIAR.l);
#endif
            }
#ifdef DEBUG_FMOVEMCR
            fprintf(stderr, "\n");
#endif
            break;
    }
    if (ope->eas.imode == EA_IAI) {
        System.Cpu.R[ope->eas.reg].l = System.Cpu.s.addr.l;
    }
}
static void __op_fmovefpcr2(const OP *ope) { // Fpu control regs, Ea
    if (insn_begin()) return;
#ifndef DEBUG_DESASS_FMOVECR
    System.Cpu.desassOne = 0;
#endif
    DWORD size = 0;
    
    switch (FP_REGS) {
        case 0:
        case 1:
        case 2:
        case 4:     // one reg to transfert
            size = 4;
            break;
        case 3:
        case 5:
        case 6:     // two regs to transfert
            size = 8;
            break;
        case 7:     // three regs to transfert
            size = 12;
            break;
        default:
            fprintf(stderr, "FMOVEM FPCRs, EA, illegal CR reg list\n");
            break;
    }
    if (ope->ead.imode == EA_IAD) {
        System.Cpu.d.addr.l -= size;                //
        System.Cpu.R[ope->ead.reg].l = System.Cpu.d.addr.l;
    }
    switch (FP_REGS) {
        case 0: // reserved by moto but actually as 1
        case 1: // from FPIAR
            if ((ope->ead.qual & EA_ALTERABLE) == 0) {
                System.Cpu.vector = 0xB; return;
            }
            switch (ope->ead.imode) {
                case EA_D:       // direct D
                case EA_A:       // direct A
                    System.Cpu.R[ope->ead.reg].l = System.Fpu.FPIAR.l;
                    break;
                default:         // to mem
                    putData((BYTE *)(&System.Fpu.FPIAR.l), System.Cpu.d.addr.l, 4);
                    System.Cpu.d.addr.l += 4;
                    if (System.bus != BUS_OK) return;
                    break;
            }
#ifdef DEBUG_FMOVEMCR
            fprintf(stderr, "FPIAR: %08X\n", System.Fpu.FPIAR.l);
#endif
            break;
        case 2: // from FPSR
            if ((ope->ead.qual & EA_ALTERABLE) && (ope->ead.qual & EA_DATA)) {
                switch (ope->ead.imode) {
                    case EA_A:       // direct A
                        fprintf(stderr, "MOVEM.L FPSR, Ea illegal Ea %d\n", ope->eas.imode);
                        System.Cpu.vector = 0xB; return;
                        break;
                    case EA_D:       // direct D
                        System.Cpu.R[ope->ead.reg].l = System.Fpu.FPSR.l;
                        break;
                    default:    // to mem
                        putData((BYTE *)(&System.Fpu.FPSR.l), System.Cpu.d.addr.l, 4);
                        if (System.bus != BUS_OK) return;
                        System.Cpu.d.addr.l += 4;
                        break;
                }
#ifdef DEBUG_FMOVEMCR
                fprintf(stderr, "FPSR: %08X\n", System.Fpu.FPSR.l);
#endif
            } else {
                System.Cpu.vector = 0xB; return;
            }
            break;
        case 4: // from FPCR
            if ((ope->ead.qual & EA_ALTERABLE) && (ope->ead.qual & EA_DATA)) {
                switch (ope->ead.imode) {
                    case EA_A:       // direct A
                        fprintf(stderr, "FMOVEM.L FPICR, Ea illegal Ea %d\n", ope->ead.imode);
                        System.Cpu.vector = 0xB; return;
                        break;
                    case EA_D:       // direct D
                        System.Cpu.R[ope->ead.reg].l = System.Fpu.FPCR.l;
                        break;
                    default:    // to mem
                        putData((BYTE *)(&System.Fpu.FPCR.l), System.Cpu.d.addr.l, 4);
                        if (System.bus != BUS_OK) return;
                        System.Cpu.d.addr.l += 4;
                        break;
                }
#ifdef DEBUG_FMOVEMCR
                fprintf(stderr, "FPCR: %08X\n", System.Fpu.FPCR.l);
#endif
            } else {
                System.Cpu.vector = 0xB; return;
            }
            break;
        default:
            if ((ope->ead.qual & EA_ALTERABLE) && (ope->ead.qual & EA_MEMORY)) {
                if (FP_REGS & 4) {     // from FPCR
                    putData((BYTE *)(&System.Fpu.FPCR.l), System.Cpu.d.addr.l, 4);
                    if (System.bus != BUS_OK) return;
                    System.Cpu.d.addr.l += 4;
#ifdef DEBUG_FMOVEMCR
            fprintf(stderr, "FPCR: %08X ", System.Fpu.FPCR.l);
#endif
                }
                if (FP_REGS & 2) {     // from FPSR
                    putData((BYTE *)(&System.Fpu.FPSR.l), System.Cpu.d.addr.l, 4);
                    if (System.bus != BUS_OK) return;
                    System.Cpu.d.addr.l += 4;
#ifdef DEBUG_FMOVEMCR
            fprintf(stderr, "FPSR: %08X ", System.Fpu.FPSR.l);
#endif
                }
                if (FP_REGS & 1) {     // from FPIAR
                    putData((BYTE *)(&System.Fpu.FPIAR.l), System.Cpu.d.addr.l, 4);
                    if (System.bus != BUS_OK) return;
                    System.Cpu.d.addr.l += 4;
#ifdef DEBUG_FMOVEMCR
            fprintf(stderr, "FPIAR: %08X ", System.Fpu.FPIAR.l);
#endif
                }
#ifdef DEBUG_FMOVEMCR
            fprintf(stderr, "\n");
#endif
                break;
            } else {
                System.Cpu.vector = 0xB; return;
            }
            break;
    }
    if (ope->ead.imode == EA_IAI) {         // do the inc, for a strange (An)+ in destination mode ...
        System.Cpu.R[ope->ead.reg].l = System.Cpu.d.addr.l;
    }
}

//
// FMOVECR : constants of the ROM, exact extended values.
//   inexact : the constant is not exact in extended precision
//   up      : the value rounded to nearest is above the exact constant (used for the directed rounding modes)
// e and log10(2) are the values returned by the real chip (one unit lower than the correctly rounded value,
// as in MAME / WinUAE).
//
typedef struct {
    BYTE    offset;
    WORD    se;
    QWORD   m;
    BYTE    inexact;
    BYTE    up;
} FPU_CONST;

static const FPU_CONST __fmovecr_rom[] = {
    { 0x00, 0x4000, 0xC90FDAA22168C235ULL, 1, 1 },  // pi
    { 0x0B, 0x3FFD, 0x9A209A84FBCFF798ULL, 1, 0 },  // log10(2)
    { 0x0C, 0x4000, 0xADF85458A2BB4A9AULL, 1, 0 },  // e
    { 0x0D, 0x3FFF, 0xB8AA3B295C17F0BCULL, 1, 1 },  // log2(e)
    { 0x0E, 0x3FFD, 0xDE5BD8A937287195ULL, 1, 0 },  // log10(e)
    { 0x0F, 0x0000, 0x0000000000000000ULL, 0, 0 },  // 0.0
    { 0x30, 0x3FFE, 0xB17217F7D1CF79ACULL, 1, 1 },  // ln(2)
    { 0x31, 0x4000, 0x935D8DDDAAA8AC17ULL, 1, 1 },  // ln(10)
    { 0x32, 0x3FFF, 0x8000000000000000ULL, 0, 0 },  // 10^0
    { 0x33, 0x4002, 0xA000000000000000ULL, 0, 0 },  // 10^1
    { 0x34, 0x4005, 0xC800000000000000ULL, 0, 0 },  // 10^2
    { 0x35, 0x400C, 0x9C40000000000000ULL, 0, 0 },  // 10^4
    { 0x36, 0x4019, 0xBEBC200000000000ULL, 0, 0 },  // 10^8
    { 0x37, 0x4034, 0x8E1BC9BF04000000ULL, 0, 0 },  // 10^16
    { 0x38, 0x4069, 0x9DC5ADA82B70B59EULL, 1, 1 },  // 10^32
    { 0x39, 0x40D3, 0xC2781F49FFCFA6D5ULL, 1, 0 },  // 10^64
    { 0x3A, 0x41A8, 0x93BA47C980E98CE0ULL, 1, 1 },  // 10^128
    { 0x3B, 0x4351, 0xAA7EEBFB9DF9DE8EULL, 1, 1 },  // 10^256
    { 0x3C, 0x46A3, 0xE319A0AEA60E91C7ULL, 1, 1 },  // 10^512
    { 0x3D, 0x4D48, 0xC976758681750C17ULL, 1, 0 },  // 10^1024
    { 0x3E, 0x5A92, 0x9E8B3B5DC53D5DE5ULL, 1, 1 },  // 10^2048
    { 0x3F, 0x7525, 0xC46052028A20979BULL, 1, 1 },  // 10^4096
};

static void __op_fmovecr(const OP *ope) {         // FMOVECR #ccc,FPn (the offset is in opf.regs), unknown offsets give +0.0
    if (op_begin()) return;
    FPX r = fpx_zero(0);
    BYTE off = System.Cpu.opf->regs & 0x7F;
    for (unsigned i = 0; i < sizeof(__fmovecr_rom) / sizeof(__fmovecr_rom[0]); i++) {
        const FPU_CONST *c = &__fmovecr_rom[i];
        if (c->offset != off)
            continue;
        QWORD m = c->m;
        if (c->inexact) {
            int mode = rmode();
            if (c->up && (mode == 1 || mode == 2))          // to zero, to -inf : the value below (all are positive)
                m--;
            else if (!c->up && mode == 3)                   // to +inf : the value above
                m++;
            xf |= XF_INEX2;
        }
        r = fpx_make(0, c->se, m);
        break;
    }
    store_result(ope, r);
    op_end();
}

//
// FMOVEM.X : the registers are moved as they are (12 bytes, no conversion, no exception)
//   memory layout after getData / before putData (bytes reversed) : m (8 bytes), 0 (2 bytes), se (2 bytes)
//
static void x_from_mem(const MEM *mem, FPX *x) {
    QWORD m;
    WORD se;
    memcpy(&m, &mem[0].b[0], 8);
    memcpy(&se, &mem[2].b[2], 2);
    x->m = m;
    x->se = se;
}
static void x_to_mem(FPX x, MEM *mem) {
    WORD z = 0;
    memcpy(&mem[0].b[0], &x.m, 8);
    memcpy(&mem[2].b[0], &z, 2);
    memcpy(&mem[2].b[2], &x.se, 2);
}

static void fmovem1(const OP *ope, BYTE list) { // fmovem.x (An)+/control), MSB FP0, order 0, 1, ...
    if (insn_begin()) return;
    MEM mem[4] = {{0}};
    DWORD addr = System.Cpu.s.addr.l;
    int i = 0;
    do {
        if (list & 0x80) {
            getData(&mem[0].b[0], addr, 12);
            if (System.bus != BUS_OK) return;
            FPX x;
            x_from_mem(mem, &x);
            set_reg(i, x);
#ifdef DEBUG_FMOVEMF
            fprintf(stderr, "FMOVEM FP%d <- %04X %016llX\n", i, x.se, (unsigned long long)x.m);
#endif
            addr += 12;
        }
        list <<= 1;
        i++;
    } while (list != 0);
    if (ope->eas.imode == EA_IAI) {
        System.Cpu.R[ope->eas.reg].l = addr;
    }
#ifndef DEBUG_DESASS_FMOVEM
    System.Cpu.desassOne = 0;
#endif
}
static void __op_fmovem1su(const OP *ope) { // fmovem.x (An)+/control), MSB FP0 static
    fmovem1(ope, FP_REGD);
}
static void __op_fmovem1du(const OP *ope) { // fmovem.x (An)+/control), MSB FP0 dynamic
    fmovem1(ope, System.Cpu.R[FP_REGD].b[0]);
}
static void fmovem2u(const OP *ope, BYTE list) { // fmovem.x MSB FP0, (An+)/control, order 0, 1, ...
    if (insn_begin()) return;
    MEM mem[4] = {{0}};
    if (ope->ead.imode == EA_IAI) {     // illegal
        System.Cpu.vector = 0x0B; return;
    }
    DWORD addr = System.Cpu.d.addr.l;
    int i = 0;
    do {
        if (list & 0x80) {
            x_to_mem(fpu->X[i], mem);
#ifdef DEBUG_FMOVEMF
            fprintf(stderr, "FMOVEM FP%d -> %04X %016llX\n", i, fpu->X[i].se, (unsigned long long)fpu->X[i].m);
#endif
            putData(&mem[0].b[0], addr, 12);
            if (System.bus != BUS_OK) return;
            addr += 12;
        }
        list <<= 1;
        i++;
    } while (list != 0);
#ifndef DEBUG_DESASS_FMOVEM
    System.Cpu.desassOne = 0;
#endif
}
static void __op_fmovem2su(const OP *ope) { // fmovem.x MSB FP0 static, (An+)/control
    fmovem2u(ope, FP_REGS);
}
static void __op_fmovem2du(const OP *ope) { // fmovem.x MSB FP0 dynamic, (An)+/control
    fmovem2u(ope, System.Cpu.R[FP_REGS].b[0]);
    System.Cpu.desassOne = 0;
}
static void fmovem2d(const OP *ope, BYTE list) { // fmovem.x MSB FP7, -(An), order 7, 6, ...
    if (insn_begin()) return;
    MEM mem[4] = {{0}};
    DWORD addr = System.Cpu.d.addr.l;
    int i = 7;
    do {
        if (list & 0x80) {
            addr -= 12;
            x_to_mem(fpu->X[i], mem);
#ifdef DEBUG_FMOVEMF
            fprintf(stderr, "FMOVEM FP%d -> %04X %016llX\n", i, fpu->X[i].se, (unsigned long long)fpu->X[i].m);
#endif
            putData(&mem[0].b[0], addr, 12);
            if (System.bus != BUS_OK) return;
        }
        list <<= 1;
        i--;
    } while (list != 0);
    if (ope->ead.imode == EA_IAD) {
        System.Cpu.R[ope->ead.reg].l = addr;
    } else {
        fprintf(stderr, "FMOVEM.X Fplist,Ea 2sd EA is not -(An)\n");
    }
#ifndef DEBUG_DESASS_FMOVEM
    System.Cpu.desassOne = 0;
#endif
}
static void __op_fmovem2sd(const OP *ope) { // fmovem.x MSB FP7 static, -(An)
    fmovem2d(ope, FP_REGS);
}
static void __op_fmovem2dd(const OP *ope) { // fmovem.x MSB FP7 dynamic, -(An)
    fmovem2d(ope, System.Cpu.R[FP_REGS].b[0]);
}

static void __op_fnil(const OP *ope) {
    System.Fpu.justreset = false; System.Fpu.busy_reg = -1;
    fprintf(stderr, "fpu nil \n");
}

//
// opmodes of the 68881/68882 (0x40-0x7F are 68040 only : F-line, see Fpu_DecodeOp0)
//
static Top68k operation(BYTE extension) {
    Top68k op = __op_fnil;
    switch (extension) {
        case 0x00: op = __op_fmove1; break;
        case 0x01: op = __op_fint; break;
        case 0x02: op = __op_fsinh; break;
        case 0x03: op = __op_fintrz; break;
        case 0x04: op = __op_fsqrt; break;
        case 0x06: op = __op_flognp1; break;
        case 0x08: op = __op_fetoxm1; break;
        case 0x09: op = __op_ftanh; break;
        case 0x0A: op = __op_fatan; break;
        case 0x0C: op = __op_fasin; break;
        case 0x0D: op = __op_fatanh; break;
        case 0x0E: op = __op_fsin; break;
        case 0x0F: op = __op_ftan; break;
        case 0x10: op = __op_fetox; break;
        case 0x11: op = __op_ftwotox; break;
        case 0x12: op = __op_ftentox; break;
        case 0x14: op = __op_flogn; break;
        case 0x15: op = __op_flog10; break;
        case 0x16: op = __op_flog2; break;
        case 0x18: op = __op_fabs; break;
        case 0x19: op = __op_fcosh; break;
        case 0x1A: op = __op_fneg; break;
        case 0x1C: op = __op_facos; break;
        case 0x1D: op = __op_fcos; break;
        case 0x1E: op = __op_fgetexp; break;
        case 0x1F: op = __op_fgetman; break;
        case 0x20: op = __op_fdiv; break;
        case 0x21: op = __op_fmod; break;
        case 0x22: op = __op_fadd; break;
        case 0x23: op = __op_fmul; break;
        case 0x24: op = __op_fsgldiv; break;
        case 0x25: op = __op_frem; break;
        case 0x26: op = __op_fscale; break;
        case 0x27: op = __op_fsglmul; break;
        case 0x28: op = __op_fsub; break;
        case 0x30: case 0x31: case 0x32: case 0x33:
        case 0x34: case 0x35: case 0x36: case 0x37:
                   op = __op_fsincos; break;
        case 0x38: op = __op_fcmp; break;
        case 0x3A: op = __op_ftest; break;
        default:   op = __op_fnil; break;
    }
    return op;
}

static WORD timeop(BYTE extension) {
    WORD op = 10;
    switch (extension) {
        case 0x00: op = 33; break; //__op_fmove1; break;
        case 0x01: op = 55; break; // __op_fint; break;
        case 0x02: op = 687; break; //__op_fsinh; break;
        case 0x03: op = 55; break; //__op_fintrz; break;
        case 0x04: op = 107; break; //__op_fsqrt; break;
        case 0x06: op = 571; break; //__op_flognp1; break;
        case 0x08: op = 545; break; //__op_fetoxm1; break;
        case 0x09: op = 661; break; //__op_ftanh; break;
        case 0x0A: op = 403; break; //__op_fatan; break;
        case 0x0C: op = 581; break; //__op_fasin; break;
        case 0x0D: op = 693; break; //__op_fatanh; break;
        case 0x0E: op = 391; break; //__op_fsin; break;
        case 0x0F: op = 473; break; //__op_ftan; break;
        case 0x10: op = 497; break; //__op_fetox; break;
        case 0x11: op = 567; break; //__op_ftwotox; break;
        case 0x12: op = 567; break; //__op_ftentox; break;
        case 0x14: op = 525; break; //__op_flogn; break;
        case 0x15: op = 581; break; //__op_flog10; break;
        case 0x16: op = 581; break; //__op_flog2; break;
        case 0x18: op = 35; break; //__op_fabs; break;
        case 0x19: op = 607; break; //__op_fcosh; break;
        case 0x1A: op = 35; break; //__op_fneg; break;
        case 0x1C: op = 625; break; //__op_facos; break;
        case 0x1D: op = 391; break; //__op_fcos; break;
        case 0x1E: op = 45; break; //__op_fgetexp; break;
        case 0x1F: op = 31; break; //__op_fgetman; break;
        case 0x20: op = 103; break; //__op_fdiv; break;
        case 0x21: op = 70; break; //__op_fmod; break;
        case 0x22: op = 51; break; //__op_fadd; break;
        case 0x23: op = 71; break; //__op_fmul; break;
        case 0x24: op = 69; break; //__op_fsgldiv; break;
        case 0x25: op = 100; break; //__op_frem; break;
        case 0x26: op = 41; break; //__op_fscale; break;
        case 0x27: op = 59; break; //__op_fsglmul; break;
        case 0x28: op = 51; break; //__op_fsub; break;
        case 0x30: case 0x31: case 0x32: case 0x33:
        case 0x34: case 0x35: case 0x36: case 0x37:
                   op = 451; break; //__op_fsincos; break;
        case 0x38: op = 33; break; //__op_fcmp; break;
        case 0x3A: op = 33; break; //__op_ftest; break;
        default:   op = 10; break; //__op_fnil; break;
    }
    return op;
}
//
// FScc FDBcc FTRAPcc FBcc : decoded by decodeOp (class 1 : the condition word is read as an immediate in eas)
//   FScc <ea>         : eas = condition word (#imm.W), ead = destination byte (address computed, (An)+/-(An) done)
//   FDBcc Dn,<label>  : eas = condition word and displacement (#imm.L), Dn = ead.reg & 7
//   FTRAPcc(.W/.L)    : eas = condition word, the optional operand follows (skipped here)
//   FBcc.W / FBcc.L   : eas.reg = condition (opcode bits 5-0), eas = displacement, eas.addr = its address
//
static BYTE cond_word(const OP *ope) {                    // condition of the extension word (bits 5-0)
    return (BYTE)(System.Cpu.s.data.l & 0x1F);
}

void Fpu_fscc(const OP *ope) {
    if (insn_begin()) {                             // pre-instruction exception : undo the (An)+/-(An) of <ea>
        if (ope->ead.imode == EA_IAI || ope->ead.imode == EA_IAD)
            System.Cpu.R[ope->ead.reg].l = System.Cpu.savedR[ope->ead.reg].l;
        return;
    }
    BYTE v = evalFcc(cond_word(ope)) ? 0xFF : 0x00;
    if (System.Cpu.vector != 0) {               // BSUN trap : not executed
        if (ope->ead.imode == EA_IAI || ope->ead.imode == EA_IAD)
            System.Cpu.R[ope->ead.reg].l = System.Cpu.savedR[ope->ead.reg].l;
        return;
    }
    if (ope->ead.imode == EA_D)
        System.Cpu.R[ope->ead.reg].b[0] = v;
    else
        putData(&v, System.Cpu.d.addr.l, 1);
}

void Fpu_fdbcc(const OP *ope) {
    if (insn_begin()) return;
    BYTE cc = (BYTE)((System.Cpu.s.data.l >> 16) & 0x1F);
    SWORD disp = (SWORD)(System.Cpu.s.data.l & 0xFFFF);
    bool c = evalFcc(cc);
    if (System.Cpu.vector != 0)                 // BSUN trap
        return;
    if (!c) {
        int n = ope->ead.reg & 7;
        WORD w = System.Cpu.R[n].w[0] - 1;
        System.Cpu.R[n].w[0] = w;
        if (w != 0xFFFF)
            System.Cpu.PC = System.Cpu.s.addr.l + 2 + disp;   // relative to the address of the displacement word
    }
}

void Fpu_trapccl(const OP *ope) {
    if (insn_begin()) return;
    System.Cpu.PC += 4;                             // skip the operand
    if (evalFcc(cond_word(ope)))
        System.Cpu.vector = 0x07;
}
void Fpu_trapccw(const OP *ope) {
    if (insn_begin()) return;
    System.Cpu.PC += 2;                             // skip the operand
    if (evalFcc(cond_word(ope)))
        System.Cpu.vector = 0x07;
}
void Fpu_trapcc(const OP *ope) {
    if (insn_begin()) return;
    if (evalFcc(cond_word(ope)))
        System.Cpu.vector = 0x07;
}
void Fpu_bcc16(const OP *ope) {
    if (insn_begin()) return;
    if (evalFcc(ope->eas.reg))
        System.Cpu.PC = System.Cpu.s.addr.l + (SWORD)(System.Cpu.s.data.l & 0xFFFF);   // 16 bits displacement, signed
}
void Fpu_bcc32(const OP *ope) {
    if (insn_begin()) return;
    if (evalFcc(ope->eas.reg))
        System.Cpu.PC = System.Cpu.s.addr.l + System.Cpu.s.data.l;
}

//
// FSAVE / FRESTORE
//   state frame = format word (version 0x1F, size of what follows) + reserved word + size bytes
//   NULL : 0x0000 (no more)              IDLE : 0x1F18 (881) / 0x1F38 (882)
//   BUSY : 0x1FB4 (881) / 0x1FD4 (882) : saved when FSAVE immediately follows a long operation (on the real
//          chip it is still being computed). The emulation stores in the internal area a marker, the destination
//          register and the result, FRESTORE of this frame completes the operation (writes the register).
//   The last long word of IDLE and BUSY frames is the BIU flags word.
//
// frame sizes: chosen at run time according to the model (System.is68882)
#define FRAME_IDLE  (System.is68882 ? 0x38 : 0x18)
#define FRAME_BUSY  (System.is68882 ? 0xD4 : 0xB4)
#define FRAME_MAX   0xD4                            // largest frame (68882 BUSY), buffer size
// low word of the BIU flags (last word of IDLE/BUSY frames) : internal bits, not documented. It must not be 0 :
// the 147Bug FPU self test does its FSAVE -(A2) with A2 = A6, the last byte of the frame overwrites its
// "silent" flag at -1(A6) ; with 0 it prints during the power-up test and crashes (console not yet set up)
#ifndef BIU_LOW
#define BIU_LOW     0xFFFF
#endif
#define BUSY_MAGIC  0x4757                          // "GW" marker of an emulated busy frame
#define EXC_MAGIC   0x4500                          // marker | vector : IDLE frame with a pending exception

static int put_w(DWORD *addr, WORD w) {
    putData((BYTE *)&w, *addr, 2);
    *addr += 2;
    return System.bus == BUS_OK;
}
static int get_w(DWORD *addr, WORD *w) {
    getData((BYTE *)w, *addr, 2);
    *addr += 2;
    return System.bus == BUS_OK;
}

// format word of the frame FSAVE would write now (also read through the save CIR, see bus.c)
static WORD fpu_frame_format(int *busy, BYTE *exc) {
    BYTE e = fpu->pending ? fpu->pending : fpu->taken;    // exception pending : in the IDLE frame
    int b = !e && (fpu->busy_reg >= 0) && (fpu->busy_pc == System.Cpu.savedPC);
    if (busy) *busy = b;
    if (exc) *exc = e;
    if (fpu->justreset)
        return 0x0000;                              // NULL frame
    return 0x1F00 | (b ? FRAME_BUSY : FRAME_IDLE);
}

void Fpu_save(const OP *ope) {
    int i, n;
#ifndef DEBUG_DESASS_SR
    System.Cpu.desassOne = 0;
#endif
    DWORD addr = System.Cpu.s.addr.l;
    BYTE exc;
    int busy;
    WORD fmt = fpu_frame_format(&busy, &exc);
    int size = 4 + (fmt & 0xFF);
    if (ope->eas.imode == EA_IAD) {                 // -(An) : from the value of An before the instruction
        addr = System.Cpu.savedR[ope->eas.reg].l - size;
        System.Cpu.R[ope->eas.reg].l = addr;
    }
    DWORD frame = addr;
#ifdef DEBUG_881SR
    fprintf(stderr, "FSAVE at %08X : %04X\n", frame, fmt);
#endif
    if (!put_w(&addr, fmt)) return;
    if (!put_w(&addr, 0x0000)) return;              // reserved
    if (fmt) {
        n = (fmt & 0xFF) / 2 - 2;                   // words before the BIU flags
        WORD body[FRAME_MAX / 2];
        memset(body, 0, sizeof(body));
        if (busy) {
            body[0] = BUSY_MAGIC;
            body[1] = (WORD)fpu->busy_reg;
            body[2] = fpu->busy_val.se;
            body[3] = 0;
            body[4] = (WORD)(fpu->busy_val.m >> 48);
            body[5] = (WORD)(fpu->busy_val.m >> 32);
            body[6] = (WORD)(fpu->busy_val.m >> 16);
            body[7] = (WORD)(fpu->busy_val.m);
        }
        WORD biu = 0x7000;                          // BIU flags (bit 27 : 0 exception pending)
        if (!busy) {
            body[0] = System.Cpu.lastFop;           // command/condition register (not really used)
            if (exc)
                body[1] = EXC_MAGIC | exc;          // emulation : vector of the pending exception
        }
        for (i = 0; i < n; i++)
            if (!put_w(&addr, body[i])) return;
        if (!put_w(&addr, biu)) return;
        if (!put_w(&addr, BIU_LOW)) return;         // low word of the BIU flags
    }
    if (ope->eas.imode == EA_IAD)                   // -(An) mode : An points to the frame
        System.Cpu.R[ope->eas.reg].l = frame;
    fpu->busy_reg = -1;                             // the state is now in the frame
    fpu->pending = 0;
    fpu->taken = 0;
}

void Fpu_restore(const OP *ope) {
#ifndef DEBUG_DESASS_SR
    System.Cpu.desassOne = 0;
#endif
    DWORD addr = System.Cpu.s.addr.l;
    WORD fmt, w, body[FRAME_MAX / 2];
    int i, n;

    if (!get_w(&addr, &fmt)) return;
    if (!get_w(&addr, &w)) return;                  // reserved
#ifdef DEBUG_881SR
    fprintf(stderr, "FRESTORE from %08X : %04X\n", System.Cpu.s.addr.l, fmt);
#endif
    if ((fmt >> 8) == 0x00) {                       // NULL frame : reset
        Fpu_Reset();
    } else {
        // only the frames of this model : version 0x1F, size IDLE or BUSY of the 68881 (0x18, 0xB4) or of the
        // 68882 (0x38, 0xD4) ; any other frame (other version, other model, unknown size) : the coprocessor
        // answers "invalid format", format error exception (vector 14) without reading the frame, An unchanged
        int sz = fmt & 0xFF;
        if (((fmt >> 8) != 0x1F) || ((sz != FRAME_IDLE) && (sz != FRAME_BUSY))) {
            System.Cpu.vector = 14;
            return;
        }
        fpu->justreset = false;
        fpu->busy_reg = -1;
        fpu->pending = 0;
        fpu->taken = 0;
        g_abort = 0;
        n = sz / 2;
        for (i = 0; i < n; i++) {
            if (!get_w(&addr, &w)) return;
            if (i < FRAME_MAX / 2)
                body[i] = w;
        }
        if ((sz == FRAME_IDLE) && (body[1] & 0xFF00) == EXC_MAGIC && !(body[n - 2] & 0x0800))
            fpu->pending = (BYTE)body[1];           // exception still pending (bit 27 of BIU not set by the handler)
        if ((sz == FRAME_BUSY) && body[0] == BUSY_MAGIC && body[1] < 8) {
            FPX x;                                  // complete the interrupted operation
            x.se = body[2];
            x.m = ((QWORD)body[4] << 48) | ((QWORD)body[5] << 32) | ((QWORD)body[6] << 16) | body[7];
            set_reg(body[1], x);
        }
    }
    if (ope->eas.imode == EA_IAI)                   // (An)+ mode
        System.Cpu.R[ope->eas.reg].l = addr;
#ifdef DEBUG_881SR
    fprintf(stderr, "to %08X\n", addr);
#endif
}

//
// packed decimal (.P) : exact conversions with a small big integer
//   word 0 : bit 31 SM (mantissa sign), bit 30 SE (exponent sign), bits 29-28 YY, bits 27-16 3 BCD digits of the
//            exponent, bits 15-12 4th digit of the exponent (output only), bits 3-0 integer digit
//   words 1-2 : 16 BCD digits of the fraction
//   value = (-1)^SM * d.ddddddddddddddd * 10^((-1)^SE * exponent) ; exponent field 0x7FFF : infinity or NaN
//
#define BIGW 640                    // 20480 bits : 10^4966 * 2^64 fits

typedef struct {
    int         n;                  // used words
    uint32_t    w[BIGW];            // little endian
} BIG;

static void big_set(BIG *a, U128 v) {
    a->n = 0;
    while (v) {
        a->w[a->n++] = (uint32_t)v;
        v >>= 32;
    }
}
static int big_bits(const BIG *a) {
    if (a->n == 0)
        return 0;
    return 32 * (a->n - 1) + 32 - __builtin_clz(a->w[a->n - 1]);
}
static void big_mul_small(BIG *a, uint32_t m) {
    uint64_t c = 0;
    for (int i = 0; i < a->n; i++) {
        c += (uint64_t)a->w[i] * m;
        a->w[i] = (uint32_t)c;
        c >>= 32;
    }
    if (c && a->n < BIGW)
        a->w[a->n++] = (uint32_t)c;
}
static void big_mul_pow10(BIG *a, int k) {
    while (k >= 9) {
        big_mul_small(a, 1000000000u);
        k -= 9;
    }
    if (k > 0) {
        uint32_t p = 1;
        while (k--)
            p *= 10;
        big_mul_small(a, p);
    }
}
static void big_shl(BIG *a, int s) {
    if (a->n == 0 || s <= 0)
        return;
    int ws = s / 32, bs = s % 32;
    int n = a->n + ws + 1;
    if (n > BIGW)
        n = BIGW;
    for (int i = n - 1; i >= 0; i--) {
        int j = i - ws;
        uint32_t hi = (j >= 0 && j < a->n) ? a->w[j] : 0;
        uint32_t lo = (j - 1 >= 0 && j - 1 < a->n) ? a->w[j - 1] : 0;
        a->w[i] = bs ? (hi << bs) | (lo >> (32 - bs)) : hi;
    }
    a->n = n;
    while (a->n && a->w[a->n - 1] == 0)
        a->n--;
}
static bool big_shr_sticky(BIG *a, int s) {         // shift right, true if non zero bits are lost
    if (s <= 0 || a->n == 0)
        return false;
    int ws = s / 32, bs = s % 32;
    bool sticky = false;
    for (int i = 0; i < ws && i < a->n; i++)
        if (a->w[i])
            sticky = true;
    if (ws < a->n && bs && (a->w[ws] & ((1u << bs) - 1)))
        sticky = true;
    int n = a->n - ws;
    if (n <= 0) {
        a->n = 0;
        return sticky;
    }
    for (int i = 0; i < n; i++) {
        uint32_t lo = a->w[i + ws];
        uint32_t hi = (i + ws + 1 < a->n) ? a->w[i + ws + 1] : 0;
        a->w[i] = bs ? (lo >> bs) | (hi << (32 - bs)) : lo;
    }
    a->n = n;
    while (a->n && a->w[a->n - 1] == 0)
        a->n--;
    return sticky;
}
static int big_cmp(const BIG *a, const BIG *b) {
    if (a->n != b->n)
        return (a->n < b->n) ? -1 : 1;
    for (int i = a->n - 1; i >= 0; i--)
        if (a->w[i] != b->w[i])
            return (a->w[i] < b->w[i]) ? -1 : 1;
    return 0;
}
static void big_sub(BIG *a, const BIG *b) {         // a -= b, a >= b
    int64_t c = 0;
    for (int i = 0; i < a->n; i++) {
        c += (int64_t)a->w[i] - (int64_t)((i < b->n) ? b->w[i] : 0);
        a->w[i] = (uint32_t)c;
        c >>= 32;
    }
    while (a->n && a->w[a->n - 1] == 0)
        a->n--;
}
static U128 big_to_u128(const BIG *a) {
    U128 v = 0;
    for (int i = (a->n < 4 ? a->n : 4) - 1; i >= 0; i--)
        v = (v << 32) | a->w[i];
    return v;
}
static U128 big_div(BIG *a, const BIG *b) {         // quotient (< 2^127), a becomes the remainder
    int qb = big_bits(a) - big_bits(b) + 1;
    U128 q = 0;
    static BIG t;
    for (int i = qb - 1; i >= 0; i--) {
        t = *b;
        big_shl(&t, i);
        if (big_cmp(a, &t) >= 0) {
            big_sub(a, &t);
            q |= ((U128)1) << i;
        }
    }
    return q;
}

// sign of m * 2^e - 10^k
static int cmp_pow10(QWORD m, int e, int k) {
    static BIG L, R;
    big_set(&L, m);
    big_set(&R, 1);
    if (k >= 0)
        big_mul_pow10(&R, k);
    else
        big_mul_pow10(&L, -k);
    if (e >= 0)
        big_shl(&L, e);
    else
        big_shl(&R, -e);
    return big_cmp(&L, &R);
}

// packed decimal to extended, rounded with the mode of FPCR (inexact : INEX2 in xf, the caller makes it INEX1)
static FPX packed_to_fpx(DWORD w0, QWORD mant) {
    int sm = (w0 >> 31) & 1;
    if (((w0 >> 16) & 0x7FFF) == 0x7FFF) {          // infinity or NaN
        if (mant == 0)
            return fpx_inf(sm);
        return fpx_make(sm, 0x7FFF, mant);
    }
    int se = (w0 >> 30) & 1;
    int ex = ((w0 >> 24) & 15) * 100 + ((w0 >> 20) & 15) * 10 + ((w0 >> 16) & 15);
    QWORD M = w0 & 15;
    for (int i = 15; i >= 0; i--)
        M = M * 10 + ((mant >> (4 * i)) & 15);
    if (M == 0)
        return fpx_zero(sm);
    int t = (se ? -ex : ex) - 16;                   // value = M * 10^t
    static BIG A, B;
    big_set(&A, M);
    if (t >= 0) {
        big_mul_pow10(&A, t);
        int nb = big_bits(&A);
        int sh = (nb > 128) ? nb - 128 : 0;
        bool sticky = big_shr_sticky(&A, sh);
        U128 v = big_to_u128(&A);
        if (sticky)
            v |= 1;                                 // below the rounding point (v has 128 bits)
        return fpx_pack(sm, v, sh, 64, rmode());
    }
    big_set(&B, 1);
    big_mul_pow10(&B, -t);
    int s = big_bits(&B) + 70 - big_bits(&A);       // quotient of about 70 bits
    if (s < 0)
        s = 0;
    big_shl(&A, s);
    U128 q = big_div(&A, &B);
    if (A.n)
        q |= 1;                                     // sticky
    return fpx_pack(sm, q, -s, 64, rmode());
}

// extended to packed decimal with the k-factor (k > 0 : k significant digits, k <= 0 : -k digits after the point)
static void fpx_to_packed(FPX x, int k, DWORD *w0, QWORD *mant) {
    int s = FPX_SIGN(x);
    *mant = 0;
    if (fpx_isnan(x)) {
        if (fpx_issnan(x)) {
            xf |= XF_SNAN;
            x = fpx_quiet(x);
        }
        *w0 = ((DWORD)s << 31) | 0x7FFF0000;
        *mant = x.m;
        return;
    }
    if (fpx_isinf(x)) {
        *w0 = ((DWORD)s << 31) | 0x7FFF0000;
        return;
    }
    if (k > 17) {
        xf |= XF_OPERR;
        k = 17;
    }
    if (fpx_iszero(x)) {
        *w0 = (DWORD)s << 31;
        return;
    }
    int e;
    QWORD m;
    fpx_unpack(x, &s, &m, &e);
    // ILOG = floor(log10(|x|)) : estimate, then exact check
    int il = (int)floor(log10((double)m) + e * 0.30102999566398119521);
    while (cmp_pow10(m, e, il) < 0)
        il--;
    while (cmp_pow10(m, e, il + 1) >= 0)
        il++;
    int digits = (k > 0) ? k : il + 1 - k;
    if (digits > 17)
        digits = 17;
    if (digits < 1)
        digits = 1;
    // N = round(|x| * 10^(digits - 1 - ILOG))
    int p = digits - 1 - il;
    static BIG L, R;
    big_set(&L, m);
    big_set(&R, 1);
    if (p >= 0)
        big_mul_pow10(&L, p);
    else
        big_mul_pow10(&R, -p);
    if (e >= 0)
        big_shl(&L, e);
    else
        big_shl(&R, -e);
    QWORD N = (QWORD)big_div(&L, &R);               // L : remainder
    bool inex = L.n != 0;
    if (inex) {
        xf |= XF_INEX2;
        big_shl(&L, 1);                             // 2 * remainder against the divisor
        int c = big_cmp(&L, &R);
        bool up = false;
        switch (rmode()) {
            case 0: up = (c > 0) || (c == 0 && (N & 1)); break;
            case 1: up = false; break;
            case 2: up = s; break;
            case 3: up = !s; break;
        }
        if (up)
            N++;
    }
    QWORD lim = 1;
    for (int i = 0; i < digits; i++)
        lim *= 10;
    if (N >= lim) {                                 // rounded up to 10^digits
        N /= 10;
        il++;
    }
    for (int i = digits; i < 17; i++)
        N *= 10;
    QWORD d16 = N / 10000000000000000ULL;
    QWORD rest = N % 10000000000000000ULL;
    QWORD bcd = 0;
    for (int i = 0; i < 16; i++) {
        bcd |= (rest % 10) << (4 * i);
        rest /= 10;
    }
    int ae = (il < 0) ? -il : il;
    DWORD w = ((DWORD)s << 31) | ((il < 0) ? 0x40000000 : 0) | (DWORD)d16;
    if (ae > 999) {                                 // 4th digit of the exponent, OPERR
        xf |= XF_OPERR;
        w |= (DWORD)((ae / 1000) % 10) << 12;
        ae %= 1000;
    }
    w |= ((DWORD)(ae / 100) << 24) | ((DWORD)((ae / 10) % 10) << 20) | ((DWORD)(ae % 10) << 16);
    *w0 = w;
    *mant = bcd;
}

//
// get fpu data from addr with format, data is in INTEL endianness (reversed by getData)
// returns the exact extended value
//
static FPX Fpu_getData(DWORD addr, FPU_FORMAT format) {
    MEM tmp[4] = {{0}};
    FPX x = fpx_zero(0);
    switch(format) {
        case F_B:
            getData(&tmp[0].b[0], addr, 1);
            x = int_to_fpx(tmp[0].sb[0]);
            break;
        case F_W:
            getData(&tmp[0].b[0], addr, 2);
            x = int_to_fpx(tmp[0].sw[0]);
            break;
        case F_L:
            getData(&tmp[0].b[0], addr, 4);
            x = int_to_fpx(tmp[0].sl);
            break;
        case F_S:
            getData(&tmp[0].b[0], addr, 4);
            x = single_to_fpx(tmp[0].l);
            break;
        case F_D: {
            QWORD b;
            getData(&tmp[0].b[0], addr, 8);
            memcpy(&b, &tmp[0].b[0], 8);
            double d;
            memcpy(&d, &b, 8);
            x = double_to_fpx(d);                   // bit conversion, a signalling NaN stays signalling
            break;
        }
        case F_X:
            getData(&tmp[0].b[0], addr, 12);
            x_from_mem(tmp, &x);
            break;
        case F_Pk:
        case F_Pd: {                                // packed decimal : exceptions of the conversion -> INEX1
            DWORD w0;
            QWORD mant;
            getData(&tmp[0].b[0], addr, 12);
            memcpy(&mant, &tmp[0].b[0], 8);
            memcpy(&w0, &tmp[2].b[0], 4);
            int sv = xf;
            xf = 0;
            x = packed_to_fpx(w0, mant);
            if (xf & XF_INEX2)
                xf = (xf & ~XF_INEX2) | XF_INEX1;
            g_read_xf |= xf;
            xf = sv;
            break;
        }
        default:
            fprintf(stderr, "from: illegal FPU format %d\n", format);
            break;
    }
    return x;
}

//
// put data to *mem with format but stay in INTEL endianness, reverse will be done later
// conversion with the rounding mode of FPCR, exceptions in xf
//
static bool Fpu_putData(FPX data, MEM *mem, BYTE format) {
    switch (format) {
        case F_B:
            mem[0].sb[0] = (int8_t)fpx_to_int(data, -128, 127, rmode());
            break;
        case F_W:
            mem[0].sw[0] = (int16_t)fpx_to_int(data, -32768, 32767, rmode());
            break;
        case F_L:
            mem[0].sl = (int32_t)fpx_to_int(data, -2147483648LL, 2147483647LL, rmode());
            break;
        case F_S:   // one mem
            mem[0].l = (DWORD)fpx_to_ieee(data, 24, 8, rmode());
            break;
        case F_D: { // two mem
            QWORD b = fpx_to_ieee(data, 53, 11, rmode());
            memcpy(&mem[0].b[0], &b, 8);
            break;
        }
        case F_X:
            if (fpx_issnan(data))
                xf |= XF_SNAN;
            data = fpx_norm(fpx_isnan(data) ? fpx_quiet(data) : data);
            x_to_mem(data, mem);
            break;
        case F_Pk:                                  // packed decimal, static k-factor (command word bits 6-0)
        case F_Pd: {                                // packed decimal, dynamic k-factor (Dn, n in bits 6-4)
            int k;
            if (format == F_Pk)
                k = System.Cpu.lastFop & 0x7F;
            else
                k = System.Cpu.R[(System.Cpu.lastFop >> 4) & 7].l & 0x7F;
            if (k & 0x40)
                k -= 0x80;                          // 7 bits signed
            DWORD w0;
            QWORD mant;
            fpx_to_packed(data, k, &w0, &mant);
            memcpy(&mem[0].b[0], &mant, 8);
            memcpy(&mem[2].b[0], &w0, 4);
            break;
        }
        default:
            fprintf(stderr, "to: illegal FPU format %d\n", format);
            break;
    }

    return false;
}

void Fpu_read_ea(const EA *ea, EAV *v, FPU_FORMAT format) {
    g_src = fpx_zero(0);
    g_read_xf = 0;
    if (pre_exc())                                  // pre-instruction exception : no read, no (An)+/-(An)
        return;
    switch (ea->imode) {
        case EA_D:                                            // direct Dn
            if (format == F_B) {
                g_src = int_to_fpx(System.Cpu.R[ea->reg].sb[0]);
            } else if (format == F_W) {
                g_src = int_to_fpx(System.Cpu.R[ea->reg].sw[0]);
            } else if (format == F_L) {
                g_src = int_to_fpx(System.Cpu.R[ea->reg].sl);
            } else if (format == F_S) {
                g_src = single_to_fpx(System.Cpu.R[ea->reg].l);
            } else System.Cpu.vector = 0xB;                       // illegal format for D
            break;
        case EA_A:                                            // direct An
            System.Cpu.vector = 0xB;
            break;
        case EA_IAI:                                        // indirect (An)+, do the inc now, as no write
            if (ea->reg == 15) {
                System.Cpu.R[15].l = v->addr.l + ((ea->isize == 1) ? 2 : ea->isize);            // force word align on SP
            } else {
                System.Cpu.R[ea->reg].l = v->addr.l + ea->isize;
            }
            g_src = Fpu_getData(v->addr.l, format);
            break;
        case EA_IAD:                                        // indirect -(An)
            System.Cpu.R[ea->reg].l = v->addr.l;                // do the dec now
        case EA_IA:                                              // indirect (An)
        case EA_IDA:                                             // indirect (d16,An)
        case EA_IDAX:                                            // indirect (d8, Xn.s, An)
        case EA_IXW:
        case EA_IXL:
        case EA_IDP:                                             // indirect (d16,PC)
        case EA_IDPX:                                            // indirect (d8, Xn.s, PC)
            g_src = Fpu_getData(v->addr.l, format);
            break;
        case EA_FP:
            g_src = fpu->X[ea->reg];
            break;
        case EA_IMM:
            System.Cpu.fc ^= 3;     // change address space
            g_src = Fpu_getData(v->addr.l, format);        // in the program space ??
            System.Cpu.fc ^= 3;     // change address space
            if (System.bus == BUS_OK) {
                System.Cpu.PC += (ea->isize == 1) ? 2 : ea->isize;
            }
            break;
        default:
            fprintf(stderr, "fpu_read_ea do a loose eas for read part : %d\n", ea->imode);
            break;
    }
    v->fdata = (long double)fpx_to_double_q(g_src);         // approximate, for the CPU core debug only
}

//
// FMOVE FPn,<ea> : conversion (exceptions, no condition codes) and write
//
void Fpu_write_ea(const EA *ea, EAV *v, FPU_FORMAT format) {
    MEM tmp[4] = {{0}};
    if (g_abort) {                                  // pre-instruction exception taken by __op_fmove2
        g_abort = 0;
        return;
    }
    Fpu_putData(g_dst, &tmp[0], format);
    op_end();                                               // a trap will be reported by the next FPU instruction
    switch (ea->imode) {
        case EA_A:
            System.Cpu.desassOne = 1;
            System.Cpu.vector = 0xB;                       // illegal format for A
            break;
        case EA_D:                                            // direct Dn
            if (format == F_B) {
                System.Cpu.R[ea->reg].sb[0] = tmp[0].sb[0];
            } else if (format == F_W) {
                System.Cpu.R[ea->reg].sw[0] = tmp[0].sw[0];
            } else if (format == F_L) {
                System.Cpu.R[ea->reg].sl = tmp[0].sl;
            } else if (format == F_S) {
                System.Cpu.R[ea->reg].l = tmp[0].l;
            } else System.Cpu.vector = 0xB;                       // illegal format for D
            break;
        case EA_IAI:                                        // indirect (An)+, as write, strange use
        case EA_IAD:                                        // indirect -(An)
        case EA_IA:                                            // indirect (An)
        case EA_IDA:                                        // indirect (d16,An)
        case EA_IDAX:                                        // indirect (d8, Xn.s, An)
        case EA_IXW:
        case EA_IXL:
            switch (format) {
                case F_B:
                    putData((BYTE *)(&tmp[0]), v->addr.l, 1);
                    break;
                case F_W:
                    putData((BYTE *)(&tmp[0]), v->addr.l, 2);
                    break;
                case F_L:
                    putData((BYTE *)(&tmp[0]), v->addr.l, 4);
                    break;
                case F_S:
                    putData((BYTE *)(&tmp[0]), v->addr.l, 4);
                    break;
                case F_D:
                    putData((BYTE *)(&tmp[0]), v->addr.l, 8);
                    break;
                case F_X:
                    putData((BYTE *)(&tmp[0]), v->addr.l, 12);
                    break;
                case F_Pk:
                case F_Pd:
                    putData((BYTE *)(&tmp[0]), v->addr.l, 12);
                    break;
                default:
                    fprintf(stderr, "write68881: unknown format %d\n", format);
            }
            break;
        default:
            fprintf(stderr, "Fpu_write_ea do a loose eas for write part : %d\n", ea->imode);
            break;
    }
    if (System.bus != BUS_OK) return;
    if (ea->imode == EA_IAD) {                          // for -(An)
        System.Cpu.R[ea->reg].l = v->addr.l;                    // adjust reg now
    } else if (ea->imode == EA_IAI) {                   // for (An)+
        if (ea->reg == 15) {
            System.Cpu.R[15].l = v->addr.l + ((ea->isize == 1) ? 2 : ea->isize);            // force word align on SP
        } else {
            System.Cpu.R[ea->reg].l = v->addr.l + ea->isize;    // adjust reg now
        }
    }
}


// for CPU space write ...
//  same first word as FSAVE in the current state: 0x0000 (NULL), 0x1F18 / 0x1F38 (IDLE 881 / 882, also with
//  a pending exception), 0x1FB4 / 0x1FD4 (BUSY 881 / 882)
//
WORD Fpu_SaveFormatWord(void) {
    if (!System.is68881)
        return 0x0000;
    return fpu_frame_format(NULL, NULL);
}


// create adjustement opf struct
void Fpu_DecodeOp0(WORD op, OPF0 *opf) {
    BYTE opclass = (op >> 13) & 0x07;
    BYTE oprx = (op >> 10) & 0x07;      // source specifier
    BYTE opry = (op >> 7) & 0x07;       // destination if needed
    BYTE opextension = op & 0x7F;
    opf->ea = 0;
    opf->vector = 0;
    opf->cycles = 0;
    switch (opclass) {
        case 0x0:       // fop Fps op Fpd -> Fpd
            opf->opf = operation(opextension);
            opf->ea = 1;     // fps & fpd, reg loaded
            opf->regs = oprx;
            opf->regd = opry;
            opf->format = F_X;
            opf->cycles = timeop(opextension);
            if (opf->opf == __op_fnil)              // unassigned opmode (or 68040 only) : F-line
                opf->vector = 0x0B;
            break;
        case 0x1:       // reserved
            opf->vector = 0x0B;
            break;
        case 0x2:       // fop Ea op Fpn -> Fpn & move constant rom, Fpn
            if (oprx == 7) {    // move constant ? check illegal later
                opf->opf = __op_fmovecr;
                opf->ea = 1;                // use Fps, Fpd code
                opf->regs = opextension;
                opf->regd = opry;
                opf->format = F_X;
                opf->cycles = 32;
            } else {            //  fop Ea op Fpn
                opf->opf = operation(opextension);
                opf->ea = 2;        // Ea, Fpd      with read Ea as a number and convert ...
                opf->regd = opry;
                opf->format = oprx;
                opf->cycles = timeop(opextension) + __conv_cycles[oprx];
                if (opf->opf == __op_fnil)          // unassigned opmode (or 68040 only) : F-line
                    opf->vector = 0x0B;
            }
            break;
        case 0x3:       // fmove Fpn to Ea
            opf->opf = __op_fmove2;         // FMOVE FPn, Ea    // read directly the reg and write to Ea as a converted number
            opf->ea = 3;                    // Fps, Ea  with write as converted number
            opf->regs = opry;
            opf->format = oprx;             // check validity later
            opf->cycles = 30 + __conv_cycles[oprx];               // average
            break;
        case 0x4:       // fmove Ea to control register
            opf->opf = __op_fmovefpcr1;     //
            opf->ea = 4;                    // use Ea, Fpd, no direct read
            opf->regd = oprx;               // register list
            opf->format = F_L;              // always 32 bits data
            opf->cycles = 30;               // average
            break;
        case 0x5:       // fmove control register to Ea
            opf->opf = __op_fmovefpcr2;
            opf->ea = 5;                    // use Fps, Ea, no direct write
            opf->regs = oprx;
            opf->format = F_L;              // always 32 bits data
            opf->cycles = 30;               // average
            break;
        case 0x6:       // fmovem Ea to fp regs
            if (((op >> 8) & 7) == 0) {      // legal encoding
                switch ((op >> 11) & 3) {       // mode
                    case 2:     // (An)+ or control ea to static MSB FP0, order 0, 1, ... increasing address
                        opf->opf = __op_fmovem1su;
                        opf->ea = 4;                // Ea, Fpd, no direct read
                        opf->regd = op & 0xFF;      // list
                        opf->format = F_X;
                        opf->cycles = 33;           // best
                        break;
                    case 3:     // (An)+ or control ea to dynamic MSB FP0 , order 0, 1, ... increasing address
                        opf->opf = __op_fmovem1du;
                        opf->ea = 4;                // Ea, Fpd, no direct read
                        opf->regd = (op >> 4) & 7;  // Dreg for list
                        opf->format = F_X;
                        opf->cycles = 47;           // best
                        break;
                    default:
                        opf->vector = 0xB;
                        break;
                }
            } else {
                opf->vector = 0xB;
            }
            break;
        case 0x7:       // fmovem fp regs to Ea
            if (((op >> 8) & 7) == 0) {     // legal encoding
                switch ((op >> 11) & 3) {       // mode
                    case 0: // static MSB FP7 to -(An), order 7, 6, ...
                        opf->opf = __op_fmovem2sd;
                        opf->ea = 5;                // Fps, Ea, no direct write
                        opf->regs = op & 0xFF;      // list
                        opf->format = F_X;
                        opf->cycles = 35;           // best
                        break;
                    case 1: // dynamic MSB FP7 to  -(An), order 7, 6, ...
                        opf->opf = __op_fmovem2dd;
                        opf->ea = 5;                // Fps, Ea, no direct write
                        opf->regs = (op >> 4) & 7;
                        opf->format = F_X;
                        opf->cycles = 49;           // best
                        break;
                    case 2: // static MSB: FP0 to control alterable ea, order 0, 1, ...
                        opf->opf = __op_fmovem2su;
                        opf->ea = 5;                // Fps, Ea, no direct write
                        opf->regs = op & 0xFF;      // list
                        opf->format = F_X;
                        opf->cycles = 35;           // best
                        break;
                    case 3: // dynamic MSB: FP0, to control alterable ea, order 0, 1, ...
                        opf->opf = __op_fmovem2du;
                        opf->ea = 5;                // Fps, Ea, no direct write
                        opf->regs = (op >> 4) & 7;
                        opf->format = F_X;
                        opf->cycles = 49;           // best
                        break;
                }
            } else {
                opf->vector = 0xB;
            }
            break;
        default:        // no more
            fprintf(stderr, "strange bug\n");
            break;
    }
}

void Fpu_Reset(void) {
    int i;
    fpu = &System.Fpu;

    feclearexcept(FE_ALL_EXCEPT);
    fesetround(FE_TONEAREST);

    fpu->FPCR.l = 0x00000000;
    fpu->FPSR.l = 0x00000000;
    fpu->FPIAR.l = 0x00000000;
    fpu->busy_reg = -1;
    fpu->pending = 0;
    fpu->taken = 0;
    g_abort = 0;
    for (i = 0; i < 8; i++) {
        set_reg(i, FPX_DEFNAN);                     // non signalling NaN, all ones
    }
    fpu->vector = 0;
    fpu->justreset = true;
}

// ----------------------------------------------------------------------------
//  Execution of general FPU instructions (moved from mc68030.c, 2026-11-26)
// ----------------------------------------------------------------------------
#include "ea30.h"
#define cpu (&System.Cpu)

static BYTE __fsize[] = {
// .D .S  .X  .P .W .D .B .P
    4, 4, 12, 12, 2, 8, 1, 12
};

// General FPU instructions (F200-F23F) in fast format: dedicated path copied from the old
// Cpu30_DoOp; __opsf_0 remains the complementary table for the extension word.
void _QOP_fpu0(const OP *ope) {
    (void)ope;
    fetch30((BYTE *) &cpu->lastFop);                          // read fpu opcode
    if (System.bus != BUS_OK) { cpu->excPre = true; return; }
    cpu->opf = &__opsf_0[cpu->lastFop];                          // get fpu complement & make adjustment
    if (cpu->opf->vector != 0) {                                 // anyway ...
        cpu->vector = cpu->opf->vector;
        cpu->PC -= 4;
        return;
    }
    switch (cpu->opf->ea) {
        case 0:             // no ea ?
            fprintf(stderr, "No Eas for an FPU op ???");
            cpu->desassOne = 1;
            break;
        case 1:             // Fps, Fpd;  used for diadic & monadic ops & constant load
            cpu->s.fdata = System.Fpu.R[cpu->opf->regs];
            cpu->opf->opf(cpu->ope);
            if (isnan(cpu->fresult)) {
//                fprintf(stderr, "NOT A NUMBER !\n");
            }
            if (System.Fpu.vector != 0) {
                cpu->vector = System.Fpu.vector;
                cpu->PC = cpu->savedPC;                // not usefull, in real the interrupt can be send much later asynchronously
            }
            break;
        case 2: {           // Ea, Fpd; for monadic & diadic ....
            EA fea = cpu->ope->eas;                      // the EA with the FPU format size
            fea.isize = __fsize[cpu->opf->format];
            if ((fea.imode == EA_A) || ((fea.imode == EA_D) && (fea.isize > 4))) {              // illegal ea
                cpu->vector = 0x0B;                 // LINE F exception
                break;
            }
            doEa30(&fea, &cpu->s, false, false);           // cals EAS, no inc, no read
            if (System.bus != BUS_OK) return;
            Fpu_read_ea(&fea, &cpu->s, cpu->opf->format);  // do the read (and the dec/inc)
            if (isnan(cpu->s.fdata)) {
//                fprintf(stderr, "NOT A NUMBER !\n");
            }
            if (System.bus != BUS_OK) return;
            cpu->opf->opf(cpu->ope);  // & do the write to reg, and correct incs
            if (System.Fpu.vector != 0) {                   // some trap to do ...
                cpu->vector = System.Fpu.vector;
                cpu->PC = cpu->savedPC;                // not usefull, in real the interrupt can be send much later asynchronously
            }
            break;
        }
        case 3: {           // Fps, Ea; for fmove Fps to Ea; only       should set FPIAR ?, Ea can be Dn if format <= Single
            EA fea = cpu->ope->ead;                      // the EA with the FPU format size
            fea.isize = __fsize[cpu->opf->format];
            if ((fea.imode == EA_A) || ((fea.imode == EA_D) && (fea.isize > 4))) {              // illegal ea
                cpu->vector = 0x0B;                 // LINE F exception
                break;
            }
            doEa30(&fea, &cpu->d, false, false);          // calc only EAD, no inc, no read
            if (System.bus != BUS_OK) return;
            cpu->opf->opf(cpu->ope);  // call __op_fmove2
            if (isnan(cpu->d.fdata)) {
//                fprintf(stderr, "NOT A NUMBER !\n");
            }
            Fpu_write_ea(&fea, &cpu->d, cpu->opf->format); // do the write to Ead, and correct incs
            if (System.bus != BUS_OK) return;
            break;
        }
        case 4: {           // Ea, Fpd; for fmove Ea to control regs; fmovem Ea to Cregs
            EA fea = cpu->ope->eas;
            fea.isize = 0;                              // the functions do the accesses themselves
            doEa30(&fea, &cpu->s, false, false);           // cals EAS, no inc, no read
            if (System.bus != BUS_OK) return;
            cpu->opf->opf(cpu->ope);  // & do the write to reg, and correct incs
            if (System.bus != BUS_OK) return;
            break;
        }
        case 5: {           // Fps, Ea; fmove control regs to Ea; fmovem Cregs to Ea
            EA fea = cpu->ope->ead;
            fea.isize = 0;                              // the functions do the accesses themselves
            doEa30(&fea, &cpu->d, false, false);           // calc only EAD, no inc, no read
            if (System.bus != BUS_OK) return;
            cpu->opf->opf(cpu->ope);  // and do the write & inc corrections
            if (System.bus != BUS_OK) return;
            break;
        }
    }
    System.dcycles += (SDWORD) cpu->opf->cycles;                              // all ok, add some cycles ;)
    System.Fpu.vector = 0;
    if (System.bus != BUS_OK)
        return;
    if (cpu->vector != 0)
        return;                                    // perhaps an operr on a .P write ?
    return;                                            // finished op
}

