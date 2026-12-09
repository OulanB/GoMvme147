//
//  cpu30_disasm.c
//  Mvme147: 680x0 + FPU + PMMU disassembler
//
//  Created by Olivier De Smet on 18/02/2014. & Claude
//

#include <stdio.h>
#include <stdlib.h>

//
//   680x0 CPU disassembler + FPU
//

#include "system.h"

static BYTE __disFc;


//
// extension word data struct for extended addressing mode
//
typedef union EXTW {
    WORD w;
    struct {
        union {
            BYTE d8   : 8;
            struct {
                BYTE iis  : 3;
                BYTE      : 1;
                BYTE bdsz : 2;
                BYTE is   : 1;
                BYTE bs   : 1;
            };
        };
        BYTE f    : 1;
        BYTE sc   : 2;
        BYTE wl   : 1;
        BYTE reg  : 3;
        BYTE da   : 1;
    };
} EXTW;

#define TAB_SKIP    8

// #define _T(_x) _x

static char * hex = "0123456789ABCDEF";

static char * format_F[] =
{
    ".L ", ".S ", ".X ", ".P ", ".W ", ".D ", ".B ", ".P "
};
static BYTE size_F[] =
{
      4,     2,    12,    12,     2,     8,     1,     12
};

static char * size_T[] =
{
    " ", ".B ", ".W ", ".3 ", ".L "
};

static char * condcode_T[] =
{
    "T", "F", "HI", "LS", "CC", "CS", "NE", "EQ",
    "VC", "VS", "PL", "MI", "GE", "LT", "GT", "LE"
};
static char * condcodeDB_T[] =
{
    "T", "RA", "HI", "LS", "CC", "CS", "NE", "EQ",
    "VC", "VS", "PL", "MI", "GE", "LT", "GT", "LE"
};
static char * condcode_F[] =
{
       "F",  "EQ", "OGT", "OGE", "OLT", "OLE", "OGL",  "OR",
      "UN", "UEQ", "UGT", "UGE", "ULT", "ULE",  "NE",   "T",
      "SF", "SEQ",  "GT",  "GE", "LT",   "LE",  "GL", "GLE",
    "NGLE", "NGL", "NLE", "NLT", "NGE", "NGT", "SNE",  "ST"
};
static char * condcode_P[] =
{
       "BS",  "BC", "LS", "LC", "SS", "SC", "AS",  "AC",
      "WS", "WC", "IS", "IC", "GS", "GC",  "CS",   "CC",
      "n/a", "n/a",  "n/a",  "n/a", "n/a",   "n/a",  "n/a", "n/a",
    "n/a", "n/a",  "n/a",  "n/a", "n/a",   "n/a",  "n/a", "n/a",
    "n/a", "n/a",  "n/a",  "n/a", "n/a",   "n/a",  "n/a", "n/a",
    "n/a", "n/a",  "n/a",  "n/a", "n/a",   "n/a",  "n/a", "n/a"
};

static char * opcode_T[] =
{
    "ABCD", "ADD", "ADDA", "ADDI", "ADDQ", "ADDX", "AND", "ANDI",
    "ASL", "ASR", "B", "BCHG", "BCLR", "BRA", "BSET", "BSR",
    "BTST", "CHK", "CLR", "CMP", "CMPA", "CMPI", "CMPM", "DB",
    "DIVS", "DIVU", "EOR", "EORI", "EXG", "EXT", "ILLEGAL", "JMP",
    "JSR", "LEA", "LINK", "LSL", "LSR", "MOVE", "MOVEA", "MOVEM",
    "MOVEP", "MOVEQ", "MULS", "MULU", "NBCD", "NEG", "NEGX", "NOP",
    "NOT", "OR", "ORI", "PEA", "RESET", "ROL", "ROR", "ROXL",
    "ROXR", "RTD", "RTE", "RTR", "RTS", "SBCD", "SCC", "STOP", "SUB",
    "SUBA", "SUBI", "SUBQ", "SUBX", "SWAP", "TAS", "TRAP", "TRAPV",
    "TST", "UNLK", "LINEA", "LINEF",
    "MOVEC", "MOVES",
    "BFCHG", "BFCLR", "BFEXTS", "BFEXTU", "BFFFO", "BFINS", "BFSET", "BFTST",
    "CALLM", "CAS", "CAS2", "CHK2", "CMP2", "EXTB", "PACK",  "RTM",
    "TRAPCC", "UNPK", "MULU.L", "DIVU.L",
    "FOP0", "FOP1", "FB", "FB", "FSAVE", "FRESTORE", "FNOP",
    "PB", "PB", "PDB", "PS", "PTRAP", "PTRAP", "PTRAP",
    "PSAVE", "PRESTORE", "MPU_OP_0",
    "PFLUSH", "PFLUSHA", "PFLUSHS", "PLOADR", "PLOADW", "PVALID", "PMOVE", "PMOVEFD",
    "PTESTR", "PTESTW", "PLUSHR"
};

static char *fpu_crreg[] =
{
    "none", "FPIAR", "FPSR", "FPSR|FPIAR", "FPCR", "FPCR|FPIAR", "FPCR|FPSR", "FPCR|FPSR|FPIAR"
};

static char *mmu30_reg[] =
{
    "TC", "n/a", "SRP", "CRP",               // 0
    "MMUSR", "TT0", "TT1"                      // 4
};
static BYTE mmu30_reg_isize[] = {               // in bytes
    4, 8, 8, 8, 2, 4, 4                      // 0
};

static char *pmmu_reg[] =
{
    "TC", "DRP", "SRP", "CRP", "CAL", "VAL", "SCC", "AC",               // 0
    "BAD0", "BAD1", "BAD2", "BAD3", "BAD4", "BAD5", "BAD6", "BAD7",     // 8
    "BAC0", "BAC1", "BAC2", "BAC3", "BAC4", "BAC5", "BAC6", "BAC7",     // 16
    "PSR", "PCR"                                                        // 24
};
static BYTE pmmu_reg_isize[] = {
    2, 8, 8, 8, 1, 1, 1, 2, // 0
    2, 2, 2, 2, 2, 2, 2, 2, // 8
    2, 2, 2, 2, 2, 2, 2, 2, // 16
    2, 2                    // 24
};

static char *pmmu_reg_size[] = {
   ".0", ".B", ".W", ".3", ".L", ".5", ".6", ".7", ".Q"
};

static char *fpu_crom[] =
{
    "PI",  "$01", "$02", "$03", "$04", "$05", "$06", "$07", "$08", "$09", "$0A", "Log10(2)", "e", "Log2(e)", "Log10(e)", "0.0",
    "$10", "$11", "$12", "$13", "$14", "$15", "$16", "$17", "$18", "$19", "$1A", "$1B", "$1C", "$1D", "$1E", "$1F",
    "$20", "$21", "$22", "$23", "$24", "$25", "$26", "$27", "$28", "$29", "$2A", "$2B", "$2C", "$2D", "$2E", "$2F",
    "ln(2)", "ln(10)", "100", "10^1", "10^2", "10^4", "10^8","10^16", "10^32", "10^64", "10^128", "10^256", "10^512", "10^1024", "10^2048", "10^4096"
};

typedef enum {
    O_ABCD, O_ADD, O_ADDA, O_ADDI, O_ADDQ, O_ADDX, O_AND, O_ANDI,
    O_ASL, O_ASR, O_BCC, O_BCHG, O_BCLR, O_BRA, O_BSET, O_BSR,
    O_BTST, O_CHK, O_CLR, O_CMP, O_CMPA, O_CMPI, O_CMPM, O_DBCC,
    O_DIVS, O_DIVU, O_EOR, O_EORI, O_EXG, O_EXT, O_ILLEGAL, O_JMP,
    O_JSR, O_LEA, O_LINK, O_LSL, O_LSR, O_MOVE, O_MOVEA, O_MOVEM,
    O_MOVEP, O_MOVEQ, O_MULS, O_MULU, O_NBCD, O_NEG, O_NEGX, O_NOP,
    O_NOT, O_OR, O_ORI, O_PEA, O_RESET, O_ROL, O_ROR, O_ROXL,
    O_ROXR, O_RTD, O_RTE, O_RTR, O_RTS, O_SBCD, O_SCC, O_STOP, O_SUB,
    O_SUBA, O_SUBI, O_SUBQ, O_SUBX, O_SWAP, O_TAS, O_TRAP, O_TRAPV,
    O_TST, O_UNLK, O_LINEA, O_LINEF,
    O_MOVEC, O_MOVES,
    O_BFCHG, O_BFCLR, O_BFEXTS, O_BFEXTU, O_BFFFO, O_BFINS, O_BFSET, O_BFTST,
    O_CALLM, O_CAS, O_CAS2, O_CHK2, O_CMP2, O_EXTB, O_PACK, O_RTM,
    O_TRAPCC, O_UNPK, O_MULL, O_DIVL,
    O_FPU_OP_0, O_FPU_OP_1, O_FPU_bcc16, O_FPU_bcc32, O_FPU_save, O_FPU_restore, O_FPU_nop,
    O_PBcc16, O_PBcc32, O_PDBcc, O_PScc, O_PTRAPcc, O_PTRAPcc16, O_PTRAPcc32,
    O_PSAVE, O_PRESTORE, O_MPU_OP_0,
    O_PFLUSH, O_PFLUSHA, O_PFLUSHS, O_PLOADR, O_PLOADW, O_PVALID, O_PMOVE, O_PMOVEFD,
    O_PTESTR, O_PTESTW, O_PLUSHR
} O_CODE;

static char * opcode_F[] = {
    "FMOVE", "FINT", "FSINH", "FINTRZ", "FSQRT", "FOP05", "FLOGNP1", "FOP07",
    "FETOXM1", "FTANH", "FATAN", "FOP0B", "FASIN", "FATANH", "FSIN", "FTAN",
    "FETOX", "FTWOTOX", "FTENTOX", "FOP13", "FLOGN", "FLOG10", "FLOG2", "FOP17",
    "FABS", "FCOSH", "FNEG", "FOP1B", "FACOS", "FCOS", "FGETEXP", "FGETMAN",
    "FDIV", "FMOD", "FADD", "FMUL", "FSDIV", "FREM", "FSCALE", "FSMUL",
    "FSUB", "FOP29", "FOP2A", "FOP2B", "FOP2C", "FOP2D", "FOP2E", "FOP2F",
    "FSINCOS", "FSINCOS", "FSINCOS", "FSINCOS", "FSINCOS", "FSINCOS", "FSINCOS", "FSINCOS",
    "FCMP", "FOP39", "FTST", "FOP3B", "FOP3C", "FOP3D", "FOP3E", "FOP3F",
    "FOP40", "FOP41", "FOP42", "FOP43", "FOP44", "FOP45", "FOP46", "FOP47",
    "FOP48", "FOP49", "FOP4A", "FOP4B", "FOP4C", "FOP4D", "FOP4E", "FOP4F",
    "FOP50", "FOP51", "FOP52", "FOP53", "FOP54", "FOP55", "FOP56", "FOP47",
    "FOP58", "FOP59", "FOP5A", "FOP5B", "FOP5C", "FOP5D", "FOP5E", "FOP5F",
    "FOP60", "FOP61", "FOP62", "FOP63", "FOP64", "FOP65", "FOP66", "FOP67",
    "FOP68", "FOP69", "FOP6A", "FOP6B", "FOP6C", "FOP6D", "FOP6E", "FOP6F",
    "FOP70", "FOP71", "FOP72", "FOP73", "FOP74", "FOP75", "FOP76", "FOP77",
    "FOP78", "FOP79", "FOP7A", "FOP7B", "FOP7C", "FOP7D", "FOP7E", "FOP7F",
//   128       129        130   131    132      133
    "FMOVEM", "FMOVECR", "FS", "FDB", "FTRAP", "FB"
};

static char * opcode_P[] = {
    "PMOVE", "PB", "PDB", "PSAVE", "PRESTORE"
};

typedef struct {
    EA_MODE imode;              // mode of EA
    BYTE reg;                   // reg number
    BYTE isize;                 // .BWL of EA (1 2 4)       // in byte
    BYTE fsize;                 // 0:.L 1:.S 2:.X 3:.P 4:.W 5:.D 6:.B 7:.P 8:nothing
    MEM addr;                   // addr of EA
    MEM data;                   // value at (addr) of EA
    BYTE calc;                  // only for disasm
} EADIS;

typedef struct {
    EADIS eas;            // EA source
    EADIS ead;            // EA destination
    bool easd;          // EA source is also EA destination
    BYTE vector;        // exception vector if needed
    O_CODE op;          // OP
    bool fpu;           // is an fpu op ?
    BYTE fop;           // 0 to 127
    BYTE fsize;         // 0:.L 1:.S 2:.X 3:.P 4:.W 5:.D 6:.B 7:.P 8:nothing
    // bool mpu;           // is an mpu op ?
    // BYTE mop;           // 0 ...
    // BYTE msize;
//    BYTE fmode;
} OPDIS;

typedef struct {
    DWORD    addr;
    char    *label;
} LABEL;

// fixed labels (none for the MVME147: the old table came from an Atari ST and could name
// MVME147 addresses wrongly); kernel symbols come from the debugger (Disasm_Symbol below)
static LABEL Labels[] = {
    {0, NULL}
};

static const int nLabels = 0;


//################
//#
//#    Low level subroutines
//#
//################
//
// find a label
//
static int find_labell (DWORD addr) {
    WORD i,j;
    
    j = -1;
    for (i = 0; i< nLabels; i++) {
        if (Labels[i].addr == addr) j = i;
    }
    return j;
}
static int find_labelw (WORD addrw) {
    WORD i,j;
    DWORD addr;
    
    addr = addrw;
    if (addrw & 0x8000) addr += 0xFFFF0000;
    j = -1;
    for (i = 0; i< nLabels; i++) {
        if (Labels[i].addr == addr) j = i;
    }
    return j;
}

static char * append_str (char * szBuf, char * szStr) {
    while ((*szBuf = *szStr++))
        szBuf++;
    return szBuf;
}

static char * append_dec (char * szBuf, WORD data) {
    if ((data / 10) != 0) {
        *szBuf++ = hex[data/10];
        data = data % 10;
    }
    *szBuf++ = hex[data];
    return szBuf;
}

static char * append_word (char * szBuf, WORD data) {
    *szBuf++ = '$';
    *szBuf++ = hex[data >> 12];
    *szBuf++ = hex[(data & 0x0F00) >> 8];
    *szBuf++ = hex[(data & 0x00F0) >> 4];
    *szBuf++ = hex[data & 0x000F];
    *szBuf = 0;
    return szBuf;
}
static char * append_daword (char * szBuf, WORD data) {
    *szBuf++ = hex[data >> 12];
    *szBuf++ = hex[(data & 0x0F00) >> 8];
    *szBuf++ = hex[(data & 0x00F0) >> 4];
    *szBuf++ = hex[data & 0x000F];
    *szBuf = 0;
    return szBuf;
}

static char * append_sword (char * szBuf, WORD data) {
    if (data >= 0x8000) {
        *szBuf++ = '-';
        data = -data;
    }
    *szBuf++ = '$';
    if (data > 0x0FFF) {
        *szBuf++ = hex[data >> 12];
        *szBuf++ = hex[(data & 0x0F00) >> 8];
        *szBuf++ = hex[(data & 0x00F0) >> 4];
        *szBuf++ = hex[data & 0x000F];
    } else if (data > 0x00FF) {
        *szBuf++ = hex[(data & 0x0F00) >> 8];
        *szBuf++ = hex[(data & 0x00F0) >> 4];
        *szBuf++ = hex[data & 0x000F];
     } else if (data > 0x000F) {
        *szBuf++ = hex[(data & 0x00F0) >> 4];
        *szBuf++ = hex[data & 0x000F];
    } else *szBuf++ = hex[data & 0x000F];
    *szBuf = 0;
    return szBuf;
}

static char * append_byte (char * szBuf, BYTE data) {
    *szBuf++ = '$';
    *szBuf++ = hex[data >> 4];
    *szBuf++ = hex[data & 0x0F];
    *szBuf = 0;
    return szBuf;
}

static char * append_sbyte (char * szBuf, BYTE data) {
    if (data >= 0x80) {
        *szBuf++ = '-';
        data = -data;
    }
    *szBuf++ = '$';
    if (data > 0x0F) *szBuf++ = hex[data >> 4];
    *szBuf++ = hex[data & 0x0F];
    *szBuf = 0;
    return szBuf;
}

static char * append_dword (char * szBuf, DWORD data) {
    *szBuf++ = '$';
    *szBuf++ = hex[data >> 28];
    *szBuf++ = hex[(data & 0x0F000000) >> 24];
    *szBuf++ = hex[(data & 0x00F00000) >> 20];
    *szBuf++ = hex[(data & 0x000F0000) >> 16];
    *szBuf++ = hex[(data & 0x0000F000) >> 12];
    *szBuf++ = hex[(data & 0x00000F00) >>  8];
    *szBuf++ = hex[(data & 0x000000F0) >>  4];
    *szBuf++ = hex[data  & 0x0000000F];
    *szBuf = 0;
    return szBuf;
}
// symbol hook (debugger.c): name of the symbol at or before addr for the code space fc,
// with the offset; NULL if none. Used for branch targets, (d16,PC) and absolute .L addresses.
const char *(*Disasm_Symbol)(DWORD addr, BYTE fc, DWORD *off) = NULL;

static char * append_sym (char * szBuf, DWORD data) {
    if (Disasm_Symbol == NULL)
        return szBuf;
    DWORD off;
    const char *name = Disasm_Symbol(data, __disFc, &off);
    if (name == NULL)
        return szBuf;
    *szBuf++ = ' ';
    *szBuf++ = '<';
    for (int i = 0; name[i] && i < 40; i++)
        *szBuf++ = name[i];
    if (off) {
        *szBuf++ = '+';
        *szBuf++ = '$';
        int shift = 28;
        while (shift > 0 && ((off >> shift) & 0xF) == 0) shift -= 4;
        for (; shift >= 0; shift -= 4) *szBuf++ = hex[(off >> shift) & 0xF];
    }
    *szBuf++ = '>';
    *szBuf = 0;
    return szBuf;
}

static char * append_pc (char * szBuf, DWORD data) {
    *szBuf++ = '$';
    if (data & 0xFF000000) {
        *szBuf++ = hex[data >> 28];
        *szBuf++ = hex[(data & 0x0F000000) >> 24];
    }
    *szBuf++ = hex[(data & 0x00F00000) >> 20];
    *szBuf++ = hex[(data & 0x000F0000) >> 16];
    *szBuf++ = hex[(data & 0x0000F000) >> 12];
    *szBuf++ = hex[(data & 0x00000F00) >>  8];
    *szBuf++ = hex[(data & 0x000000F0) >>  4];
    *szBuf++ = hex[data  & 0x0000000F];
    *szBuf = 0;
    return append_sym(szBuf, data);
}
static char * append_ea (char * szCode, EADIS *ea, DWORD *addr, bool view) {
    WORD offset;
    DWORD doffset;
    EXTW extw;
    BYTE i,j,l;
    WORD lab;
    
    switch (ea->imode) {
        case EA_NONE:
            break;
        case EA_CST:
            *szCode++ = '#';
            szCode = append_sbyte(szCode, ea->calc);
            break;
        case EA_D:                                                // Dn
            *szCode++ = 'D'; *szCode++ = hex[ea->reg];
            break;
        case EA_A:                                                // An
            *szCode++ = 'A'; *szCode++ = hex[ea->reg];
            break;
        case EA_IA:                                                // (An)
            *szCode++ = '(';
            *szCode++ = 'A'; *szCode++ = hex[ea->reg];
            *szCode++ = ')';
            break;
        case EA_IAI:                                            // (An)+
            *szCode++ = '(';
            *szCode++ = 'A'; *szCode++ = hex[ea->reg];
            *szCode++ = ')'; *szCode++ = '+';
            break;
        case EA_IAD:                                            // -(An)
            *szCode++ = '-'; *szCode++ = '(';
            *szCode++ = 'A'; *szCode++ = hex[ea->reg];
            *szCode++ = ')';
            break;
        case EA_IDA:                                            // (d16,An)
            offset = PeekWORD(*addr, __disFc);
            *addr += 2;
            *szCode++ = '(';
            szCode = append_sword(szCode, offset);
            *szCode++ = ','; *szCode++ = 'A';
            *szCode++ = hex[ea->reg]; *szCode++ = ')';
            break;
        case EA_IDAX:                                            // (d8,An,Xn.s)
            extw.w = PeekWORD(*addr, __disFc);
            *addr += 2;
            if (System.CpuId < 2) {                                 // 68000 & 68010
                *szCode++ = '(';
                szCode = append_sbyte(szCode, extw.d8);
                *szCode++ = ','; *szCode++ = 'A';
                *szCode++ = hex[ea->reg]; *szCode++ = ',';
                *szCode++ = (extw.da) ? 'A' : 'D';
                *szCode++ = hex[extw.reg]; *szCode++ = '.';
                *szCode++ = (extw.wl) ? 'L' : 'W';
                *szCode++ = ')';
            } else {                                                // 68020 ...
                bool one = false;
                if (extw.f) {
                    if ((extw.bdsz == 0) && !extw.bs) {
                        szCode = append_str(szCode, "db present & size 0");
                    }
                    *szCode++ = '(';
                    if (extw.is) {      // no index register
                        switch (extw.iis) {
                            case 0:         // 1 000 no memory indirect action
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (!extw.bs) {                     // base reg present
                                    if (one) *szCode++ = ',';
                                    *szCode++ = 'A';
                                    *szCode++ = hex[ea->reg];
                                    one = true;
                                }
                                break;
                            case 1:         // 1 001 memory indirect null outer displacement
                            case 2:         // 1 010 memory indirect with word outer displacement
                            case 3:         // 1 011 memory indirect with long outer displacement
                                *szCode++ = '[';              // some indirection
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (!extw.bs) {                     // base reg present
                                    if (one) *szCode++ = ',';
                                    *szCode++ = 'A';
                                    *szCode++ = hex[ea->reg];
                                    one = true;
                                }
                                *szCode++ = ']';              // some indirection
                                if (extw.iis == 2) {               // outer displacement is W
                                    if (one) *szCode++ = ',';
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.iis == 3) {        // outer displacement is L
                                    if (one) *szCode++ = ',';
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                break;
                            case 4:         // 0 100 reserved
                            case 5:         // 0 101 reserved
                            case 6:         // 0 110 reserved
                            case 7:         // 0 111 reserved
                                szCode = append_str(szCode, "reserved");
                                break;
                            default:
                                szCode = append_str(szCode, "unknown");
                                break;
                        }
                    } else {            // with index register
                        switch (extw.iis) {
                            case 0:         // 0 000 no memory indirect action
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (!extw.bs) {                     // base reg present
                                    if (one) *szCode++ = ',';
                                    *szCode++ = 'A';
                                    *szCode++ = hex[ea->reg];
                                    one = true;
                                }
                                if (one) *szCode++ = ',';           // index reg present
                                *szCode++ = (extw.da) ? 'A' : 'D';
                                *szCode++ = hex[extw.reg]; *szCode++ = '.';
                                *szCode++ = (extw.wl) ? 'L' : 'W';
                                if (extw.sc != 0) {
                                    *szCode++ = '*';
                                    *szCode++ = hex[1 << extw.sc];
                                }
                                one = true;
                                break;
                            case 1:         // 0 001 indirect preindexed with null outer displacement
                            case 2:         // 0 010 indirect preindexed with word outer displacement
                            case 3:         // 0 011 indirect preindexed with long outer displacement
                                *szCode++ = '[';              // some indirection
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (!extw.bs) {                     // base reg present
                                    if (one) *szCode++ = ',';
                                    *szCode++ = 'A';
                                    *szCode++ = hex[ea->reg];
                                    one = true;
                                }
                                if (one) *szCode++ = ',';           // index reg present
                                *szCode++ = (extw.da) ? 'A' : 'D';
                                *szCode++ = hex[extw.reg]; *szCode++ = '.';
                                *szCode++ = (extw.wl) ? 'L' : 'W';
                                if (extw.sc != 0) {
                                    *szCode++ = '*';
                                    *szCode++ = hex[1 << extw.sc];
                                }
                                one = true;
                                *szCode++ = ']';              // some indirection
                                if (extw.iis == 2) {               // outer displacement is W
                                    if (one) *szCode++ = ',';
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.iis == 3) {        // outer displacement is L
                                    if (one) *szCode++ = ',';
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                break;
                            case 4:         // 0 100 reserved
                                szCode = append_str(szCode, "reserved");
                                break;
                            case 5:         // 0 101 indirect postindexed with null outer displacement
                            case 6:         // 0 101 indirect postindexed with word outer displacement
                            case 7:         // 0 101 indirect postindexed with long outer displacement
                                *szCode++ = '[';              // some indirection
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (!extw.bs) {                     // base reg present
                                    if (one) *szCode++ = ',';
                                    *szCode++ = 'A';
                                    *szCode++ = hex[ea->reg];
                                    one = true;
                                }
                                *szCode++ = ']';              // some indirection
                                if (one) *szCode++ = ',';           // index reg present
                                *szCode++ = (extw.da) ? 'A' : 'D';
                                *szCode++ = hex[extw.reg]; *szCode++ = '.';
                                *szCode++ = (extw.wl) ? 'L' : 'W';
                                if (extw.sc != 0) {
                                    *szCode++ = '*';
                                    *szCode++ = hex[1 << extw.sc];
                                }
                                one = true;
                                if (extw.iis == 6) {               // outer displacement is W
                                    if (one) *szCode++ = ',';
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.iis == 7) {        // outer displacement is L
                                    if (one) *szCode++ = ',';
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                break;
                            default:
                                break;
                        }
                    }
                    *szCode++ = ')';
                } else {
                    *szCode++ = '(';
                    szCode = append_sbyte(szCode, extw.d8);
                    *szCode++ = ','; *szCode++ = 'A';
                    *szCode++ = hex[ea->reg]; *szCode++ = ',';
                    *szCode++ = (extw.da) ? 'A' : 'D';
                    *szCode++ = hex[extw.reg]; *szCode++ = '.';
                    *szCode++ = (extw.wl) ? 'L' : 'W';
                    if (extw.sc != 0) {
                        *szCode++ = '*';
                        *szCode++ = hex[1 << extw.sc];
                    }
                    *szCode++ = ')';
                }
            }
            break;
        case EA_IXW:                                            // (xxxx).W
            // *szCode++ = '(';
            offset = PeekWORD(*addr, __disFc);
            *addr += 2;
            lab = find_labelw(offset);
            if (lab != 0xFFFF)
                szCode = append_str(szCode, Labels[lab].label);
            else szCode = append_word(szCode, offset);
            szCode = append_str(szCode, ".W");
            break;
        case EA_IXL:                                            // (xxxxxxxx).L
            // *szCode++ = '(';
            offset = PeekWORD(*addr, __disFc);
            *addr += 2;
            doffset = (offset << 16) | PeekWORD(*addr, __disFc);
            *addr += 2;
            lab = find_labell(doffset);
            if (lab != 0xFFFF)
                szCode = append_str(szCode, Labels[lab].label);
            else szCode = append_pc(szCode, doffset);
            szCode = append_str(szCode, ".L");
            break;
        case EA_IDP:                                            // (d16,PC)
            doffset = *addr;
            offset = PeekWORD(*addr, __disFc);
            *addr += 2;
            *szCode++ = '(';
            szCode = append_sword(szCode, offset);
            szCode = append_str(szCode, ",PC[");
            doffset += (offset > 0x7FFF) ? (0xFFFF0000 | offset) : offset;
            szCode = append_pc(szCode, doffset);
            *szCode++ = ']';*szCode++ = ')';
            break;
        case EA_IDPX:                                            // (d8,PC,Xn.s)
            extw.w = PeekWORD(*addr, __disFc);
            *addr += 2;
            if (System.CpuId < 2) {                                 // for 68000 & 68010
                *szCode++ = '(';
                szCode = append_sbyte(szCode, extw.d8);
                *szCode++ = ','; *szCode++ = 'P'; *szCode++ = 'C';
                *szCode++ = ',';
                *szCode++ = (extw.da) ? 'A' : 'D';
                *szCode++ = hex[extw.reg]; *szCode++ = '.';
                *szCode++ = (extw.wl) ? 'L' : 'W';
                *szCode++ = ')';
            } else {                                                // 68020 ...
                bool one = false;
                if (extw.f) {
                    if ((extw.bdsz == 0) && !extw.bs) {
                        szCode = append_str(szCode, "db present & size 0");
                    }
                    *szCode++ = '(';
                    if (extw.is) {      // no index register
                        switch (extw.iis) {
                            case 0:         // 1 000 no memory indirect action
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (one) *szCode++ = ',';
                                if (extw.bs) {                     // base reg absent
                                    *szCode++ = 'Z';
                                }
                                *szCode++ = 'P'; *szCode++ = 'C';
                                one = true;
                                break;
                            case 1:         // 1 001 memory indirect null outer displacement
                            case 2:         // 1 010 memory indirect with word outer displacement
                            case 3:         // 1 011 memory indirect with long outer displacement
                                *szCode++ = '[';              // some indirection
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (one) *szCode++ = ',';
                                if (extw.bs) {                     // base reg absent
                                    *szCode++ = 'Z';
                                }
                                *szCode++ = 'P'; *szCode++ = 'C';
                                one = true;
                                *szCode++ = ']';              // some indirection
                                if (extw.iis == 2) {               // outer displacement is W
                                    if (one) *szCode++ = ',';
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.iis == 3) {        // outer displacement is L
                                    if (one) *szCode++ = ',';
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                break;
                            case 4:         // 0 100 reserved
                            case 5:         // 0 101 reserved
                            case 6:         // 0 110 reserved
                            case 7:         // 0 111 reserved
                                szCode = append_str(szCode, "reserved");
                                break;
                            default:
                                szCode = append_str(szCode, "unknown");
                                break;
                        }
                    } else {            // with index register
                        switch (extw.iis) {
                            case 0:         // 0 000 no memory indirect action
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (one) *szCode++ = ',';
                                if (extw.bs) {                     // base reg absent
                                    *szCode++ = 'Z';
                                }
                                *szCode++ = 'P'; *szCode++ = 'C';
                                one = true;
                                break;
                            case 1:         // 0 001 indirect preindexed with null outer displacement
                            case 2:         // 0 010 indirect preindexed with word outer displacement
                            case 3:         // 0 011 indirect preindexed with long outer displacement
                                *szCode++ = '[';              // some indirection
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (one) *szCode++ = ',';
                                if (extw.bs) {                     // base reg absent
                                    *szCode++ = 'Z';
                                }
                                *szCode++ = 'P'; *szCode++ = 'C';
                                one = true;
                                if (one) *szCode++ = ',';           // index reg present
                                *szCode++ = (extw.da) ? 'A' : 'D';
                                *szCode++ = hex[extw.reg]; *szCode++ = '.';
                                *szCode++ = (extw.wl) ? 'L' : 'W';
                                if (extw.sc != 0) {
                                    *szCode++ = '*';
                                    *szCode++ = hex[1 << extw.sc];
                                }
                                one = true;
                                *szCode++ = ']';              // some indirection
                                if (extw.iis == 2) {               // outer displacement is W
                                    if (one) *szCode++ = ',';
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.iis == 3) {        // outer displacement is L
                                    if (one) *szCode++ = ',';
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                break;
                            case 4:         // 0 100 reserved
                                szCode = append_str(szCode, "reserved");
                                break;
                            case 5:         // 0 101 indirect postindexed with null outer displacement
                            case 6:         // 0 101 indirect postindexed with word outer displacement
                            case 7:         // 0 101 indirect postindexed with long outer displacement
                                *szCode++ = '[';              // some indirection
                                if (extw.bdsz == 2) {               // base displacement is W
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.bdsz == 3) {        // base displacement is L
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                if (one) *szCode++ = ',';
                                if (extw.bs) {                     // base reg absent
                                    *szCode++ = 'Z';
                                }
                                *szCode++ = 'P'; *szCode++ = 'C';
                                one = true;
                                *szCode++ = ']';              // some indirection
                                if (one) *szCode++ = ',';           // index reg present
                                *szCode++ = (extw.da) ? 'A' : 'D';
                                *szCode++ = hex[extw.reg]; *szCode++ = '.';
                                *szCode++ = (extw.wl) ? 'L' : 'W';
                                if (extw.sc != 0) {
                                    *szCode++ = '*';
                                    *szCode++ = hex[1 << extw.sc];
                                }
                                one = true;
                                if (extw.iis == 6) {               // outer displacement is W
                                    if (one) *szCode++ = ',';
                                    szCode = append_sword(szCode, PeekWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'W';
                                    one = true;
                                    *addr += 2;
                                } else if (extw.iis == 7) {        // outer displacement is L
                                    if (one) *szCode++ = ',';
                                    szCode = append_dword(szCode, PeekDWORD(*addr, __disFc));
                                    *szCode++ = '.'; *szCode++ = 'L';
                                    one = true;
                                    *addr += 4;
                                }
                                break;
                            default:
                                break;
                        }
                    }
                    *szCode++ = ')';
                } else {
                    *szCode++ = '(';
                    szCode = append_sbyte(szCode, extw.d8);
                    *szCode++ = ','; *szCode++ = 'P'; *szCode++ = 'C';
                    *szCode++ = ',';
                    *szCode++ = (extw.da) ? 'A' : 'D';
                    *szCode++ = hex[extw.reg]; *szCode++ = '.';
                    *szCode++ = (extw.wl) ? 'L' : 'W';
                    if (extw.sc != 0) {
                        *szCode++ = '*';
                        *szCode++ = hex[1 << extw.sc];
                    }
                    *szCode++ = ')';
                }
            }
            break;
        case EA_IMM:                                            // #yyyy / #zzzzzzzz
            *szCode++ = '#';
            offset = PeekWORD(*addr, __disFc);
            *addr += 2;
            if (ea->isize == 12) {
                szCode = append_word(szCode, offset);        // 2 done
                offset = PeekWORD(*addr, __disFc);
                *addr += 2;
                szCode = append_daword(szCode, offset);      // 4 done
                offset = PeekWORD(*addr, __disFc);
                *addr += 2;
                szCode = append_daword(szCode, offset);      // 6 done
                offset = PeekWORD(*addr, __disFc);
                *addr += 2;
                szCode = append_daword(szCode, offset);      // 8 done
                offset = PeekWORD(*addr, __disFc);
                *addr += 2;
                szCode = append_daword(szCode, offset);      // 10 done
                offset = PeekWORD(*addr, __disFc);
                *addr += 2;
                szCode = append_daword(szCode, offset);      // 12 done
            } else if (ea->isize == 8) {
                szCode = append_word(szCode, offset);        // 2 done
                offset = PeekWORD(*addr, __disFc);
                *addr += 2;
                szCode = append_daword(szCode, offset);      // 4 done
                offset = PeekWORD(*addr, __disFc);
                *addr += 2;
                szCode = append_daword(szCode, offset);      // 6 done
                offset = PeekWORD(*addr, __disFc);
                *addr += 2;
                szCode = append_daword(szCode, offset);      // 8 done
            } else if (ea->isize == 4) {
                doffset = (offset << 16) | PeekWORD(*addr, __disFc);
                *addr += 2;
                lab = find_labell(doffset);
                if (lab != 0xFFFF)
                    szCode = append_str(szCode, Labels[lab].label);
                else szCode = append_dword(szCode, doffset);
            } else if (ea->isize == 2) {
                lab = find_labelw(offset);
                if (lab != 0xFFFF)
                    szCode = append_str(szCode, Labels[lab].label);
                else szCode = append_sword(szCode, offset);
            } else {
                szCode = append_byte(szCode, offset & 0x00FF);
            }
            break;
        case EA_CCR:
            szCode = append_str(szCode, "CCR");
            break;
        case EA_SR:
            szCode = append_str(szCode, "SR");
            break;
        case EA_USP:
            szCode = append_str(szCode, "USP");
            break;
        case EA_MOVEM:                                            // reg list in ea.data.w, order in ea.calc
            offset = ea->data.w[0];
            if (offset == 0x0000) {
                *szCode++ = '-';
            } else if (ea->calc) {                        // reverse order D0,D1,D2,D3,D4,D5,D6,D7,A0,A1,A2,A3,A4,A5,A6,A7
                l = 0xFE;
                j = 0xFE;
                for (i=0; i < 8; i++) {
                    if (offset & 0x8000) {
                        if (i == (j+1)) {
                            j = i;
                        } else {
                            if (l != 0xFE) {
                                *szCode++ ='/';
                            }
                            l = i;
                            j = i;
                            *szCode++ ='D';
                            *szCode++ = hex[i];
                        }
                    } else {
                        if (l != 0xFE) {
                            if (((l+1) != i) && (j != 0xFE)) {
                                *szCode++ = '-';
                                *szCode++ = hex[j];
                            }
                            j = 0xFE;
                        }
                    }
                    offset = offset << 1;
                }
                if ((j == 7) && (l < 7)) {
                    *szCode++ = '-';
                    *szCode++ = hex[j];
                }
                if (l != 0xFE) l = 5;
                j = 0xFE;
                for (i=8; i < 16; i++) {
                    if (offset & 0x8000) {
                        if (i == (j+1)) j = i;
                        else {
                            if (l != 0xFE) *szCode++ ='/';
                            l = i;
                            j = i;
                            *szCode++ = 'A';
                            *szCode++ = hex[i & 7];
                        }
                    } else {
                        if (l != 0xFE) {
                            if (((l+1) != i) && (j != 0xFE)) {
                                *szCode++ = '-';
                                *szCode++ = hex[j & 7];
                            }
                            j = 0xFE;
                        }
                    }
                    offset = offset << 1;
                }
                if ((j == 15) && (l < 15)) {
                    *szCode++ = '-';
                    *szCode++ = hex[j & 7];
                }
            } else {                            // normal order  A7,A6,A5,A4,A3,A2,A1,A0,D7,D6,D5,D4,D3,D2,D1,D0
                l = 0xFE;
                j = 0xFE;
                for (i=0; i < 8; i++) {
                    if (offset & 0x0001) {
                        if (i == (j+1)) j = i;
                        else {
                            if (l != 0xFE) *szCode++ ='/';
                            l = i;
                            j = i;
                            *szCode++ = 'D';
                            *szCode++ = hex[i];
                        }
                    } else {
                        if (l != 0xFE) {
                            if (((l+1) != i) && (j != 0xFE)) {
                                *szCode++ = '-';
                                *szCode++ = hex[j];
                            }
                            j = 0xFE;
                        }
                    }
                    offset = offset >> 1;
                }
                if ((j == 7) && (l < 7)) {
                    *szCode++ = '-';
                    *szCode++ = hex[j & 7];
                }
                if (l != 0xFE) l = 5;
                j = 0xFE;
                for (i=8; i < 16; i++) {
                    if (offset & 0x0001) {
                        if (i == (j+1)) j = i;
                        else {
                            if (l != 0xFE) *szCode++ ='/';
                            l = i;
                            j = i;
                            *szCode++ = 'A';
                            *szCode++ = hex[i & 7];
                        }
                    } else {
                        if (l != 0xFE) {
                            if (((l+1) != i) && (j != 0xFE)) {
                                *szCode++ = '-';
                                *szCode++ = hex[j & 7];
                            }
                            j = 0xFE;
                        }
                    }
                    offset = offset >> 1;
                }
                if ((j == 15) && (l < 15)) {
                    *szCode++ = '-';
                    *szCode++ = hex[j & 7];
                }
            }
            break;
        case EA_BCC:                                            // Bcc xxxx  // 8, 16 or 32 bits displacement
            offset = (ea->calc > 0x7F) ? (0xFF00 | ea->calc) : ea->calc;
            doffset = *addr;
            if (offset == 0x0000) {     // 16 bits displacement
                offset = PeekWORD(*addr, __disFc);
                *addr += 2;
                doffset += (offset > 0x7FFF) ? (0xFFFF0000 | offset) : offset;
            } else if (offset == 0xFFFF) {  // 32 bits displacement ?
                if (System.CpuId > 1) {         // only for 68020 ...
                    doffset += (SDWORD)(PeekDWORD(*addr, __disFc));
                    *addr += 4;
                }
            } else {
                doffset += (offset > 0x7FFF) ? (0xFFFF0000 | offset) : offset;
            }
            szCode = append_pc(szCode, doffset);
            break;
        case EA_DBCC:                                            // DBcc Dn,xxxx
            offset = PeekWORD(*addr, __disFc);
            //            szCode = append_sword(szCode, offset);
            doffset = (offset > 0x7FFF) ? (0xFFFF0000 | offset) : offset;
            //            *szCode++ = ' '; *szCode++ = '(';
            szCode = append_pc(szCode, *addr + doffset);
            //            *szCode++ = ')';
            *addr += 2;
            break;
        case EA_MOVEC:                                                // Control register
            switch (ea->data.w[0]) {
                case 0x000:
                    szCode = append_str(szCode, "SFC");
                    break;
                case 0x001:
                    szCode = append_str(szCode, "DFC");
                    break;
                case 0x002:
                    szCode = append_str(szCode, "CACR");
                    break;
                case 0x800:
                    szCode = append_str(szCode, "USP");
                    break;
                case 0x801:
                    szCode = append_str(szCode, "VBR");
                    break;
                case 0x802:
                    szCode = append_str(szCode, "CAAR");
                    break;
                case 0x803:
                    szCode = append_str(szCode, "ISP");
                    break;
                case 0x804:
                    szCode = append_str(szCode, "MSP");
                    break;
                default:
                    szCode = append_str(szCode, "Rc?");
                    break;
            }
            break;
        case EA_MOVES:
            break;
        case EA_FP:
            if (ea->reg <= 7) {
                *szCode++ = 'F'; *szCode++ = 'P'; *szCode++ = hex[ea->reg];
            } else {
                *szCode++ = 'F'; *szCode++ = 'P'; *szCode++ = '?';
            }
            break;
        case EA_FCR:
            szCode = append_str(szCode, fpu_crreg[ea->reg]);
            break;
        case EA_FMOVECR:            // fpu constant rom
            if (ea->calc < 0x40) {
                szCode = append_str(szCode, fpu_crom[ea->reg]);
            } else {
                szCode = append_str(szCode, "unknown");
            }
            break;
        case EA_FMOVEFPCR:            // fpu
            szCode = append_str(szCode, fpu_crreg[ea->reg]);
            break;
        case EA_FMOVEMSU:   // static up bit 0: FP0 ...
            *szCode++ = 'F'; *szCode++ = 'P';
            for (i=0, j=1; i < 8; i++, j <<= 1) {
                if (ea->reg & j) {
                    *szCode++ = hex[i];
                }
            }
            break;
        case EA_FMOVEMSD:   // static down bit 0: FP7 ...
            *szCode++ = 'F'; *szCode++ = 'P';
            for (i=0, j=1; i < 8; i++, j <<= 1) {
                if (ea->reg & j) {
                    *szCode++ = hex[7-i];
                }
            }
            break;
        case EA_FMOVEMDU:   // dynamic up
        case EA_FMOVEMDD:   // dynamic down
            *szCode++ = '('; *szCode++ = 'D';
            *szCode++ = hex[ea->reg];
            *szCode++ = ')';
            break;
        case EA_FBCC16:                                            // FBcc xxxx  16 bits displacement
            doffset = *addr;
            offset = PeekWORD(*addr, __disFc);
            *addr += 2;
            doffset += (offset > 0x7FFF) ? (0xFFFF0000 | offset) : offset;
            szCode = append_pc(szCode, doffset);
            break;
        case EA_FBCC32:                                            // FBcc xxxx  32 bits displacement
            doffset = *addr;
            offset = PeekWORD(*addr, __disFc);
            *addr += 2;
            doffset += ((DWORD)(PeekWORD(*addr, __disFc))) | (((DWORD)(offset)) << 16);
            *addr += 2;
            szCode = append_pc(szCode, doffset);
            break;
        case EA_PREG:
            if (System.CpuId == 3)
                szCode = append_str(szCode, (ea->reg < sizeof(mmu30_reg) / sizeof(mmu30_reg[0])) ? mmu30_reg[ea->reg] : "P?");
            else
                szCode = append_str(szCode, (ea->reg < sizeof(pmmu_reg) / sizeof(pmmu_reg[0])) ? pmmu_reg[ea->reg] : "P?");
            break;
        default:
            break;
    }
    
    *szCode = 0;
    return szCode;
}

static BYTE _ea_qual(EA_MODE m) {
    switch (m) {
        case EA_D:              // Dn
            return EA_DATA | EA_ALTERABLE;
        case EA_A:              // An
            return EA_ALTERABLE;
        case EA_IA:             // (An)
            return EA_DATA | EA_MEMORY | EA_CONTROL | EA_ALTERABLE;
        case EA_IAI:            // (An)+
        case EA_IAD:            // -(An)
            return EA_DATA | EA_MEMORY | EA_ALTERABLE;
        case EA_IDA:            // (d16,An)
        case EA_IDAX:           // (d8,An,Xn.s)
            return EA_DATA | EA_MEMORY | EA_CONTROL | EA_ALTERABLE;
        case EA_IDP:            // (d16,PC)
        case EA_IDPX:           // (d8,PC,Xn.s)
            return EA_DATA | EA_MEMORY | EA_CONTROL;
        case EA_IXW:            // (xxxx).W
        case EA_IXL:            // (xxxxxxxx).L
            return EA_DATA | EA_MEMORY | EA_CONTROL;
        case EA_IMM:            // #xxxxx, #xxxxxxxx
            return EA_DATA | EA_MEMORY;
        case EA_IM:             // ([bd,An,Xn,od) ([bd,An,Xn],od) ??
        case EA_IP:             // ([bd,PC,Xn,od) ([bd,PC,Xn],od) ??
            return EA_DATA | EA_MEMORY | EA_CONTROL | EA_ALTERABLE;
        default:
            return 0;
    }
    return 0;
}

// #define _ea_qual_is(m, q) (((_ea_qual(m) & (q)) == (q))
static inline bool _ea_qual_is(EA_MODE m, EA_MODE q) {
    return ((_ea_qual(m) & q) == q);
}
//################
//#
//#    Public functions
//#
//################

//
// Cpu30_Disassemble one opcode
//

BYTE dis_stage1 (WORD op, OPDIS *ope) {
    
    BYTE op4_3 = (op & 0x0018) >> 3;
    bool op5 = (op & 0x0020) ? 1 : 0;
    bool op6 = (op & 0x0040) ? 1 : 0;
    bool op7 = (op & 0x0080) ? 1 : 0;
    bool op8 = (op & 0x0100) ? 1 : 0;
    bool op11 = (op & 0x0800) ? 1 : 0;
    BYTE op11_8 = (op & 0x0F00) >> 8;
    BYTE op11_9 = (op & 007000) >> 9;
    bool op14 = (op & 0x4000) ? 1 : 0;
    BYTE op8_6 = (op >> 6) & 0x7;
    
    BYTE ea_reg = (op & 000007);
    BYTE ea_mode = (op & 000070) >> 3;
    BYTE ea_size = (op & 000300) >> 6;
    bool ea_size11 = (ea_size == 0x3);
    
    bool ea_d = (ea_mode == 0);
    bool ea_a = (ea_mode == 1);
    bool ea_ia = (ea_mode == 2);
    bool ea_iai = (ea_mode == 3);
    bool ea_iad = (ea_mode == 4);
    bool ea_ida = (ea_mode == 5);
    bool ea_idax = (ea_mode == 6);
    bool ea_ixw = (ea_mode == 7) && (ea_reg == 0);
    bool ea_ixl = (ea_mode == 7) && (ea_reg == 1);
    bool ea_idp = (ea_mode == 7) && (ea_reg == 2);
    bool ea_idpx = (ea_mode == 7) && (ea_reg == 3);
    bool ea_imm = (ea_mode == 7) && (ea_reg == 4);
    
    BYTE ea_imode = (ea_d) ? EA_D : (ea_a) ? EA_A : (ea_ia) ? EA_IA : (ea_iai) ? EA_IAI :
    (ea_iad) ? EA_IAD : (ea_ida) ? EA_IDA : (ea_idax) ? EA_IDAX : (ea_ixw) ? EA_IXW :
    (ea_ixl) ? EA_IXL : (ea_idp) ? EA_IDP : (ea_idpx) ? EA_IDPX : (ea_imm) ? EA_IMM : EA_NONE;
    
    bool ea_valid = (ea_imode != 0);
    bool ea_data = ea_valid && !(ea_a);
    bool ea_memory = ea_valid && !(ea_d || ea_a);
    bool ea_control = ea_valid && !(ea_d || ea_a || ea_iai || ea_iad || ea_imm);
    bool ea_alterable = ea_valid && !(ea_idp || ea_idpx || ea_imm);
    
    BYTE ea2_reg = (op & 007000) >> 9;
    BYTE ea2_mode = (op & 00700) >> 6;
    bool ea2_d = (ea2_mode == 0);
    bool ea2_a = (ea2_mode == 1);
    bool ea2_ia = (ea2_mode == 2);
    bool ea2_iai = (ea2_mode == 3);
    bool ea2_iad = (ea2_mode == 4);
    bool ea2_ida = (ea2_mode == 5);
    bool ea2_idax = (ea2_mode == 6);
    bool ea2_ixw = (ea2_mode == 7) && (ea2_reg == 0);
    bool ea2_ixl = (ea2_mode == 7) && (ea2_reg == 1);
    bool ea2_idp = (ea2_mode == 7) && (ea2_reg == 2);
    bool ea2_idpx = (ea2_mode == 7) && (ea2_reg == 3);
    bool ea2_imm = (ea2_mode == 7) && (ea2_reg == 4);
    
    BYTE ea2_imode = (ea2_d) ? EA_D : (ea2_a) ? EA_A : (ea2_ia) ? EA_IA : (ea2_iai) ? EA_IAI :
    (ea2_iad) ? EA_IAD : (ea2_ida) ? EA_IDA : (ea2_idax) ? EA_IDAX : (ea2_ixw) ? EA_IXW :
    (ea2_ixl) ? EA_IXL : (ea2_idp) ? EA_IDP : (ea2_idpx) ? EA_IDPX : (ea2_imm) ? EA_IMM : EA_NONE;
    
    bool ea2_valid = (ea2_imode != 0);
    bool ea2_data = ea2_valid && !(ea2_a);
//    bool ea2_memory = ea2_valid && !(ea2_d || ea2_a);
//    bool ea2_control = ea2_valid && !(ea2_d || ea2_a || ea2_iai || ea2_iad || ea2_imm);
    bool ea2_alterable = ea2_valid && !(ea2_idp || ea2_idpx || ea2_imm);
    
    bool ill_op = false;
    
    EADIS ea1, ea2;
    
    ea1.isize = (ea_size == 0) ? 1 : (ea_size == 1) ? 2 : 4;
    ea1.imode = ea_imode;
    ea1.reg = ea_reg;
    
    ea2.isize = ea1.isize;
    ea2.imode = ea2_imode;
    ea2.reg = ea2_reg;
    
    ope->eas.imode = EA_NONE;
    ope->eas.isize = 0;
    ope->ead.imode = EA_NONE;
    ope->vector = 0x00;        // no exception
    
    switch ((op & 0xF000) >> 12) {
        case 0x0:    // IMM and other
            if (op8) {                                        // other ?
                if (ea_a) {                                        // MOVEP ?
                    if (op7) {                                        // MOVEP Dx, (d,Ay)
                        ope->eas.imode = EA_D; ope->eas.reg = ea2.reg;
                        ope->ead.imode = EA_IDA; ope->ead.reg = ea1.reg;
                        ope->eas.isize = (op6) ? 4: 2;
                        ope->op = O_MOVEP;
                    } else {                                        // MOVEP (d,Ay),Dx
                        ope->eas.imode = EA_IDA; ope->eas.reg = ea1.reg;
                        ope->ead.imode = EA_D; ope->ead.reg = ea2.reg;
                        ope->eas.isize = (op6) ? 4: 2;
                        ope->op = O_MOVEP;
                    }
                } else if (ea_size == 0) {                    // BTST Dn, Ea ?
                    if (ea_data) {                                // BTST Dn,Ea (#imm included)
                        ope->eas = ea2; ope->eas.imode = EA_D;
                        ope->eas.isize = 1;
                        ope->ead = ea1;
                        ope->ead.isize = (ope->ead.imode == EA_D) ? 4 : 1;
                        ope->op = O_BTST;
                    } else ill_op = true;
                } else if (ea_data && ea_alterable) {        // BCHG BCLR BSET Dn,Ea
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->eas.isize = 1;
                    ope->ead = ea1;
                    ope->ead.isize = (ope->ead.imode == EA_D) ? 4 : 1;
                    ope->op = (ea_size == 1) ? O_BCHG : (ea_size == 2) ? O_BCLR : O_BSET;
                } else ill_op = true;
            } else {
                ope->eas.imode = EA_IMM;                    // imm
                ope->eas.isize = ea1.isize;
                ope->ead = ea1;
                if ((System.CpuId > 1) && (op8_6 == 0x03)) {   // bits 7-6 = 11: no ORI/ANDI/SUBI/ADDI/EORI/CMPI
                    if ((op11_9 >= 6) && ea_imm) {                  // 68020 CAS2.W CAS2.L (no CAS2.B)
                        ope->eas.imode = EA_NONE;   // take care of all later
                        ope->ead.imode = EA_NONE;
                        ope->eas.isize = 4;
                        ope->ead.isize = (op11_9 == 7) ? 4 : 2;
                        ope->op = O_CAS2;                                           // all manual
                        break;                                                      // found leave switch
                    } else if ((op11_9 >= 5) && ea_memory && ea_alterable) {      // 68020 CAS
                        ope->eas.imode = EA_NONE;
                        ope->ead = ea1;
                        ope->ead.isize = (op11_9 == 7) ? 4 : (op11_9 == 6) ? 2 : 1;
                        ope->op = O_CAS;
                        break;                                                      // found leave switch
                    } else if (op11_9 == 3) {               // size 3
                        if ((System.CpuId == 2) && ea_control) {    // 68020 CALLM
                            ope->eas.isize = 2;
                            ope->ead.imode = EA_NONE;
                            ope->op = O_CALLM;
                        } else if ((System.CpuId == 2) && (ea_d || ea_a)) {     // 68020 RTM
                            ope->eas.imode = EA_NONE;
                            ope->ead.imode = EA_NONE;
                            ope->op = O_RTM;
                        } else ill_op = true;
                        break;
                    } else if (ea_control && (op11_9 < 3)) {    // 68020 CHK2 & CMP2 (see ext word to differentiate)
                        ope->eas = ea1;                         // size is ok, 3 taken by CALLM RTM
                        ope->eas.isize = (op11_9 == 2) ? 4 : (op11_9 == 1) ? 2 : 1;
                        ope->op = O_CMP2;
                        ope->ead.imode = EA_NONE;
                        break;                                                      // found leave switch
                    } else if (op11_9 != 4) {               // 4 : BSET #,Ea
                        ill_op = true;
                        break;
                    }
                }
                switch (op11_9) {
                    case 0x0:                                 // ORI
                    case 0x1:                                // ANDI
                    case 0x5:                                // EORI
                        ope->op = (op11_9 == 0) ? O_ORI : (op11_9 == 1) ? O_ANDI : O_EORI;
                        if (ea_imm) {
                            if (ea_size == 0) {                    // #,CCR
                                ope->ead.imode = EA_CCR;
                            } else if (ea_size == 1) {            // #,SR
                                ope->ead.imode = EA_SR;
                            } else ill_op = true;
                        } else if (!ea_data || !ea_alterable) ill_op = true;
                        break;
                    case 0x2:                                // SUBI
                    case 0x3:                                // ADDI
                        ope->op = (op11_9 == 2) ? O_SUBI : O_ADDI ;
                        if (ea_size11) ill_op = true;
                        else if (!ea_data || !ea_alterable) ill_op = true;
                        break;
                    case 0x6:                                // CMPI
                        ope->op = O_CMPI;
                        if (ea_size11) ill_op = true;
                        if (System.CpuId < 2) {     // for 68000
                            if (!ea_data || !ea_alterable) ill_op = true;
                        } else {                    // for 68020++
                            if (!ea_data || ea_imm) ill_op = true;      // (d16,PC) (d8,PC,Xn) allowed
                        }
                        break;
                    case 0x4:                                // BTST BCHG BCLR BSET #, Ea?
                        if (ea_size == 0) {                        // BTST #,Ea ?
                            if (ea_data && !ea_imm) {                // BTST #,Ea
                                ope->eas.isize = 1;
                                ope->ead.isize = (ope->ead.imode == EA_D) ? 4 : 1;
                                ope->op = O_BTST;
                            } else ill_op = true;
                        } else if (ea_data && ea_alterable) {        // BCHG BCLR BSET #, Ea?
                            ope->eas.isize = 1;
                            ope->ead.isize = (ope->ead.imode == EA_D) ? 4 : 1;
                            ope->op = (ea_size == 1) ? O_BCHG : (ea_size == 2) ? O_BCLR : O_BSET;
                        } else ill_op = true;
                        break;

                    default:
                        if (System.CpuId == 0) ill_op = true;
                        else if (ea_memory && ea_alterable) {
                            ope->eas = ea1;
                            ope->op = O_MOVES;
                        } else ill_op = true;
                        break;
                }
            }
            break;
        case 0x1:    // MOVE.B
            if (ea_valid && ea2_data && ea2_alterable && !ea_a) {
                ope->eas = ea1; ope->ead = ea2;
                ope->eas.isize = 1;
                ope->op = (ea2_imode == EA_A) ? O_MOVEA : O_MOVE;
            } else ill_op = true;
            break;
        case 0x2:    // MOVE.L MOVEA.L
            if (ea_valid && ((ea2_data && ea2_alterable) || ea2_a)) {
                ope->eas = ea1; ope->ead = ea2;
                ope->eas.isize = 4;
                ope->op = (ea2_imode == EA_A) ? O_MOVEA : O_MOVE;
            } else ill_op = true;
            break;
        case 0x3:    // MOVE.W MOVEA.W
            if (ea_valid && ((ea2_data && ea2_alterable) || ea2_a)) {
                ope->eas = ea1; ope->ead = ea2;
                ope->eas.isize = 2;
                ope->op = (ea2_imode == EA_A) ? O_MOVEA : O_MOVE;
            } else ill_op = true;
            break;
        case 0x4:    // MISC
            if (op8) {                                        // CHK LEA ?
                if (op6) {                                        // LEA ?
                    if (op7) {                                        // LEA ?
                        if (ea_control) {                                // LEA Ea,An
                            ope->eas = ea1;    ope->ead = ea2;
                            ope->eas.isize = 0;                                // no .BWL
                            ope->ead.imode = EA_A;
                            ope->op = O_LEA;
                        } else if (System.CpuId > 1) {
                            if (ea_d && (op11_9 == 4)) {            // 68020 EXTB
                                ope->eas = ea1;
                                ope->eas.isize = 4;
                                ope->op = O_EXTB;
                            } else ill_op = true;
                        } else ill_op = true;
                    } else ill_op = true;
                } else if (op7) {
                    if (ea_data) {                                    // CHK Ea,Dn
                        ope->eas = ea1; ope->ead = ea2;
                        ope->eas.isize = 2;                         // with .W now
                        ope->ead.imode = EA_D;
                        ope->op = O_CHK;
                    } else ill_op = true;
                } else if (System.CpuId > 1) {
                    if (ea_data) {                                  // CHK.L Ea, Dn
                        ope->eas = ea1; ope->ead = ea2;
                        ope->eas.isize = 4;
                        ope->ead.imode = EA_D;
                        ope->op = O_CHK;
                    } else ill_op = true;
                } else ill_op = true;
            } else {                                            // MISC ?
                switch (op11_9) {
                    case 0x0:                                    // NEGX MOVE SR ?
                        if (ea_data && ea_alterable) {
                            if (ea_size11) {                        // MOVE SR,Ea
                                ope->eas.imode = EA_SR;
                                ope->eas.isize = 0;                        // no .BWL
                                ope->ead = ea1;
                                ope->op = O_MOVE;
                            } else {                                // NEGX Ea
                                ope->eas = ea1;
                                ope->op = O_NEGX;
                            }
                        } else ill_op = true;
                        break;
                    case 0x1:                                    // CLR MOVE CCR ?
                        if (ea_data && ea_alterable) {
                            if (ea_size11) {                        // MOVE CCR,Ea
                                ope->eas.imode = EA_CCR;
                                ope->eas.isize = 2;                        // .W
                                ope->ead = ea1;
                                ope->op = O_MOVE;
                            } else {                                // CLR Ea
                                ope->eas = ea1;
                                ope->op = O_CLR;
                            }
                        } else ill_op = true;
                        break;
                    case 0x2:                                    // NEG MOVE CCR ?
                        if (ea_size11) {                            // MOVE Ea,CCR ?
                            if (ea_data) {                                // MOVE Ea,CCR
                                if (System.CpuId == 0) ill_op = true;
                                else {
                                    ope->eas = ea1;
                                    ope->eas.isize = 2;                        // .W
                                    ope->ead.imode = EA_CCR;
                                    ope->op = O_MOVE;
                                }
                            } else ill_op = true;
                        }
                        else if (ea_data && ea_alterable) {            // NEG Ea
                            ope->eas = ea1;
                            ope->op = O_NEG;
                        } else ill_op = true;
                        break;
                    case 0x3:                                    // NOT MOVE SR ?
                        if (ea_size11) {                            // MOVE Ea,SR ?
                            if (ea_data) {                                // MOVE Ea,SR
                                ope->eas = ea1;
                                ope->eas.isize = 2;                        // .W
                                ope->ead.imode = EA_SR;
                                ope->op = O_MOVE;
                            } else ill_op = true;
                        }
                        else if (ea_data && ea_alterable) {            // NOT Ea
                            ope->eas = ea1;
                            ope->op = O_NOT;
                        } else ill_op = true;
                        break;
                    case 0x4:                                    // NBCD SWAP BKP PEA EXT MOVEM ?
                        switch (ea_size) {
                            case 0:
                                if (ea_data && ea_alterable) {        // NBCD
                                    ope->eas = ea1;
                                    ope->eas.isize = 0;                    // no .BWL
                                    ope->op = O_NBCD;
                                } else if (System.CpuId > 1) {
                                    if (ea_imode == EA_A) {         // LINK.L
                                        ope->eas = ea1;
                                        ope->eas.isize = 4;
                                        ope->ead.imode = EA_IMM;
                                        ope->ead.isize = 4;
                                        ope->op = O_LINK;
                                    } else ill_op = true;
                                } else ill_op = true;
                                break;
                            case 1:
                                if (ea_d) {                            // SWAP Dn
                                    ope->eas = ea1;
                                    ope->eas.isize = 0;                    // no .BWL
                                    ope->op = O_SWAP;
                                } else if (ea_a) {                    // BKP (68010)
                                    ill_op = true;
                                } else if (ea_control) {            // PEA Ea
                                    ope->eas = ea1;
                                    ope->eas.isize = 0;                    // no .BWL
                                    ope->op = O_PEA;
                                } else ill_op = true;
                                break;
                            default:
                                if (ea_d) {                            // EXT Dn
                                    ope->eas = ea1;
                                    ope->eas.isize = (ea_size == 2) ? 2 : 4;
                                    ope->op = O_EXT;
                                } else if ((ea_control && ea_alterable) || ea_iad) {    // MOVEM L,Ea
                                    ope->eas.imode = EA_MOVEM;
                                    ope->eas.isize = (op6) ? 4 : 2;
                                    ope->ead = ea1;
                                    ope->op = O_MOVEM;
                                } else ill_op = true;
                                break;
                        }
                        break;
                    case 0x5:                                    // TST TAS ILLEGAL ?
                        if (ea_size11) {
                            if (ea_data && ea_alterable) {            // TAS Ea
                                ope->eas = ea1;
                                ope->eas.isize = 0;                    // no .BWL
                                ope->op = O_TAS;
                            } else ill_op = true;                    // ILLEGAL and more
                        } else if (System.CpuId < 2) {              // for 68000
                            if (ea_data && ea_alterable) {              // TST Ea
                                ope->eas = ea1;
                                ope->op = O_TST;
                            } else ill_op = true;
                        } else {                                    // for 68020++
                            if (ea_size == 0) {                         // TST Ea.B
                                if (ea_data) {
                                    ope->eas = ea1;
                                    ope->op = O_TST;
                                } else ill_op = true;
                            } else {                                    // TST Ea.WL
                                if (ea_valid) {
                                    ope->eas = ea1;
                                    ope->op = O_TST;
                                } else ill_op = true;
                            }
                        }
                        break;
                    case 0x6:                                    // MOVEM ?
                        if (op7) {
                            if (ea_control || ea_iai) {
                                ope->eas = ea1;
                                ope->eas.isize = (op6) ? 4 : 2;
                                ope->ead.imode = EA_MOVEM;
                                ope->op = O_MOVEM;
                            } else ill_op = true;
                        } else if (System.CpuId > 1) {              // DIV.L MUL.L ?
                            if (op6) {
                                if (ea_data) {                     // DIVx.L
                                    ope->eas = ea1;
                                    ope->eas.isize = 4;
                                    ope->ead.imode = EA_NONE;
                                    ope->op = O_DIVL;
                                } else ill_op = true;
                            } else if (ea_data) {                  // MULx.L
                                ope->eas = ea1;
                                ope->eas.isize = 4;
                                ope->ead.imode = EA_NONE;
                                ope->op = O_MULL;
                            } else ill_op = true;
                        } else ill_op = true;
                        break;
                    default:                                    // TRAP LINK UNLK MOVE USP RESET NOP STOP RTE RTD RTS TRAPV RTR JSR JMP ?
                        if (op7) {                                    // JSR JMP ?
                            if (op6) {                                    // JMP ?
                                if (ea_control) {                            // JMP Ea
                                    ope->eas = ea1;
                                    ope->eas.isize = 0;                            // no .BWL
                                    ope->op = O_JMP;
                                } else ill_op = true;
                            }
                            else if (ea_control) {                            // JSR Ea
                                ope->eas = ea1;
                                ope->eas.isize = 0;                            // no .BWL
                                ope->op = O_JSR;
                            } else ill_op = true;
                        }
                        else if (op6) {
                            if (ea_a || ea_d) {                                        // TRAP
                                ope->eas.imode = EA_CST;
                                ope->eas.isize = 0;                                        // no .BWL
                                ope->eas.calc = (op & 0x000F);
                                ope->op = O_TRAP;
                            }
                            else if (ea_ia) {                                        // LINK
                                ope->eas = ea1; ope->eas.imode = EA_A;
                                ope->eas.isize = 2;                                 // .W
                                ope->ead.imode = EA_IMM;
                                ope->ead.isize = 2;
                                ope->op = O_LINK;
                            }
                            else if (ea_iai) {                                        // UNLK
                                ope->eas = ea1; ope->eas.imode = EA_A;
                                ope->eas.isize = 0;                                        // no .BWL
                                ope->op = O_UNLK;
                            }
                            else if (ea_iad) {                                        // MOVE An,USP
                                ope->eas = ea1; ope->eas.imode = EA_A;
                                ope->eas.isize = 0;                                        // no .BWL
                                ope->ead.imode = EA_USP;
                                ope->op = O_MOVE;
                            }
                            else if (ea_ida) {                                        // MOVE USP,An
                                ope->ead = ea1; ope->ead.imode = EA_A;
                                ope->eas.isize = 0;                                        // no .BWL
                                ope->eas.imode = EA_USP;
                                ope->op = O_MOVE;
                            }
                            else if (ea_idax) {                                        // MISC ?
                                switch (ea_reg) {
                                    case 0:                                                // RESET
                                        ope->op = O_RESET;
                                        break;
                                    case 1:                                                // NOP
                                        ope->op = O_NOP;
                                        break;
                                    case 2:                                                // STOP
                                        ope->eas.imode = EA_IMM;
                                        ope->eas.isize = 2;
                                        ope->op = O_STOP;
                                        break;
                                    case 3:                                                // RTE
                                        ope->op = O_RTE;
                                        break;
                                    case 5:                                                // RTS
                                        ope->op = O_RTS;
                                        break;
                                    case 6:                                                // TRAPV
                                        ope->op = O_TRAPV;
                                        break;
                                    case 7:                                                // RTR
                                        ope->op = O_RTR;
                                        break;
                                    default:
                                        if (System.CpuId == 0) {
                                            ill_op = true;                                // RTD (68010)
                                        } else {
                                            ope->eas.imode = EA_IMM;
                                            ope->eas.isize = 2;
                                            ope->op = O_RTD;
                                        }
                                }
                            }
                            else if (System.CpuId == 0) ill_op = true;
                            else if (ea_idp || ea_idpx) {                                // MOVEC
                                ope->eas.isize = 0;                                            // no .BWL
                                ope->op = O_MOVEC;
                            }
                            else ill_op = true;
                        } else ill_op = true;
                }
            }
            break;
        case 0x5:    // ADDQ SUBQ DBcc Scc
            if (ea_size11) {                                // DBcc Scc ?
                if (ea_a) {                                        // DBcc
                    ope->eas = ea1; ope->eas.imode = EA_D;
                    ope->eas.isize = 0;                                // no .BWL
                    ope->ead.imode = EA_DBCC;
                    ope->op = O_DBCC;
                } else if (ea_data && ea_alterable) {            // Scc Ea
                    ope->eas = ea1;
                    ope->eas.isize = 0;                                // no .BWL
                    ope->op = O_SCC;
                } else if (System.CpuId >= 2) {
                    if (ea_mode == 7) {                               // 68020 TRAPcc ?
                        ope->op = O_TRAPCC;
                        switch (ea_reg) {
                            case 2:     // word size imm
                                ope->eas.imode = EA_IMM;
                                ope->eas.isize = 2;
                                break;
                            case 3:     // long word size imm
                                ope->eas.imode = EA_IMM;
                                ope->eas.isize = 4;
                                break;
                            case 4:     // no imm
                                ope->eas.imode = EA_NONE;
                                break;
                            default:
                                ill_op = true;
                        }
                    } else ill_op = true;
                } else ill_op = true;
            } else {                                            // ADDQ SUBQ ?
                if (ea_alterable) {                                // ADDQ SUBQ
                    if ((ea_imode == EA_A) && (ea_size == 0)) ill_op = true;    // .B forbidden for An
                    else {
                        ope->eas = ea1; ope->eas.imode = EA_CST;
                        ope->eas.calc = (op11_9 == 0) ? 8 : op11_9;
                        ope->ead = ea1;
                        ope->op = (op8) ? O_SUBQ : O_ADDQ;
                    }
                } else {
                    ill_op = true;
                }
            }
            break;
        case 0x6:    // BRA BSR Bcc
            switch (op11_8) {
                case 0:                                            // BRA
                    ope->eas.calc = (op & 0x00FF);
                    ope->eas.imode = EA_BCC;
                    ope->op = O_BRA;
                    break;
                case 1:                                            // BSR
                    ope->eas.calc = (op & 0x00FF);
                    ope->eas.imode = EA_BCC;
                    ope->op = O_BSR;
                    break;
                default:                                        // Bcc
                    ope->eas.calc = (op & 0x00FF);
                    ope->eas.imode = EA_BCC;
                    ope->op = O_BCC;
                    break;
            }
            break;
        case 0x7:    // MOVEQ
            if (op8) ill_op = true;
            else {                                                // MOVEQ #,Dn
                ope->eas.imode = EA_CST;
                ope->eas.calc = (op & 0x00FF);
                ope->eas.isize = 0;                                    // no .BWL
                ope->ead = ea2; ope->ead.imode = EA_D;
                ope->op = O_MOVEQ;
            }
            break;
        case 0x8:    // SBCD OR DIVx
            if (ea_size11) {                                // DIVx ?
                if (ea_data) {                                    // DIVx
                    ope->eas = ea1;
                    ope->eas.isize = 0;                                // no .BWL
                    ope->ead = ea2; ope->ead.imode = EA_D;
                    ope->op = (op8) ? O_DIVS : O_DIVU;
                } else ill_op = true;
            } else if (op8) {                                    // SBCD OR ?
                if (ea_d) {                                        // SBCD ?
                    if (ea_size == 0) {                                // SBCD Dy,Dx
                        ope->eas = ea1; ope->eas.imode = EA_D;
                        ope->eas.isize = 0;                                // no .BWL
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->op = O_SBCD;
                    } else if (System.CpuId > 1) {                  // 68020 PACK UNPACK ?
                        if (ea_size == 1) {                             // PACK Dx,Dy,#IM.W
                            ope->eas = ea1; ope->eas.imode = EA_D;
                            ope->eas.isize = 2;
                            ope->ead = ea2; ope->ead.imode = EA_D;
                            ope->ead.isize = 1;
                            ope->op = O_PACK;
                        } else if (ea_size == 2) {                      // UNPK Dx,Dy,#IM.W
                            ope->eas = ea1; ope->eas.imode = EA_D;
                            ope->eas.isize = 1;
                            ope->ead = ea2; ope->ead.imode = EA_D;
                            ope->ead.isize = 2;
                            ope->op = O_UNPK;
                        } else ill_op = true;
                    } else ill_op = true;
                } else if (ea_a) {                                // SBCD ?
                    if (ea_size == 0) {                                // SBCD -(Ay),-(Ax)
                        ope->eas = ea1; ope->eas.imode = EA_IAD;
                        ope->eas.isize = 0;                                // no .BWL
                        ope->ead = ea2; ope->ead.imode = EA_IAD;
                        ope->op = O_SBCD;
                    } else if (System.CpuId > 1) {                  // 68020 PACK UNPACK ?
                        if (ea_size == 1) {                             // PACK -(Ax),-(Ay),#IM.W
                            ope->eas = ea1; ope->eas.imode = EA_IAD;
                            ope->eas.isize = 2;
                            ope->ead = ea2; ope->ead.imode = EA_IAD;
                            ope->ead.isize = 1;
                            ope->op = O_PACK;
                        } else if (ea_size == 2) {                      // UNPK -(Ax),-(Ay),#IM.W
                            ope->eas = ea1; ope->eas.imode = EA_IAD;
                            ope->eas.isize = 1;
                            ope->ead = ea2; ope->ead.imode = EA_IAD;
                            ope->ead.isize = 2;
                            ope->op = O_UNPK;
                        } else ill_op = true;
                    } else ill_op = true;
                } else if (ea_memory && ea_alterable) {            // OR Dn,Ea
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->ead = ea1;
                    ope->op = O_OR;
                } else ill_op = true;
            } else if (ea_data) {                            // OR Ea,Dn
                ope->eas = ea1;
                ope->ead = ea2; ope->ead.imode = EA_D;
                ope->op = O_OR;
            } else ill_op = true;
            break;
        case 0x9:    // SUB
        case 0xD:    // ADD
            if (ea_size11) {                                // ADDA ?
                if (ea_valid) {                                    // ADDA Ea,An
                    ope->eas = ea1;
                    ope->eas.isize = (op8) ? 4 : 2;
                    ope->ead = ea2; ope->ead.imode = EA_A;
                    ope->op = (op14) ? O_ADDA : O_SUBA;
                } else ill_op = true;
            } else {                                        // ADD ADDX ?
                if (op8) {                                        // ADD ADDX ?
                    if (ea_a) {                                        // ADDX -(Ay),-(Ax)
                        ope->eas = ea1; ope->eas.imode = EA_IAD;
                        ope->ead = ea2; ope->ead.imode = EA_IAD;
                        ope->op = (op14) ? O_ADDX : O_SUBX;
                    } else if (ea_d) {                                // ADDX Dy,Dx
                        ope->eas = ea1; ope->eas.imode = EA_D;
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->op = (op14) ? O_ADDX : O_SUBX;
                    } else if (ea_memory && ea_alterable) {            // ADD Dn,Ea
                        ope->eas = ea2; ope->eas.imode = EA_D;
                        ope->ead = ea1;
                        ope->op = (op14) ? O_ADD : O_SUB;
                    } else ill_op = true;
                } else if (ea_valid) {                        // ADD Ea, Dn
                    if ((ea_a) && (ea_size == 0)) ill_op = true;    // ADD.B An,Dn forbidden
                    else {
                        ope->eas = ea1;
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->op = (op14) ? O_ADD : O_SUB;
                    }
                } else ill_op = true;
            }
            break;
        case 0xA:    // LINEA
            ope->op = O_LINEA;
            break;
        case 0xB:    // CMP EOR CMPA CMPM
            if (ea_size11) {                                // CMPA ?
                if (ea_valid) {                                    // CMPA Ea,An
                    ope->eas = ea1;
                    ope->eas.isize = (op8) ? 4 : 2;
                    ope->ead = ea2; ope->ead.imode = EA_A;
                    ope->op = O_CMPA;
                } else ill_op = true;
            } else if (op8) {                                // EOR CMPM ?
                if (ea_a) {                                        // CMPM (Ay)+,(Ax)+
                    ope->eas = ea1; ope->eas.imode = EA_IAI;
                    ope->ead = ea2; ope->ead.imode = EA_IAI;
                    ope->op = O_CMPM;
                } else if (ea_data && ea_alterable) {            // EOR Dn,Ea
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->ead = ea1;
                    ope->op = O_EOR;
                } else ill_op = true;
            } else if (ea_valid) {                            // CMP Ea,Dn
                if ((ea_a) && (ea_size == 0)) ill_op = true;    // CMP.B An,Dn forbidden
                else {
                    ope->eas = ea1;
                    ope->ead = ea2; ope->ead.imode = EA_D;
                    ope->op = O_CMP;
                }
            } else ill_op = true;
            break;
        case 0xC:    // AND MUL ABCD EXG
            if (ea_size11) {                                // MULx ?
                if (ea_data) {                                    // MUL Ea,Dn
                    ope->eas = ea1;
                    ope->eas.isize = 0;                                // no .BWL
                    ope->ead = ea2; ope->ead.imode = EA_D;
                    ope->op = (op8) ? O_MULS : O_MULU;
                } else ill_op = true;
            } else if (op8) {                                // AND ABCD EXG ?
                if (ea_a) {                                        // ABCD EXG ?
                    if (ea_size == 0) {                                // ABCD -(Ay),-(Ax)
                        ope->eas = ea1; ope->eas.imode = EA_IAD;
                        ope->eas.isize = 0;                                // no .BWL
                        ope->ead = ea2; ope->ead.imode = EA_IAD;
                        ope->op = O_ABCD;
                    } else if (ea_size == 1) {                        // EXG Ax,Ay
                        ope->eas = ea1; ope->eas.imode = EA_A;
                        ope->eas.isize = 0;                                // no .BWL
                        ope->ead = ea2; ope->ead.imode = EA_A;
                        ope->op = O_EXG;
                    } else {                                        // EXG Dx,Ay
                        ope->eas = ea1; ope->eas.imode = EA_A;
                        ope->eas.isize = 0;                                // no .BWL
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->op = O_EXG;
                    }
                } else if (ea_d) {                                // ABCD EXG ?
                    if (ea_size == 0) {                                // ABCD Dy,Dx
                        ope->eas = ea1; ope->eas.imode = EA_D;
                        ope->eas.isize = 0;                                // no .BWL
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->op = O_ABCD;
                    } else if (ea_size == 1) {                        // EXG Dy,Dx
                        ope->eas = ea1; ope->eas.imode = EA_D;
                        ope->eas.isize = 0;                                // no .BWL
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->op = O_EXG;
                    } else ill_op = true;
                }
                else if (ea_memory && ea_alterable) {            // AND Dn,Ea
                    ope->ead = ea1;
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->op = O_AND;
                } else ill_op = true;
            }
            else {                                            // AND ?
                if (ea_data) {                                    // AND Ea,Dn
                    ope->eas = ea1;
                    ope->ead = ea2; ope->ead.imode = EA_D;
                    ope->op = O_AND;
                } else ill_op = true;
            }
            break;
        case 0xE:    // ASx LSx ROXs ROx
            if (ea_size11) {                                // xxx Ea ?
                if (op11) {
                    if (System.CpuId > 1) {                     // 68020 BFxxx Ea
                        switch (op11_8) {
                            case 8: ope->op = O_BFTST; break;       // Ea, {offset:width}
                            case 9: ope->op = O_BFEXTU; break;      // Ea, {offset:width}, Dn
                            case 10: ope->op = O_BFCHG; break;      // Ea, {offset:width}
                            case 11: ope->op = O_BFEXTS; break;     // Ea, {offset:width}, Dn
                            case 12: ope->op = O_BFCLR; break;      // Ea, {offset:width}
                            case 13: ope->op = O_BFFFO; break;      // Ea, {offset:width}, Dn
                            case 14: ope->op = O_BFSET; break;      // Ea, {offset:width}
                            case 15: ope->op = O_BFINS; break;      // Dn, Ea, {offset:width}
                            default: ill_op = true; break;                // can not happen but anyway
                        }
                        if (ea_control || ea_d) {
                            ope->eas = ea1;
                            ope->ead.imode = EA_NONE;
                        } else ill_op = true;
                    } else ill_op = true;
                } else if (ea_memory && ea_alterable) {            // xxx Ea
                    switch (op11_9) {
                        case 0: ope->op = (op8) ? O_ASL : O_ASR; break;
                        case 1: ope->op = (op8) ? O_LSL : O_LSR; break;
                        case 2: ope->op = (op8) ? O_ROXL : O_ROXR; break;
                        case 3: ope->op = (op8) ? O_ROL : O_ROR; break;
                    }
                    ope->eas = ea1;
                    ope->eas.isize = 2;
                } else ill_op = true;
            } else {                                        // xxx ,Dn ?
                switch (op4_3) {
                    case 0: ope->op = (op8) ? O_ASL : O_ASR; break;
                    case 1: ope->op = (op8) ? O_LSL : O_LSR; break;
                    case 2: ope->op = (op8) ? O_ROXL : O_ROXR; break;
                    case 3: ope->op = (op8) ? O_ROL : O_ROR; break;
                }
                if (op5) {                                        // xxx Dx,Dn
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->ead = ea1; ope->ead.imode = EA_D;
                } else {                                        // xxx #,Dn
                    ope->eas = ea1; ope->eas.imode = EA_CST;
                    ope->eas.calc = (op11_9 == 0) ? 8 : op11_9;
                    ope->ead = ea1; ope->ead.imode = EA_D;
                }
            }
            break;
        case 0xF:    // LINEF
            if (op11_9 == 1) {              // my FPU
                if (System.is68881) {
                    ope->fpu = true;
                    switch(op8_6) {
                        case 0:     // cp general instruction
                            ope->eas = ea1;
                            ope->ead = ea1;
                            ope->op = O_FPU_OP_0;
                            break;
                        case 1:     // set on condition & test decrement & branch & trap
                            ope->eas = ea1;
                            ope->ead.imode = EA_NONE;
                            ope->op = O_FPU_OP_1;       // to get cc
                            switch (ea_mode) {
                                case 0:     // 000
                                case 2:     // 010
                                case 3:     // 011
                                case 4:     // 100
                                case 5:     // 101
                                case 6:     // 110
                                    ope->fop = 130;     // FS
                                    ope->fsize = 6;     // .B
                                    break;
                                case 1:      // 001
                                    ope->fop = 131;     // FDB
                                    ope->fsize = 8;     // no size
                                    ope->eas.imode = EA_D;
                                    ope->ead.imode = EA_DBCC;
                                    break;
                                default:     // 111
                                    switch (ea_reg) {
                                        case 0:     // FScc (xxx).W
                                        case 1:     // FScc (xxx).L
                                            ope->fop = 130;             // FS
                                            ope->fsize = 6;             // .B
                                            break;
                                        case 2:     // FTRAPcc.W #<data>
                                            ope->fop = 132;             // FTRAP
                                            ope->eas.imode = EA_IMM;    // #
                                            ope->eas.isize = 2;         // data .W
                                            ope->fsize = 4;             // .W
                                            break;
                                        case 3:     // FTRAPcc.L #<data>
                                            ope->fop = 132;             // FTRAP
                                            ope->eas.imode = EA_IMM;    // #
                                            ope->eas.isize = 4;         // data .L
                                            ope->fsize = 0;             // .L
                                            break;
                                        case 4:     // FTRAPcc
                                            ope->fop = 132;             // FTRAP
                                            ope->eas.imode = EA_NONE;
                                            ope->fsize = 8;             // no .size
                                            break;
                                        default:
                                            ope->op = O_LINEF;
                                            break;
                                    }
                                    break;
                            }
                            if (ope->op == O_LINEF) {
                                ope->fpu = false;
                            }
                            break;
                        case 2:     // cp branch on condition & nop
                            ope->op = O_FPU_bcc16;
                            ope->ead.calc = op & 0x1F;      // fpu cc code
                            break;
                        case 3:     // cp branch on condition
                            ope->op = O_FPU_bcc32;
                            ope->ead.calc = op & 0x1F;      // fpu cc code
                            break;
                        case 4:     // cp save ??
                            if ((ea_control && ea_alterable) || ea_iad) {   // fsave: control alterable or -(An)
                                ope->eas = ea1;
                                ope->fsize = 8;
                                ope->ead.imode = EA_NONE;
                                ope->op = O_FPU_save;
                            } else ope->op = O_LINEF;
                            break;
                        case 5:     // cp restore ??
                            if (ea_control || ea_iai) {   // yes frestore
                                ope->eas = ea1;
                                ope->fsize = 8;
                                ope->ead.imode = EA_NONE;
                                ope->op = O_FPU_restore;
                            } else ope->op = O_LINEF;
                            break;
                        default:
                            ope->op = O_LINEF;
                            break;
                    }
                } else {
                    ope->op = O_LINEF;  // not recognized
                }
            } else if (op11_9 == 0) {       // my MMU & 68030
                if (System.CpuId == 3) {
                    switch(op8_6) {
                        case 0:     // cp general instruction, PTEST, PVALID, PFLUSH, PLOAD, PMOVE
                            ope->eas = ea1;
                            ope->ead = ea1;
                            ope->op = O_MPU_OP_0;
                            break;
                        default:
                            ope->op = O_LINEF;
                            break;
                    }
                } else if (false) { // no 68851 System.is68851) {
                    switch(op8_6) {
                        case 0:     // cp general instruction, PTEST, PVALID, PFLUSH, PLOAD, PMOVE
                            ope->eas = ea1;
                            ope->ead = ea1;
                            ope->op = O_MPU_OP_0;
                            break;
                        case 1:     // set on condition & test decrement & branch & trap
                            ope->eas = ea1;
                            ope->ead.imode = EA_NONE;
                            switch (ea_mode) {
                                case 0:     // 000
                                case 2:     // 010
                                case 3:     // 011
                                case 4:     // 100
                                case 5:     // 101
                                case 6:     // 110
                                    ope->op = O_PScc;     // PScc ea
                                    break;
                                case 1:      // 001
                                    ope->op = O_PDBcc;     // PDB
                                    ope->eas.imode = EA_D;
                                    ope->ead.imode = EA_DBCC;
                                    break;
                                default:     // 111
                                    switch (ea_reg) {
                                        case 0:     // PScc (xxxx).W
                                            ope->op = O_PScc;
                                            break;
                                        case 1:     // PScc (xxxx).L
                                            ope->op = O_PScc;
                                            break;
                                        case 2:     // PTRAPcc.W #<data>
                                            ope->op = O_PTRAPcc16;      // PTRAP.W
                                            ope->eas.imode = EA_IMM;    // #
                                            ope->eas.isize = 2;         // data .W
                                            break;
                                        case 3:     // PTRAPcc.L #<data>
                                            ope->op = O_PTRAPcc32;      // PTRAP.L
                                            ope->eas.imode = EA_IMM;    // #
                                            ope->eas.isize = 4;         // data .L
                                            break;
                                        case 4:     // FTRAPcc
                                            ope->op = O_PTRAPcc;             // FTRAP
                                            ope->eas.imode = EA_NONE;
                                            break;
                                        default:
                                            ope->op = O_LINEF;
                                            break;
                                    }
                                    break;
                            }
                            if (ope->op == O_LINEF) {
                                ope->fpu = false;
                            }
                            break;
                        case 2:     // cp branch on condition & nop
                            ope->op = O_PBcc16;
                            ope->ead.calc = op & 0x3F;      // mpu cc code
                            break;
                        case 3:     // cp branch on condition
                            ope->op = O_PBcc32;
                            ope->ead.calc = op & 0x3F;      // mpu cc code
                            break;
                        case 4:     // cp save
                            if (ea_alterable || ea_iad) {           // psave
                                ope->eas = ea1;
                                ope->ead.imode = EA_NONE;
                                ope->op = O_PSAVE;
                            } else ope->op = O_LINEF;
                            break;
                        case 5:     // cp restore
                            if (ea_control || ea_iai) {   // yes prestore
                                ope->eas = ea1;
                                ope->ead.imode = EA_NONE;
                                ope->op = O_PRESTORE;
                            } else ope->op = O_LINEF;
                            break;
                        default:
                            ope->op = O_LINEF;
                            break;
                    }
                } else {
                    ope->op = O_LINEF;  // not recognized
                }
            } else if (op11_9 == 2) {       // 68040, MMU
                ope->op = O_LINEF;
            } else if (op11_9 == 2) {       // 68040, MOVE16
                ope->op = O_LINEF;
            } else {
                ope->op = O_LINEF;
            }
            if (ope->op == O_LINEF) {
                ope->fpu = false;
            }
            break;
    }
    if (ill_op) {
        ope->op = O_ILLEGAL;
        ope->eas.isize = 0;
    }
    return ill_op;
}

static void _decodeOp30_0(WORD op, OPDIS *ope) {
    BYTE opclass = (BYTE)((op >> 13) & 0x07);
    BYTE opmode = (BYTE)((op >> 10) & 0x07);
    BYTE omask = (BYTE)((op >> 5) & 0x0F);
    BYTE ofc = (BYTE)(op & 0x1F);
    switch (opclass) {
        case 0x0:       // PMOVE from/to TTx
            if (op & 0x00FF) {      // bits 7-0 must be zero, like the CPU
                ope->op = O_LINEF;
                break;
            }
            ope->op = (op & 0x1000) ? O_PMOVEFD : O_PMOVE;
            ope->eas.isize = 4;     // always .L
            if (op & 0x0200) {      // PMOVE reg to ea
                if (_ea_qual_is(ope->eas.imode, EA_CONTROL | EA_ALTERABLE)) {
                    if ((opmode == 2) || (opmode == 3)) {
                        ope->eas.reg = opmode+3;
                        ope->eas.imode = EA_PREG;
                    } else {
                        ope->op = O_LINEF;
                    }
                } else {
                    ope->op = O_LINEF;
                }
            } else {                //PMOVE ea to reg
                if (_ea_qual_is(ope->eas.imode, EA_CONTROL | EA_ALTERABLE)) {
                    if ((opmode == 2) || (opmode == 3)) {
                        ope->ead.reg = opmode+3;
                        ope->ead.imode = EA_PREG;
                    } else {
                        ope->op = O_LINEF;
                    }
                } else {
                    ope->op = O_LINEF;
                }
            }
            break;
        case 1:         // PFLUSH, PFLUSA, PFLUSHS, PLOAD
            switch (opmode) {
                case 0:     // PLOAD
                    if (_ea_qual_is(ope->eas.imode, EA_CONTROL | EA_ALTERABLE) && (omask == 0)) {
                        ope->op = (op & 0x0200) ? O_PLOADR : O_PLOADW;
                        ope->eas.imode = EA_NONE;
                    } else {
                        ope->op = O_LINEF;
                    }
                    break;
                case 1:     // PFLUSHA
                    if ((omask != 0) || (ofc != 0)) {
                        ope->op = O_LINEF;
                    } else {
                        ope->op = O_PFLUSHA;
                        ope->eas.imode = EA_NONE;
                        ope->ead.imode = EA_NONE;
                    }
                    break;
                case 4:     // PFLUSH fc only
                    ope->op = O_PFLUSH;
                    ope->eas.imode = ope->ead.imode = EA_NONE;
                    break;
                case 6:     // PFLUSH fc & ea
                    if (_ea_qual_is(ope->eas.imode, EA_CONTROL | EA_ALTERABLE)) {
                        ope->op = O_PFLUSH;
                        ope->eas.imode = EA_NONE;
                    } else {
                        ope->op = O_LINEF;
                    }
                    break;
                default:    //
                    ope->op = O_LINEF;
                    break;
            }
            break;
        case 2:         // PMOVE from/to pmmu reg
            ope->op = (op & 0x1000) ? O_PMOVEFD : O_PMOVE;
            if (op & 0x0200) {      // PMOVE reg to ea
                if (_ea_qual_is(ope->eas.imode, EA_CONTROL | EA_ALTERABLE)) {
                    ope->eas.imode = EA_PREG;
                    ope->eas.isize = mmu30_reg_isize[opmode];
                    ope->eas.reg = opmode;
                    if ((ope->eas.reg == 1) || (ope->eas.reg > 3)) {
                        ope->op = O_LINEF;
                    }
                } else {
                    ope->op = O_LINEF;
                }
            } else {                //PMOVE ea to reg
                if (_ea_qual_is(ope->eas.imode, EA_CONTROL | EA_ALTERABLE)) {
                    ope->eas.isize = mmu30_reg_isize[opmode];
                    ope->ead.imode = EA_PREG;
                    ope->ead.reg = opmode;
                    if ((ope->ead.reg == 1) || (ope->ead.reg > 3)) {
                        ope->op = O_LINEF;
                    }
                } else {
                    ope->op = O_LINEF;
                }
            }
            break;
        case 3:         // PMOVE to/from MMUSR
            ope->eas.isize = 2;     // always .W
            ope->op = O_PMOVE;
            if (op & 0x0200) {      // PMOVE reg to ea
                if (_ea_qual_is(ope->eas.imode, EA_ALTERABLE | EA_CONTROL)) {
                    if (opmode == 0) {
                        ope->eas.imode = EA_PREG;
                        ope->eas.reg = 4;
                    } else {
                        ope->op = O_LINEF;
                    }
                } else {
                    ope->op = O_LINEF;
                }
            } else {                // PMOVE ea to reg
                if (_ea_qual_is(ope->eas.imode, EA_ALTERABLE | EA_CONTROL)) {
                    if (opmode == 0) {
                        ope->ead.imode = EA_PREG;
                        ope->ead.reg = 4;
                    } else {
                        ope->op = O_LINEF;
                    }
                } else {
                    ope->op = O_LINEF;
                }
            }
            break;
        case 4:         // PTEST
            if (_ea_qual_is(ope->ead.imode, EA_CONTROL | EA_ALTERABLE)) {
                ope->op = (op & 0x0200) ? O_PTESTR : O_PTESTW;
                ope->ead.imode = EA_NONE;
            } else {
                ope->op = O_LINEF;
            }
            break;
        default:
            ope->op = O_LINEF;
            break;
    }
}

static void _decodeOp51_0(WORD op, OPDIS *ope) {
    BYTE opclass = (BYTE)((op >> 13) & 0x07);
    BYTE opmode = (BYTE)((op >> 10) & 0x07);
    BYTE omask = (BYTE)((op >> 5) & 0x0F);
    BYTE ofc = (BYTE)(op & 0x1F);
    switch (opclass) {
        case 0x0:       //
            ope->op = O_LINEF;
            break;
        case 1:         // PFLUSH, PFLUSA, PFLUSHS, PLOAD
            switch (opmode) {
                case 0:     // PLOAD
                    if (_ea_qual_is(ope->eas.imode, EA_CONTROL | EA_ALTERABLE) && (omask == 0)) {
                        ope->op = (op & 0x0200) ? O_PLOADR : O_PLOADW;
                        ope->eas.imode = EA_NONE;
                    } else {
                        ope->op = O_LINEF;
                    }
                    break;
                case 1:     // PFLUSHA
                    if ((omask != 0) || (ofc != 0)) {
                        ope->op = O_LINEF;
                    } else {
                        ope->op = O_PFLUSHA;
                        ope->eas.imode = EA_NONE;
                        ope->ead.imode = EA_NONE;
                    }
                    break;
                case 2:     // PVALID VAL,ea
                    if (_ea_qual_is(ope->ead.imode, EA_CONTROL | EA_ALTERABLE)) {
                        ope->op = O_PVALID;
                        ope->eas.imode = EA_PREG;
                        ope->eas.reg = 5;          // for VAL
                        ope->eas.isize = 4;
                    } else {
                        ope->op = O_LINEF;
                    }
                    break;
                case 3:     // PVALID An,ea
                    if (_ea_qual_is(ope->ead.imode, EA_CONTROL | EA_ALTERABLE)) {
                        ope->op = O_PVALID;
                        ope->eas.imode = EA_A;
                        ope->eas.reg = ofc & 7;
                        ope->eas.isize = 4;
                    } else {
                        ope->op = O_LINEF;
                    }
                    break;
                case 4:     // PFLUSH fc only
                    ope->op = O_PFLUSH;
                    ope->eas.imode = ope->ead.imode = EA_NONE;
                    break;
                case 5:     // PFLUSHS fc & shared
                    ope->op = O_PFLUSHS;
                    ope->eas.imode = EA_NONE;
                    ope->ead.imode = EA_NONE;
                    break;
                case 6:     // PFLUSH fc & ea
                    ope->op = O_PFLUSH;
                    ope->eas.imode = EA_NONE;
                    break;
                default:    // PFLUSHS fc & ea & shared
                    ope->op = O_PFLUSHS;
                    ope->eas.imode = EA_NONE;
                    break;
            }
            break;
        case 2:         // PMOVE from/to pmmu reg
            if (op & 0x0200) {      // PMOVE reg to ea
                if (_ea_qual_is(ope->eas.imode, EA_ALTERABLE)) {
                    ope->eas.imode = EA_PREG;
                    ope->eas.isize = pmmu_reg_isize[opmode];
                    ope->eas.reg = opmode;
                    ope->op = O_PMOVE;
                    if ((ope->eas.reg >= 1) && (ope->eas.reg <= 3)) {
                        if ((ope->eas.imode == EA_D) || (ope->eas.imode == EA_A)) {
                            ope->op = O_LINEF;
                        }
                    }
                } else {
                    ope->op = O_LINEF;
                }
            } else {                //PMOVE ea to reg
                ope->eas.isize = pmmu_reg_isize[opmode];
                ope->ead.imode = EA_PREG;
                ope->ead.isize = pmmu_reg_isize[opmode];
                ope->ead.reg = opmode;
                ope->op = O_PMOVE;
                if ((ope->ead.reg >= 1) && (ope->ead.reg <= 3)) {
                    if ((ope->eas.imode == EA_D) || (ope->eas.imode == EA_A)) {
                        ope->op = O_LINEF;
                    }
                }
            }
            break;
        case 3:         // PMOVE to/from BADx/BACx, PSR, PCSR
            ope->eas.isize = 2;     // always .W
            if (op & 0x0200) {      // PMOVE reg to ea
                if (!(_ea_qual_is(ope->eas.imode, EA_ALTERABLE))) {
                    ope->op = O_LINEF;
                    break;
                }
                ope->eas.imode = EA_PREG;
                switch(opmode) {
                    case 0:     // PSR
                        ope->eas.reg = 24;
                        break;
                    case 1:     // PCSR
                        ope->eas.reg = 25;
                        break;
                    case 4:     // BAD n
                        ope->eas.reg = 8 + ((op >> 2) & 7);
                        break;
                    case 5:     // BAC n
                        ope->eas.reg = 16 + ((op >> 2) & 7);
                        break;
                    default:
                        ope->op = O_LINEF;
                        break;
                }
            } else {                // PMOVE ea to reg
                ope->ead.imode = EA_PREG;
                switch(opmode) {
                    case 0:     // PSR
                        ope->ead.reg = 24;
                        break;
                    case 1:     // PCSR
                        ope->ead.reg = 25;
                        break;
                    case 4:     // BAD n
                        ope->ead.reg = 8 + ((op >> 2) & 7);
                        break;
                    case 5:     // BAC n
                        ope->ead.reg = 16 + ((op >> 2) & 7);
                        break;
                    default:
                        ope->op = O_LINEF;
                        break;
                }
            }
            break;
        case 4:         // PTEST
            if (_ea_qual_is(ope->ead.imode, EA_CONTROL | EA_ALTERABLE)) {
                ope->op = (op & 0x0200) ? O_PTESTR : O_PTESTW;
                ope->ead.imode = EA_NONE;
            } else {
                ope->op = O_LINEF;
            }
            break;
        case 5:         // PFLUSHR
            if ((ope->eas.imode == EA_A) || (ope->eas.imode == EA_D)) {
                ope->op = O_LINEF;
            } else {
                ope->ead.imode = EA_NONE;
            }
            break;
        default:
            ope->op = O_LINEF;
            break;
    }
}

static void _decodeOp81_0(WORD op, OPDIS *ope) {
    BYTE opclass = (BYTE)((op >> 13) & 0x07);
    BYTE oprx = (BYTE)((op >> 10) & 0x07);
    BYTE opry = (BYTE)((op >> 7) & 0x07);
    BYTE opextension = (BYTE)(op & 0x7F);
    
    switch (opclass) {
        case 0x0:       // fop Fpm to Fpn
            ope->fop = opextension;
            ope->eas.imode = EA_FP;
            ope->eas.reg = oprx;
            ope->ead.imode = EA_FP;
            ope->ead.reg = opry;
            ope->fsize = 2;         // .X size
            break;
        case 0x1:       // reserved
            ope->op = O_LINEF;
            break;
        case 0x2:       // fop memory to Fpn
            if (oprx == 7) {    // move constant ?
                {                                   // like the CPU: opcode EA field ignored
                    ope->fop = 129;                 // FMOVECR
                    ope->eas.imode = EA_FMOVECR;
                    ope->eas.reg = opextension;     // constant
                    ope->ead.imode = EA_FP;
                    ope->ead.reg = opry;            // fp reg
                    ope->fsize = 2;                 // .X
                }
            } else {
                ope->fop = opextension;
                ope->fsize = oprx;                  // .size
                ope->ead.imode = EA_FP;
                ope->ead.reg = opry;                // fp reg
            }
            break;
        case 0x3:       // fmove Fpm to Ea
            if (oprx <= 7) {                         // oprx is destination format, opextension is K-factor if needed
                {                                   // k-factor (P); ignored for other formats, like the CPU
                    ope->fop = 0;                   // FMOVE
                    ope->eas.imode = EA_FP;
                    ope->eas.reg = opry;            // fp reg
                    ope->fsize = oprx;              // .size
                }
            } else ope->op = O_LINEF;
            break;
        case 0x4:       // fmove Ea to control register (bits 9-0 ignored, like the CPU)
            {
                if ((oprx == 1) || (oprx == 2) || (oprx == 4)) {
                    ope->fop = 0;               // FMOVE
                } else {
                    ope->fop = 128;             // FMOVEM
                }
                ope->eas.isize = 4;         // dword
                ope->fsize = 0;             // .L size
                ope->ead.imode = EA_FMOVEFPCR;
                ope->ead.reg = oprx;        // list of regs
            }
            break;
        case 0x5:       // fmove control register to Ea (bits 9-0 ignored, like the CPU)
            {
                if ((oprx == 1) || (oprx == 2) || (oprx == 4)) {
                    ope->fop = 0;               // FMOVE
                } else {
                    ope->fop = 128;             // FMOVEM
                }
                ope->eas.isize = 4;           // dword
                ope->ead.isize = 4;           // dword
                ope->fsize = 0;               // .L size
                ope->eas.imode = EA_FMOVEFPCR;
                ope->eas.reg = oprx;          // list of regs
            }
            break;
        case 0x6:       // fmovem Ea to fp regs
            if (((op >> 8) & 7) == 0) { // legal encoding
                switch ((op >> 11) & 3) {   // mode
                    case 0: // static MSB: FP0, LSB:FP7 -(An)
                        ope->op = O_LINEF;      // illegal here
                        break;
                    case 2: // static MSB: FP0, LSB:FP7 (An)+ or control ea
                        ope->fop = 128;             // FMOVEM
                        ope->fsize = 2;             // .X size
                        ope->ead.imode = EA_FMOVEMSD;
                        ope->ead.reg = op & 0xFF;
                        break;
                    case 1: // dynamic -(An)
                        ope->op = O_LINEF;      // illegal here
                        break;
                    case 3: // dynamic (An)+ or control ea, here no check
                        ope->fop = 128;             // FMOVEM
                        ope->fsize = 2;             // .X size
                        ope->ead.imode = EA_FMOVEMDD;
                        ope->ead.reg = (op >> 4) & 7;
                        break;
                }
            } else ope->op = O_LINEF;
            break;
        case 0x7:       // fmovem fp regs to Ea
            if (((op >> 8) & 7) == 0) { // legal encoding
                switch ((op >> 11) & 3) {   // mode
                    case 0: // static MSB: FP0, LSB:FP7 -(An)
                        if (ope->ead.imode != EA_IAD) {
                            ope->op = O_LINEF;
                        } else {
                            ope->fop = 128;             // FMOVEM
                            ope->fsize = 2;             // .X size
                            ope->eas.imode = EA_FMOVEMSU;
                            ope->eas.reg = op & 0xFF;
                        }
                        break;
                    case 2: // static MSB: FP0, LSB:FP7 control ea, NOT (An)+
                        if (ope->ead.imode == EA_IAI) {
                            ope->op = O_LINEF;
                        } else {
                            ope->fop = 128;             // FMOVEM
                            ope->fsize = 2;             // .X size
                            ope->eas.imode = EA_FMOVEMSD;
                            ope->eas.reg = op & 0xFF;
                        }
                        break;
                    case 1: // dynamic -(An)
                        if (ope->ead.imode != EA_IAD) {
                            ope->op = O_LINEF;
                        } else {
                            ope->fop = 128;             // FMOVEM
                            ope->fsize = 2;             // .X size
                            ope->eas.imode = EA_FMOVEMDU;
                            ope->eas.reg = (op >> 4) & 7;
                        }
                        break;
                    case 3: // dynamic control ea, here no check, not (An)+
                        if (ope->ead.imode == EA_IAI) {
                            ope->op = O_LINEF;
                        } else {
                            ope->fop = 128;             // FMOVEM
                            ope->fsize = 2;             // .X size
                            ope->eas.imode = EA_FMOVEMDD;
                            ope->eas.reg = (op >> 4) & 7;
                        }
                        break;
                }
            } else ope->op = O_LINEF;
            break;
        default:        // no more
            fprintf(stderr, "strange bug\n");
            break;
    }
    if ((opclass == 0x0) || ((opclass == 0x2) && (oprx != 7))) {
        if (opcode_F[opextension][1] == 'O')    // "FOPxx": unassigned opmode, F-line like the CPU
            ope->op = O_LINEF;
    }
    if (ope->op == O_LINEF) ope->fpu = false;
}

DWORD Cpu30_Disassemble (DWORD start, BYTE fc, char * out, bool view) {
    char *p = out;          // hex dump of op
    DWORD ea_addr;          // current address for ea decoding (can add dump)
    DWORD addr = start;     // current address for decode
    
    char szCode[128];       // full char buffer for mnemonic
    char *c = szCode;       // mnemonic current ptr
    
    OPDIS ope;              // current ope
    WORD op;                // opcode
    WORD fop = 0x0000;               // fpu opcode complement
    WORD pop = 0x0000;               // mpu opcode complement

    WORD data = 0;          // some data
    WORD data2 = 0;
    EXTW extw;              // for ea complement

    __disFc = fc;           // current function code or peek memory
    
    op = PeekWORD(addr, fc);                            // read opcode
    if (view) {
        p = append_daword(p, op);
        *p++ = ' ';
    }
    addr += 2;
    dis_stage1(op, &ope);                               // first stage disassembling
    
    switch (ope.op) {
        case O_FPU_OP_0:                                    // first kind of fpu opcodes
            fop = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, fop);
                *p++ = ' ';
            }
            _decodeOp81_0(fop, &ope);
            break;
        case O_FPU_OP_1:
            fop = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, fop);
                *p++ = ' ';
            }
            ope.ead.reg = fop & 0x1F;                   // predicate
            break;
        case O_FPU_bcc16:
            ope.fop = 133;
            ope.eas.imode = EA_FBCC16;
            ope.ead.reg = op & 0x1F;                   // predicate
            data = PeekWORD(addr, __disFc);
            if ((data == 0) && (ope.ead.reg == 0)){
                if (view) {
                    p = append_daword(p, data);
                    *p++ = ' ';
                }
                ope.op = O_FPU_nop;
                ope.eas.imode = EA_NONE;
                ope.ead.imode = EA_NONE;
                addr += 2;
                break;
            }
            break;
        case O_FPU_bcc32:
            ope.fop = 133;
            ope.eas.imode = EA_FBCC32;
            ope.ead.reg = op & 0x1F;                   // predicate
            break;
        case O_MPU_OP_0:                               // first kind of mpu opcodes
            pop = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, pop);
                *p++ = ' ';
            }
            if (System.CpuId == 3) {
                _decodeOp30_0(pop, &ope);
            } else {
                _decodeOp51_0(pop, &ope);
            }
            break;
        default:
            break;
    }
    // append the OP
    if ((ope.op == O_FPU_OP_0) || (ope.op == O_FPU_OP_1)) {
        if (ope.fop < 133) {
            c = append_str(c, opcode_F[ope.fop]);
        } else {
            fprintf(stderr, "unknown fop\n");
        }
    } else {
        c = append_str(c, opcode_T[ope.op]);
    }
    
    // append cc codes & get ext words for special ones
    switch (ope.op) {
        case O_BCC:
        case O_SCC:
        case O_TRAPCC:
            c = append_str(c, condcode_T[(op & 0x0F00) >> 8]);
            break;
        case O_DBCC:
            c = append_str(c, condcodeDB_T[(op & 0x0F00) >> 8]);
            break;
        case O_MULL:
        case O_DIVL:
            data = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, data);
                *p++ = ' ';
            }
            if (data & 0x0800) *(c-3) = 'S';
            if (ope.op == O_DIVL) {
                if ((data & 0x0007) != ((data >> 12) & 0x0007)) {
                    if ((data & 0x0400) == 0) {
                        *(c-2) = 'L'; *(c-1) = '.'; *c++ = 'L';
                    }
                }
            }
            break;
        case O_MOVEM:
            data = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, data);
                *p++ = ' ';
            }
            if (ope.eas.imode == EA_MOVEM) {
                ope.eas.data.w[0] = data;
                ope.eas.calc = (ope.ead.imode == EA_IAD);    // reverse order of mask for -(An) mode
            } else {
                ope.ead.data.w[0] = data;
                ope.ead.calc = 0;
            }
            break;
        case O_CAS:
            c = append_str(c, size_T[ope.ead.isize]);       // add size
            *c++ = ' ';
            extw.w = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, extw.w);
                *p++ = ' ';
            }
            *c++ = 'D';
            *c++ = hex[extw.w & 00007];
            *c++ = ',';
            *c++ = 'D';
            *c++ = hex[(extw.w & 00700) >> 6];
            break;
        case O_CAS2:
            c = append_str(c, size_T[ope.ead.isize]);       // add size
            *c++ = ' ';
            data = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, data);
                *p++ = ' ';
            }
            // *c++ = ' ';
            data2 = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, data2);
                *p++ = ' ';
            }
            break;
        case O_MOVEC:
            extw.w = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, extw.w);
                *p++ = ' ';
            }
            if (op & 0x0001) {                                // movec Rn,Rc
                ope.eas.imode = (extw.da) ? EA_A : EA_D;
                ope.eas.reg = extw.reg;
                ope.ead.imode = EA_MOVEC;
                ope.ead.data.w[0] = (extw.w ) & 0x0FFF;
            } else {                                        // movec Rc,Rn
                ope.ead.imode = (extw.da) ? EA_A : EA_D;
                ope.ead.reg = extw.reg;
                ope.eas.imode = EA_MOVEC;
                ope.eas.data.w[0] = (extw.w ) & 0x0FFF;
            }
            break;
        case O_MOVES:
            extw.w = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, extw.w);
                *p++ = ' ';
            }
            if (extw.wl) {                                    // moves Rn,Ea
                ope.ead = ope.eas;
                ope.eas.imode = (extw.da) ? EA_A : EA_D;
                ope.eas.reg = extw.reg;
            } else {                                        // moves Ea,Rn
                ope.ead.imode = (extw.da) ? EA_A : EA_D;
                ope.ead.reg = extw.reg;
            }
            break;
        case O_PACK:
        case O_UNPK:
            data = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, data);
                *p++ = ' ';
            }
            break;
        case O_CMP2:
            extw.w = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, extw.w);
                *p++ = ' ';
            }
            if (extw.w & 0x0800) { // is CHK2
                *(c-3) = 'H'; *(c-2) = 'K';
            }
            break;
        case O_FPU_bcc16:
        case O_FPU_bcc32:
        case O_FPU_OP_1:
            c = append_str(c, condcode_F[ope.ead.reg]);
            break;
        case O_PDBcc:
            data = PeekWORD(addr, __disFc);
            c = append_str(c, condcode_P[data & 0x3F]);
            addr += 2;
            break;
        case O_PBcc16:
        case O_PBcc32:
        case O_PScc:
        case O_PTRAPcc16:
        case O_PTRAPcc32:
        case O_PTRAPcc:
            c = append_str(c, condcode_P[ope.ead.reg]);
            break;
        case O_BFTST:
        case O_BFEXTU:
        case O_BFCHG:
        case O_BFEXTS:
        case O_BFCLR:
        case O_BFFFO:
        case O_BFSET:
        case O_BFINS:
            data = PeekWORD(addr, __disFc);
            addr += 2;
            if (view) {
                p = append_daword(p, data);
                *p++ = ' ';
            }
            if (ope.op == O_BFINS) {
                *c++ = ' '; *c++ = 'D';
                *c++ = hex[(data >> 12) & 7];
                *c++ = ',';
            }
            break;
        default:
            break;
    }

    // append size from eas, then eas, then ead
    if (ope.op != O_ILLEGAL) {
        switch (ope.op) {
            case O_BCHG:
            case O_BCLR:
            case O_BSET:
            case O_BTST:
                c = append_str(c, size_T[ope.ead.isize]);
                break;
            case O_PACK:
            case O_UNPK:
                break;
            case O_TRAPCC:
                if ((op & 0x03) == 2) {
                    c = append_str(c, ".W");
                } else if ((op & 0x03) == 3) {
                    c = append_str(c, ".L");
                }
                break;
            case O_CAS:     // already done
            case O_CAS2:     // already done
            case O_MULL:
            case O_DIVL:
            case O_FPU_save:
            case O_FPU_restore:
            case O_FPU_bcc16:
            case O_FPU_bcc32:
            case O_BFTST:
            case O_BFEXTU:
            case O_BFCHG:
            case O_BFEXTS:
            case O_BFCLR:
            case O_BFFFO:
            case O_BFSET:
            case O_BFINS:   // no size
            case O_FPU_nop:    // no size too
                break;
            case O_FPU_OP_1:
            case O_FPU_OP_0:
                if (ope.fsize <= 7) {
                    c = append_str(c, format_F[ope.fsize]);
                    ope.eas.isize = size_F[ope.fsize];
                    ope.ead.isize = size_F[ope.fsize];
                // } else { fprintf(stderr, "strange fsize %d\n", ope.fsize);
                }
                break;
            case O_PBcc16:
            case O_PTRAPcc16:
                c = append_str(c, ".W");
                break;
            case O_PBcc32:
            case O_PTRAPcc32:
                c = append_str(c, ".L");
                break;
            case O_PFLUSH:
            case O_PFLUSHS:
            case O_PLOADR:
            case O_PLOADW:
            case O_PTESTR:
            case O_PTESTW:      // add fc part
                *c++ = ' ';
                if (pop & 0x0010) {             // fc direct
                    *c++ = '#';
                    *c++ = hex[pop & 0xF];
                } else if (pop & 0x0008) {        // fc in Dn
                    *c++ = 'D';
                    *c++ = hex[pop & 0x7];
                } else if ((pop & 0x1F) == 0) { // fc in sfc
                    c = append_str(c, "SFC");
                } else if ((pop & 0x1F) == 1) { // fc in dfc
                    c = append_str(c, "DFC");
                } else {
                    c = append_str(c, "???");
                }
                if ((ope.op == O_PFLUSHS) || (ope.op == O_PFLUSH)) {    // add mask
                    *c++ = ','; *c++='#';
                    *c++ = hex[(pop >> 5) & 0xF];
                }
                *c++ = ',';
                break;
            case O_PDBcc:
            case O_PFLUSHA:     // no size
            case O_PRESTORE:
            case O_PSAVE:
                break;
            case O_PMOVE:
                c = append_str(c, pmmu_reg_size[ope.eas.isize]);
                break;
            default:
                c = append_str(c, size_T[ope.eas.isize]);
                break;
        }
        // add EAS
        ea_addr = addr;
        if (ope.eas.imode != EA_NONE) {
            if (*(c-1) != ',')
                *c++ = ' ';
            c = append_ea(c, &(ope.eas), &addr, view);
            if ((ope.op == O_PFLUSH) || (ope.op == O_PFLUSHS)) {
                *c++ = ',';
                c = append_dec(c, ope.eas.data.b[1]);
            }
        }
        if (view) {
            while (ea_addr != addr) {
                p = append_daword(p, PeekWORD(ea_addr, __disFc));
                *p++ = ' ';
                ea_addr += 2;
            }
        }
        // add EAD
        ea_addr = addr;
        if (ope.ead.imode != EA_NONE) {
            *c++ = ',';
            c = append_ea(c, &(ope.ead), &addr, view);
        }
        if (view) {
            while (ea_addr != addr) {
                p = append_daword(p, PeekWORD(ea_addr, __disFc));
                *p++ = ' ';
                ea_addr += 2;
            }
        }
        
        // complete specials OPS
        switch (ope.op) {
            case O_PACK:
            case O_UNPK:
                *c++ = ','; *c++ = '#';
                c = append_word(c, data);
                break;
            case O_CMP2:
                *c++ = ',';
                if (extw.da) *c++ = 'A';
                else *c++ = 'D';
                *c++ = hex[extw.reg & 7];
                break;
            case O_CAS2:          // add all !!!
                *c++ = ' ';
                *c++ = 'D'; *c++ = hex[data & 0x07];
                *c++ = ':';
                *c++ = 'D'; *c++ = hex[data2 & 0x07];
                *c++ = ',';
                *c++ = 'D'; *c++ = hex[(data >> 6) & 0x07];
                *c++ = ':';
                *c++ = 'D'; *c++ = hex[(data2 >> 6) & 0x07];
                *c++ = ','; *c++ = '(';
                *c++ = (data & 0x8000) ? 'A' : 'D';
                *c++ = hex[(data >> 12) & 0x07];
                *c++ = ')'; *c++ = ':'; *c++ = '(';
                *c++ = (data2 & 0x8000) ? 'A' : 'D';
                *c++ = hex[(data2 >> 12) & 0x07];
                *c++ = ')';
                break;
            case O_MULL:
                *c++ = ',';
                if (data & 0x400) {                                 // 64 bits : Dh:Dl
                    *c++ = 'D'; *c++ = hex[data & 0x0007];
                    *c++ = ':';
                    *c++ = 'D'; *c++ = hex[(data & 0x7000) >> 12];
                } else {
                    *c++ = 'D'; *c++ = hex[(data & 0x7000) >> 12];
                }
                break;
            case O_DIVL:
                *c++ = ',';
                if ((data & 0x0400) || ((data & 0x0007) != ((data >> 12) & 0x0007))) {    // Dr:Dq
                    *c++ = 'D'; *c++ = hex[data & 0x0007];
                    *c++ = ':';
                    *c++ = 'D'; *c++ = hex[(data & 0x7000) >> 12];
                } else {
                    *c++ = 'D'; *c++ = hex[(data & 0x7000) >> 12];
                }
                break;
            case O_BFTST:   // Ea, {offset:width}
            case O_BFCHG:   // Ea, {offset:width}
            case O_BFCLR:   // Ea, {offset:width}
            case O_BFSET:   // Ea, {offset:width}
            case O_BFINS:   // Dn, Ea, {offset:width}
                *c++ = '{';
                if (data & 0x0800) {
                    *c++ = 'D'; *c++ = hex[(data >> 6) & 7];
                } else {
                    c = append_dec(c, (data >> 6) & 0x1F);
                }
                *c++ = ':';
                if (data & 0x0020) {
                    *c++ = 'D'; *c++ = hex[data & 7];
                } else {
                    data2 = data & 0x1F;
                    c = append_dec(c, (data2 == 0) ? 32 : data2);
                }
                *c++ = '}';
                break;
            case O_BFEXTU:  // Ea, {offset:width}, Dn
            case O_BFEXTS:  // Ea, {offset:width}, Dn
            case O_BFFFO:   // Ea, {offset:width}, Dn
                *c++ = '{';
                if (data & 0x0800) {
                    *c++ = 'D'; *c++ = hex[(data >> 6) & 7];
                } else {
                    c = append_dec(c, (data >> 6) & 0x1F);
                }
                *c++ = ':';
                if (data & 0x0020) {
                    *c++ = 'D'; *c++ = hex[data & 7];
                } else {
                    data2 = data & 0x1F;
                    c = append_dec(c, (data2 == 0) ? 32 : data2);
                }
                *c++ = '}'; *c++ = ',';
                *c++ = 'D'; *c++ = hex[(data >> 12) & 7];
                break;
            case O_PTESTW:
            case O_PTESTR:
                *c++ = ','; *c++ = '#';
                *c++ = hex[(pop >> 10) & 7];
                if (pop & 0x0100) {
                    *c++ = ','; *c++ = 'A';
                    *c++ = hex[(pop >> 5) & 7];
                }
                break;
            case O_FPU_OP_0:    // for .P format
                if ((fop & 0xE000) == 0x6000) {
                    if (ope.fsize == 3) {           // {k}
                        int k = (fop & 0x7F);
                        *c++ = ' ';
                        *c++ = '{';
                        if (k & 0x40) {
                            *c++ = '-';
                            k = 0x80 - k;
                        }
                        if (k > 9) {
                            *c++ = '0' + (k/10);
                            k = k % 10;
                        }
                        *c++ = '0' + k;
                        *c++ = '}';
                    } else if (ope.fsize == 7) {    // {Dn}
                        *c++ = ' ';
                        *c++ = '{';
                        *c++ = 'D';
                        *c++ = '0' + ((fop >> 4) & 0x07);
                        *c++ = '}';
                    }
                }
                break;
            default:
                break;
        }
    }
    *c++ = 0x00;
    
    if (view) {
        while ((p - out) < 27) *p++ = ' ';
    }
    p = append_str(p, szCode);
    return addr;
}
