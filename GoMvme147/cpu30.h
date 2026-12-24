//
//  cpu30.h
//  Mvme147: 68030 state (MC680x0), instruction descriptors, core API
//
//  Created by Olivier De Smet on 12/10/2026. & Claude
//

#ifndef CPU30_H
#define CPU30_H

#include "types.h"
#include "bus.h"

#include <fenv.h>

#define EA_DATA 0x1
#define EA_MEMORY 0x2
#define EA_CONTROL 0x4
#define EA_ALTERABLE 0x8

//
// CPU state
//
typedef enum CPU_STATE {
    EXCEPTION,
    NORMAL,
    STOP,
    HALT
} CPU_STATE;

//
// struct for mem acces as byte, word, double word, float, double and extended
//

typedef union MEM8 {
    SQWORD sq;
    QWORD q;
    SDWORD sl[2];
    DWORD l[2];
    SWORD sw[4];
    WORD w[4];
    SBYTE sb[8];
    BYTE b[8];
} MEM8;

typedef union MEM {
    SDWORD sl;
    DWORD l;
    SWORD sw[2];
    WORD w[2];
    SBYTE sb[4];
    BYTE b[4];
} MEM;

typedef struct FSINGLE_BE {         // intel format in host memory 32 bits 4 bytes
    union {
        float value;
        struct {
            DWORD fraction : 23;
            BYTE  exponent :  8;
            BYTE  sign     :  1;
        };
    };
} FSINGLE_BE;
typedef struct FSINGLE_LE {         // moto format in emulated memory 32 bits 4 bytes
    union {
//        float value;
        struct {
            BYTE  sign     :  1;
            BYTE  exponent :  8;
            DWORD fraction : 23;
        };
    };
} FSINGLE_LE;
typedef struct FDOUBLE_BE {         // intel format in host memory 64 bits 8 bytes
    union {
        double value;
        struct {
            QWORD fraction : 52;
            WORD  exponent : 11;
            BYTE  sign     :  1;
        };
    };
} FDOUBLE_BE;
typedef struct FDOUBLE_LE {         // moto format in emulated memory 64 bits 8 bytes
    union {
//        double value;
        struct {
            BYTE  sign     :  1;
            WORD  exponent : 11;
            QWORD fraction : 52;
        };
    };
} FDOUBLE_LE;
typedef struct FEXTENDED_BE {           // intel format in host memory 128 bits 16 bytes
    union {
        long double value;
        struct {
            QWORD mantissa : 64;
            WORD  exponent : 15;
            BYTE  sign     :  1;
            QWORD pad      : 48;
        };
    };
} FEXTENDED_BE;
typedef struct FEXTENDED_LE {           // moto format in emulated memory 96 bits 12 bytes
    BYTE  sign     :  1;
    WORD  exponent : 15;
    WORD  pad      : 16;
    long  mantissa : 64;
} FEXTENDED_LE;

//
// Effective address modes
//
typedef enum {
    EA_NONE,        //  0
    EA_CST,            //  1 #cste in opcode
    EA_D,            //  2 Dn
    EA_A,            //  3 An
    EA_IA,            //  4 (An)
    EA_IAI,            //  5 (An)+
    EA_IAD,            //  6 -(An)
    EA_IDA,            //  7 (d16,An)
    EA_IDAX,        //  8 (d8,An,Xn)
    EA_IXW,            //  9 (xxxx).W
    EA_IXL,            // 10 (xxxxxxxx).L
    EA_IDP,            // 11 (d16,PC) as source        read in program space
    EA_IDPX,        // 12 (d8,PC,Xn) as source      read in program space
    EA_IMM,            // 13 #IMM as source
    EA_CCR,            // 14 for ,CCR
    EA_SR,            // 15 for ,SR
    EA_USP,            // 16 for MOVE from/to USP
    EA_MOVEM,        // 17 only for disassembler
    EA_BCC,            // 18 for Bcc, 8, 16 or 32 bits displacement
    EA_DBCC,        // 19 for DBcc 16 bits displacement
    EA_MOVEC,        // 20 for debugger movec Register control
    EA_MOVES,       // 21 for moves
    EA_IDAX20,      // 22 (d8/bd,An,Xn.isze*scale)  replace EA_IDAX at table generation
    EA_IDPX20,      // 23 (d8/bd,PC,Xn.size*scale)  replace EA_IDPX at table generation
    EA_FP,          // 24 FPn
    EA_FCR,         // 25 FPIAR, FPSR, FPCR mask in reg
    EA_FMOVEMSU,    // 26 FMOVEM static FP0 -> FP7 in reg
    EA_FMOVEMSD,    // 27 FMOVEM static FP7 -> FP0 in reg
    EA_FMOVEMDU,    // 28 FMOVEM dynamic FP0 -> FP7 with reg
    EA_FMOVEMDD,    // 29 FMOVEM dynamic FP7 -> FP0 with reg
    EA_FMOVECR,     // 30 FMOVECR constant rom offset in reg
    EA_FMOVEFPCR,   // 31 FMOVEFPCR control register mask in reg
    EA_FBCC16,      // 32 (dis) for coprocessor
    EA_FBCC32,      // 33 (dis) for coprocessor
    EA_PREG,        // 34 for PMMU & 30+
    EA_IM,          // 35 ([bd,An,Xn,od) ([bd,An,Xn],od) sub of EA_IDAX ???
    EA_IP,          // 36 ([bd,An,Xn,od) ([bd,An,Xn],od) sub of EA_IDPX ???
} EA_MODE;

//
// EA descriptor: decoded once and for all in the tables (read-only
// during execution, except, for now, the FPU/PMMU adjustments made on
// the cpu->ope copy)
//
typedef struct EA {
    BYTE imode;                 // mode of EA (EA_MODE)
    BYTE qual;                  // qualification : B3:data, B2:memory, B1:control, B0:alterable
    BYTE reg;                   // reg number, 0-15 for integer regs, 0-7 for fp regs (sometimes a constant)
    BYTE isize;                 // .BWL of EA (1, 2, 4, 8 for integer)  0:.L 1:.S 2:.X 3:.P 4:.W 5:D 6:.B 7:.Pdk-factor for FPU
} EA;                           // 4 bytes; the opcode constant is in OP.imm

//
// value of an EA while an instruction executes (cpu->s, cpu->d)
//
typedef struct EAV {
    MEM addr;                   // addr of EA
    union {
        struct {
            MEM data;                   // value at (addr) of EA
            MEM data2;
        };
        long double fdata;          // value if float ? should stay with data see PMOVE
    };
} EAV;

struct OP;
struct OPP0;

typedef void (*Top68k)(CPU30 *, const struct OP *);


//
// Instruction table entry (read-only after Cpu30_InitOps), 32 bytes:
// two entries per cache line. Built by Cpu30_InitOps from the decode
// descriptor (OPD, cpu30_decode.c), which also keeps what is only needed for decoding (sd, quick).
//
typedef struct __attribute__((aligned(32))) OP {
    Top68k op;                  // fast function executed (_QG_, _QOP_, _QOP_fpu0, _QOP_pmmu0)
    Top68k gop;                 // operation called by the generated fast functions (_QG_)
    EA eas;                     // EA source, read or calc (LEA, PEA, JSR)
    EA ead;                     // EA destination
    SWORD cycles;               // may be negative (-2: -(Ay),-(Ax) forms, compensated by the EAs)
    SBYTE imm;                  // opcode constant (TRAP #n, ADDQ/SUBQ, Bcc d8, shifts),
                                // sign-extended into cpu->s.data at the start of the instruction
    BYTE vector;                // decoding: 0, 8 (privileged), 4 (illegal), 10, 11 (A/F lines); the vector
                                // of the current instruction is cpu->vector
    bool reas;                  // read eas before (after calc)
    bool read;                  // read ead before
    bool wead;                  // write back result to ead (initial value of cpu->wead)
} OP;

_Static_assert(sizeof(EA) == 4, "EA : 4 octets");
_Static_assert(sizeof(OP) == 32, "OP : 32 octets");

extern OP __ops[65536];



// only for fpu operation word code 000

typedef enum {
    F_L,        // long word integer            .L       4 bytes
    F_S,        // single precision real        .S       4 bytes
    F_X,        // extended precision real      .X      12 bytes
    F_Pk,       // packed (static k factor ?)   .P      12 bytes too
    F_W,        // word integer                 .W       2 vytes
    F_D,        // double precision real        .D       8 bytes
    F_B,        // byte integer                 .B       1 byte
    F_Pd        // packed (dynamic k factor ?)  .P      12 bytes
} FPU_FORMAT;

// for fpu operation word code 000

typedef struct {
    FPU_FORMAT format;          // for an Ea (s or d)
    BYTE ea;                    // kind of ea 0: no, 1: Fps, Fpd 2: Ea,Fpd 3: Fps,Ea 4: 5: ...
    BYTE regs;
    BYTE regd;
// common
    Top68k opf;
    BYTE vector;
    SWORD cycles;
// for quick
    bool quick;
} OPF0;

extern OPF0 __opsf_0[65536];    // opf for class 0  for FPU

// for pmmu operation word code 000

typedef struct OPP0 {
    BYTE ea;                    // 0 : no ea; 1: only eas; 2 : eas, newEA; 3 : newEA, eas
    EA newEa;                   // for pmove
    BYTE mode;                  // 10 - 12 : for PFLUSH, preg for PLOAD, level for PTEST
    BYTE rw;                    //       9 : for PFLUSH
    BYTE mask;                  //  5 -  8 : for PFLUSH, areg for PTEST
    BYTE fc;                    //  0 -  4 : for PFLUSH, num for PLOAD, reg for PVALID
    BYTE vector;                // to detect Line f & others
    BYTE eaclass;               // to detect legal ea
    SWORD cycles;
// common
    Top68k opp;
// for quick
    bool quick;
    BYTE reg;
} OPP0;

extern OPP0 __opsp_0[65536];    // opp for class 0  for PPMU & 30 & 40 MMU

typedef union {
    BYTE b[8];
    QWORD qw;
    struct {
        DWORD dw0;
        DWORD dw1;
    };
    struct {
        unsigned  ta   :32;         // DO NOT USE ANYTHING ELSE THAN UNSIGNED !!!
        unsigned  dt   : 2;
        unsigned       :14;
        unsigned  limit:16;
    };
} P30RPR;

//
// s89: interrupt input of one CPU, the only interrupt state the CPU loop reads. Written by
// the board: `changed` through Io_IrqChanged() (a source, a mask, a level or a vector
// changed), level and vector by Io_Interrupt() when the CPU looks at its input.
// Per CPU: with several CPUs the board chooses which one to interrupt.
//
typedef struct CPU_IRQ {
    // s89b: the three states tested before every instruction are read as one 32-bit word
    union {
        DWORD   attention;                      // != 0: the CPU must look at its input
        struct {
            bool changed;                       // level / vector to be recomputed by Io_Interrupt()
            BYTE level;                         // IPL lines (0 = no interrupt pending)
            BYTE last;                          // level seen at the previous instruction (edge of level 7)
            BYTE unused;                        // always 0
        };
    };
    BYTE        vector;                         // vector supplied by the IACK cycle
} CPU_IRQ;

//
// MC68000 data struct
//
typedef struct MC680x0 {
    DWORD        PC;                                // program counter
    MEM            R[19];                            // data registers D then A, then USP, ISP and MSP for > 68010
    union {
        WORD sr;                                // status register as a whole
        BYTE r[2];                                // bytes of the sr
        struct {                                // bits of the sr
            BYTE C   : 1;
            BYTE V   : 1;
            BYTE Z   : 1;
            BYTE N   : 1;
            BYTE X   : 1;
            BYTE     : 3;
            BYTE MASK: 3;
            BYTE     : 1;
            BYTE M   : 1;                       // 68020++
            BYTE S   : 1;
            BYTE T0  : 1;
            BYTE T1  : 1;                       // 68020++
        };
    } SR;
    WORD        SRmask;
    DWORD       CACRmaskR;
    DWORD       CACRmaskW;
    WORD        lastOp;                         // last integer op
    WORD        lastFop;                        // last fpu op
    WORD        lastPop;                        // last ppmu op
    BYTE        SSP;                            // current S state with M for 20
    BYTE        lastVector;                        // last exception vector
    DWORD       excCount;                          // exceptions taken (debugger: stop on vector)
    CPU_IRQ     irq;                            // interrupt input (s89), kept by a CPU reset
    BYTE        fc;                             // fc code
    BYTE        reset;                            // output reset line

    WORD        ssw;                            // special status word for 680x0
    
    DWORD        VBR;                            // for 68010+
    BYTE        SFC;                            // for 68010+
    BYTE        DFC;                            // for 68010+
    DWORD       CAAR;                           // for 68020,30
    DWORD       CACR;                           // for 68020+
    union {
        DWORD l;
        struct {
            BYTE fc_mask : 3;
            BYTE         : 1;
            BYTE fc_base : 3;
            BYTE         : 1;
            BYTE rwm     : 1;
            BYTE rw      : 1;
            BYTE ci      : 1;
            BYTE         : 4;
            BYTE e       : 1;
            BYTE la_mask : 8;
            BYTE la_base : 8;
        };
    } TT0;
    bool TT0_e;
    BYTE TT0_fc_Nmask;
    BYTE TT0_fc_baseNmask;
    DWORD TT0_la_Nmask;
    DWORD TT0_la_baseNmask;
    union {
        DWORD l;
        struct {
            BYTE fc_mask : 3;
            BYTE         : 1;
            BYTE fc_base : 3;
            BYTE         : 1;
            BYTE rwm     : 1;
            BYTE rw      : 1;
            BYTE ci      : 1;
            BYTE         : 4;
            BYTE e       : 1;
            BYTE la_mask : 8;
            BYTE la_base : 8;
        };
    } TT1;
    bool TT1_e;
    BYTE TT1_fc_Nmask;
    BYTE TT1_fc_baseNmask;
    DWORD TT1_la_Nmask;
    DWORD TT1_la_baseNmask;

    
    P30RPR      CRP;                            // for 68030
    P30RPR      SRP;                            // for 68030+
    union {
        WORD w;
        struct {
            BYTE n    : 3;
            BYTE      : 3;
            BYTE t    : 1;
            BYTE      : 1;
            BYTE      : 1;
            BYTE m    : 1;
            BYTE i    : 1;
            BYTE wr   : 1;
            BYTE      : 1;
            BYTE s    : 1;
            BYTE l    : 1;
            BYTE b    : 1;
        };
    } MMUSR;                                   // for 68030+
    union {
        struct {
            unsigned tid   : 4;
            unsigned tic   : 4;
            unsigned tib   : 4;
            unsigned tia   : 4;
            unsigned is    : 4;
            unsigned ps    : 4;
            unsigned fcl   : 1;
            unsigned sre   : 1;
            unsigned       : 5;
            unsigned e     : 1;
        };
        WORD w[2];
        DWORD l;
    } TC;                                       // for 68030+
    DWORD       pageSize;
    DWORD       pageMask;
    CPU_STATE    state;                            // cpu state
    const OP    *ope;                           // current instruction: entry of __ops (read-only)
    const OPF0  *opf;                           // FPU complement (extension word): entry of __opsf_0
    const OPP0  *opp;                           // PMMU complement (extension word): entry of __opsp_0
    OP          opx;                            // working copy, only for PMMU instructions
                                                // (EAs rearranged according to the extension word), ope points to it

    // state of the current instruction (initialised at the start of each instruction)
    EAV         s;                              // source EA: address and value
    EAV         d;                              // destination EA: address and value
    union {
        struct {
            MEM result;                         // result
            MEM result2;
        };
        long double fresult;                    // result if float ? should stay with data see PMOVE
    };
    BYTE        vector;                         // exception vector of the current instruction (0: none)
    bool        wead;                           // write the result to the EA (eas if sd, ead otherwise)
    bool        excPre;                         // exception before the instruction starts (failed read
                                                // of the FPU/PMMU extension word): read then cleared by exception30

    
    MEM         savedR[19];                            // data registers D then A, then USP, ISP and MSP for > 68010
    DWORD       savedPC;
    WORD        savedSR;

    bool        desassOk;
    BYTE        desassOne;
    
    bool        readyAlt;
    // s92 (SMP step 1): bus access state and cycle count of the current instruction, ex SYSTEM
    SDWORD      dcycles;                        // cycles of the current "instruction"
    BUS_STATE   bus;                            // result of the last bus access (bus error & all)
    DWORD       lastMEM;                        // address and type of the access of the last fault
    BYTE        lastRW;
    
} MC680x0;

//
// Core API
//
// cpu30_decode.c
void Cpu30_InitOps(void);                       // tables __ops, __opsf_0, __opsp_0 (once)
// cpu30_exec.c
void Cpu30_Reset(CPU30 *c30);
int Cpu30_DoOp(CPU30 *c30);                           // one instruction (single step, debug)
#ifdef CPU30_MT                                               // s98: cpu30_mt.c, renamed Cpu30_xxx_mt (see smp.h)
struct SMP_MT;
void Cpu30_RunFor(CPU30 *c30, int64_t cycles, struct SMP_MT *mt);
void Cpu30_RunSecondary(CPU30 *c30, uint64_t cycles, const bool *run, struct SMP_MT *mt);
#else
void Cpu30_RunFor(CPU30 *c30, int64_t cycles);              // main loop
bool Cpu30_RunSecondary(CPU30 *c30, uint64_t cycles, const bool *run, bool debug);  // s95: turn of a secondary CPU (smp.c)
#endif
bool Cpu30_RunForDebug(CPU30 *c30, int64_t cycles);         // same loop with the debugger hooks (debugger.c)
extern const char *(*Disasm_Symbol)(DWORD addr, BYTE fc, DWORD *off);   // cpu30_disasm.c: symbol hook
// cpu30_ops.c
void Cpu30_UpdateSSP(CPU30 *c30);                     // A7 according to S and M
// cpu30_debug.c
void Cpu30_DumpRam(void);
// cpu30_disasm.c
DWORD Cpu30_Disassemble(DWORD start, BYTE fc, char *out, bool view);

#endif /* CPU30_H */
