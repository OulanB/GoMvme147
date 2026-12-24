//
//  fpu881.h (ex mc68881.h)
//  Mvme147 : coprocesseur MC68881/MC68882
//
//  Created by Olivier De Smet on 12/01/2017. & Claude
//

#ifndef FPU881_H
#define FPU881_H

#include "types.h"
#include "cpu30.h"

//
// MC68881 data struct
//

typedef union {
    long double x;
    struct {
        QWORD q0;
        QWORD q1;
    };
    struct {
        DWORD      l0;
        DWORD      l1;
        DWORD      l2;
        DWORD      l3;
    };
    struct {
        WORD      w0;
        WORD      w1;
        WORD      w2;
        WORD      w3;
        WORD      w4;
        WORD      w5;
        WORD      w6;
        WORD      w7;
    };
} X_x86;

//
// 68881 extended precision value, exactly as in the chip (independent of the host long double, which is a
// 64 bits double on arm64) :
//   se : bit 15 sign, bits 14-0 biased exponent (bias 16383, 0x7FFF = infinity / NaN)
//   m  : 64 bits mantissa, with the explicit integer bit (bit 63)
// in the emulated memory (big endian) : se (2 bytes), 0 (2 bytes), m (8 bytes)
//
typedef struct {
    QWORD   m;
    WORD    se;
} FPX;

typedef struct {
    long double            R[8];                        // approximate copy of X[] (host double), for the CPU core and debug only
    union {
        struct {
            struct {            // mode control
                BYTE      : 4;
                BYTE rnd  : 2;      // rounding mode
                BYTE prec : 2;      // rounding precision
            } MC;
            struct {            // Exception Enable
                BYTE inex1 : 1;     // inexact decimal input
                BYTE inex2 : 1;     // inexact operation
                BYTE dz    : 1;     // divide by zero
                BYTE unfl  : 1;     // underflow
                BYTE ovfl  : 1;     // overflow
                BYTE operr : 1;     // operand error
                BYTE snan  : 1;     // signalling not a number
                BYTE bsun  : 1;     // branch/set on unordered
            } EE;
            struct {
                WORD       : 16;
            };
        };
        WORD  w[2];
        DWORD l;
    } FPCR;

    union {
        struct {
            struct {            // Accrued exception
                BYTE       : 3;
                BYTE inex  : 1;     // inexact
                BYTE dz    : 1;     // divide by zero
                BYTE unfl  : 1;     // underflow
                BYTE ovfl  : 1;     // overflow
                BYTE iop   : 1;     // invalid operation
            } AE;
            struct {            // Exception Status
                BYTE inex1 : 1;     // inexact decimal input
                BYTE inex2 : 1;     // inexact operation
                BYTE dz    : 1;     // divide by zero
                BYTE unfl  : 1;     // underflow
                BYTE ovfl  : 1;     // overflow
                BYTE operr : 1;     // operand error
                BYTE snan  : 1;     // signalling not a number
                BYTE bsun  : 1;     // branch/set on unordered
            } ES;
            SBYTE quotient : 8;
            struct {            // Condition code
                BYTE nan : 1;       // not a number or unordered
                BYTE i   : 1;       // infinity
                BYTE z   : 1;       // zero
                BYTE n   : 1;       // negative
                BYTE     : 4;
            };
        };
        WORD  w[2];
        DWORD l;
    } FPSR;
    MEM             FPIAR;
    WORD            vector;         // vector of the pre-instruction exception taken (read by the CPU core)
    bool            justreset;      // no FPU instruction since the reset : FSAVE gives a NULL frame
    FPX             X[8];           // the floating point registers (exact 68881 extended format)
    // emulation of the concurrent execution : an FSAVE that immediately follows a long operation
    // saves a BUSY frame (the real chip is still computing), FRESTORE of this frame completes it
    int             busy_reg;       // destination register of the last operation, -1 : none
    DWORD           busy_pc;        // address of the instruction following this operation
    FPX             busy_val;       // its result
    // exceptions are reported as on the real chip : pre-instruction, at the start of the next FPU instruction
    BYTE            pending;        // vector of an enabled exception waiting for the next FPU instruction, 0 : none
    BYTE            taken;          // vector of the exception taken, not yet saved by FSAVE (handler)
    // s91: working variables of the current instruction (one FPU per CPU), not a state of the chip
    int             xf;             // exceptions of the operation, XF_xxx (fpu881.c)
    int             readXf;         // exceptions of the <ea> conversion (INEX1 for a packed decimal source)
    int             abort;          // the instruction is aborted: pre-instruction exception taken
    FPX             src;            // source operand read from <ea> by Fpu_read_ea()
    FPX             dst;            // value to write to <ea> by Fpu_write_ea() (FMOVE FPn,<ea>)
} MC68881;

void _QOP_fpu0(CPU30 *c30, const OP *ope);           // general FPU instructions (F200-F23F)
void Fpu_fscc(CPU30 *c30, const OP *ope);
void Fpu_fdbcc(CPU30 *c30, const OP *ope);
void Fpu_trapccw(CPU30 *c30, const OP *ope);
void Fpu_trapccl(CPU30 *c30, const OP *ope);
void Fpu_trapcc(CPU30 *c30, const OP *ope);
void Fpu_bcc16(CPU30 *c30, const OP *ope);
void Fpu_bcc32(CPU30 *c30, const OP *ope);
void Fpu_save(CPU30 *c30, const OP *ope);
void Fpu_restore(CPU30 *c30, const OP *ope);

void Fpu_read_ea(CPU30 *c30, const EA *ea, EAV *v, FPU_FORMAT format);
void Fpu_write_ea(CPU30 *c30, const EA *ea, EAV *v, FPU_FORMAT format);

WORD Fpu_SaveFormatWord(CPU30 *c30);

void Fpu_DecodeOp0(WORD op, OPF0 *opf);

void Fpu_Reset(CPU30 *c30);

#endif /* FPU881_H */
