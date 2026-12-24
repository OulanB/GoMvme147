//
//  mmu30_ops.c
//  Mvme147
//
//  68030 PMMU instructions (PFLUSH, PLOAD, PMOVE, PTEST): decoding of the extension
//  word (table __opsp_0) and execution in fast format (_QOP_pmmu0).
//  (extracted from mc68030.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 11/02/2021. & Claude
//

#include "cpu30_int.h"
#include "mmu30.h"


static BYTE __PmoveIsize[] = {
        4, 0, 8, 8, 2, 4, 4 // 0    TC  n/a SRP CRP MMUSR TT0 TT1
};

//
// 030 MMU opcodes old
//
static void _OP30_pflusha(CPU30 *c30, const OP *ope) {    // no ea needed
    Mmu30_AtcFlushAll(c30);
}
static void _OP30_pflushFc(CPU30 *c30, const OP *ope) {    // no ea needed
    WORD pop = cpu->lastPop;
    Mmu30_AtcFlush(c30, Mmu30_DecodeFc(c30, pop), (pop >> 5) & 7, false, 0);
}
static void _OP30_pflushFcEa(CPU30 *c30, const OP *ope) {    // ea in eas
    WORD pop = cpu->lastPop;
    Mmu30_AtcFlush(c30, Mmu30_DecodeFc(c30, pop), (pop >> 5) & 7, true, cpu->s.addr.l);
}
static void _OP30_pload(CPU30 *c30, const OP *ope) {    // ea in eas, no read
    WORD pop = cpu->lastPop;
    Mmu30_Load(c30, Mmu30_DecodeFc(c30, pop), cpu->s.addr.l, (pop & 0x0200) ? false : true);
}
static void _OP30_pmoveReg(CPU30 *c30, const OP *ope) {    // ea in eas, be carefull, deal with different access
    cpu->wead = true;                  // then do the write
    cpu->result.l = cpu->s.data.l;
    cpu->result2.l = cpu->s.data2.l;
//    fprintf(stderr, "P30MOVE Preg, Ea\n");
}

static void _OP30_pmoveEa(CPU30 *c30, const OP *ope) {    // ea in eas, be carefull, deal with different access
//    fprintf(stderr, "P30MOVE Ea, Preg\n");
    cpu->result.l = cpu->s.data.l;
    cpu->result2.l = cpu->s.data2.l;
}

static void _OP30_ptest(CPU30 *c30, const OP *ope) {    // ea in eas
    WORD pop = cpu->lastPop;
    BYTE fc = 0;
    if (pop & 0x0010) {
        fc = pop & 0x0007;
    } else if (pop & 0x0008) {
        fc = cpu->R[pop & 7].b[0] & 7;
    } else if ((pop & 0x1F) == 0) {
        fc = cpu->SFC & 7;
    } else if ((pop & 0x1F) == 1) {
        fc = cpu->DFC & 7;
    } else {
        fprintf(stderr, "unknown fc : %02X\n", pop & 0x001F);
    }
    BYTE level = (pop >> 10) & 7;
    BYTE reg = (pop >> 5) & 0xF;
    if ((level == 0) && (reg != 0)) {
        fprintf(stderr, "P30TEST Ea illegal -> LINE F\n");
        cpu->vector = 11;       // line F
        return;
    }
    DWORD res = Mmu30_Test(c30, fc, level, cpu->s.addr.l, (pop & 0x0200) ? 0 : 1);
    if (reg > 7) {
        cpu->R[reg].l = res;
    }
//    fprintf(stderr, " %04X\n", cpu->MMUSR.w);
}


//
// create adjustement opp struct
// by default : op is sd, no reas, no read, no wead
// ea is in eas
//

void Mmu30_DecodeOp0(WORD op, OPP0 *opp) {
    BYTE opclass = (BYTE)((op >> 13) & 0x07);
    BYTE opmode = (BYTE)((op >> 10) & 0x07);
    BYTE oprw = (BYTE)((op >> 9) & 0x01);
    BYTE opmask = (BYTE)((op >> 5) & 0x0F);
    BYTE opfc = (BYTE)(op & 0x1F);
    opp->ea = 1;            // one eas by default
    opp->newEa.imode = EA_NONE;
    opp->mode = opmode;
    opp->rw = oprw;
    opp->mask = opmask;
    opp->fc = opfc;
    opp->vector = 8;    // priviledged by default
    opp->eaclass = 0;   // all ea allowed
    opp->cycles = 0;
    switch (opclass) {
        case 0x0:       //                  PMOVE from/to TTx
            if ((opmode != 2) && (opmode != 3)) {
                opp->vector = V_LINEF;
            } else if ((op & 0xFF) != 0) {
                opp->vector = V_LINEF;
            } else {
                opp->eaclass = EA_ALTERABLE | EA_CONTROL;
                if (oprw) {      // PMOVE reg to ea
                    opp->ea = 3;
                    opp->opp = _OP30_pmoveReg;
                    opp->newEa.imode = EA_PREG;
                    opp->newEa.reg = opmode+3;
                    opp->newEa.isize = 4;
                    opp->cycles = 50;           // average
                } else {                //PMOVE ea to reg
                    opp->ea = 2;
                    opp->opp = _OP30_pmoveEa;
                    opp->newEa.imode = EA_PREG;
                    opp->newEa.reg = opmode+3;
                    opp->newEa.isize = 4;
                    
                }
            }
            break;
        case 1:         // PFLUSH, PFLUSA, PFLUSHS, PLOAD
            switch (opmode) {
                case 0:     // PLOAD
                    opp->eaclass = EA_CONTROL | EA_ALTERABLE;
                    if ((op & 0x01E0) == 0) {       // 001 000 R/W 0000 FC
                        opp->opp = _OP30_pload;
                    } else {
                        opp->vector = V_LINEF;
                    }
                    break;
                case 1:     // PFLUSHA
                    if ((opmask != 0) || (opfc != 0)) {
                        opp->vector = V_LINEF;
                    } else {
                        opp->opp = _OP30_pflusha;
                        opp->ea = 0;       // no ea
                    }
                    break;
                case 4:     // PFLUSH fc only
                    opp->opp = _OP30_pflushFc;
                    opp->ea = 0;
                    break;
                case 6:     // PFLUSH fc & ea
                    opp->opp = _OP30_pflushFcEa;
                    break;
                default:    //
                    opp->vector = V_LINEF;
                    break;
            }
            break;
        case 2:         // PMOVE from/to pmmu reg
            if ((opmode == 1) || (opmode > 3)) {
                opp->vector = V_LINEF;
            } else {
                opp->eaclass = EA_ALTERABLE | EA_CONTROL;
                if (oprw) {      // PMOVE reg to ea
                    opp->ea = 3;
                    opp->opp = _OP30_pmoveReg;
                    opp->newEa.imode = EA_PREG;
                    opp->newEa.reg = opmode;
                    opp->newEa.isize = __PmoveIsize[opmode];
                } else {                //PMOVE ea to reg
                    opp->ea = 2;
                    opp->opp = _OP30_pmoveEa;
                    opp->newEa.imode = EA_PREG;
                    opp->newEa.reg = opmode;
                    opp->newEa.isize = __PmoveIsize[opmode];
                }
            }
            break;
        case 3:         // PMOVE to/from MMUSR
            opp->newEa.imode = EA_PREG;
            opp->newEa.reg = 4;
            opp->newEa.isize = 2;       // always .W
            if (oprw) {      // PMOVE reg to ea
                opp->ea = 3;
                opp->eaclass = EA_ALTERABLE | EA_CONTROL;
                opp->opp = _OP30_pmoveReg;
                if (opmode != 0) {
                    opp->vector = V_LINEF;
                }
            } else {        // PMOVE ea to reg
                opp->ea = 2;
                opp->eaclass = EA_ALTERABLE | EA_CONTROL;
                opp->opp = _OP30_pmoveEa;
                if (opmode != 0) {
                    opp->vector = V_LINEF;
                }
            }
            break;
        case 4:         // PTEST
            opp->eaclass = EA_CONTROL | EA_ALTERABLE;
            opp->opp = _OP30_ptest;
            break;
        default:
            opp->vector = V_LINEF;  // line F
            break;
    }
}

// General PMMU instructions (F000-F03F) in fast format: dedicated path copied from the old
// Cpu30_DoOp, then execution with variable EAs (doEa30/writeEa30) with the flags
// derived from the extension word (opp->ea) and no longer read from OP. Return: cpu->bus /
// cpu->vector tested by doOp30; failed read of the extension word -> cpu->excPre.
void _QOP_pmmu0(CPU30 *c30, const OP *ope) {
    (void)ope;
    fetch30(c30, (BYTE *) &cpu->lastPop);                      // read pmmu opcode
    if (cpu->bus != BUS_OK) { cpu->excPre = true; return; }          // inc not done, no corrections
    cpu->opp = &__opsp_0[cpu->lastPop];                     // get pmmu complement (read-only)
    if (!((cpu->opp->vector == 8) && cpu->SR.S) && (cpu->opp->vector != 0)) {   // privileged outside supervisor, or F line
        cpu->vector = cpu->opp->vector;
        cpu->PC -= 4;                                           // back to start of op
        return;
    }
    if ((cpu->ope->eas.qual & cpu->opp->eaclass) != cpu->opp->eaclass) {    // restricted ea
        cpu->vector = 11;      // Line F
        cpu->PC -= 4;
        return;
    }
    // PMMU instruction: the EAs depend on the extension word, so work on a copy
    OP *px = &cpu->opx;
    *px = *cpu->ope;
    cpu->ope = px;
    switch (cpu->opp->ea) {
        case 0:     // no ea
            px->eas.imode = EA_NONE;
            px->ead.imode = EA_NONE;
            break;
        case 1:     // only eas
            px->eas.isize = 4;
            px->reas = false;
            break;
        case 2:     // eas, newEa
            px->reas = true;
            px->eas.isize = cpu->opp->newEa.isize;
            px->ead = cpu->opp->newEa;
            px->reas = true;
            px->read = false;
            cpu->wead = true;
            break;
        case 3:     // newEa, eas
            px->ead = px->eas;
            px->ead.isize = cpu->opp->newEa.isize;
            px->eas = cpu->opp->newEa;
            px->reas = true;
            px->read = false;
            cpu->wead = true;
            break;
    }
    px->op = cpu->opp->opp;
    cpu->dcycles += (SDWORD) cpu->opp->cycles;                 // all ok, add some cycles ;)

    // execution: case 0, 1 (and others): a single EA (sd), not read; case 2, 3: two EAs,
    // source read, destination not read and written (same values as the old copy of OP)
    const OP *px2 = cpu->ope;
    const BYTE pea = cpu->opp->ea;
    if ((pea != 2) && (pea != 3)) {                             // a single EA
        if (px2->eas.imode != EA_NONE) {
            doEa30(c30, &px2->eas, &cpu->s, !(cpu->wead), false);
            if (cpu->bus != BUS_OK) return;
        }
        px2->op(c30, px2);
        if (cpu->bus != BUS_OK) return;
        if (cpu->vector != 0) return;
        if (cpu->wead) {
            writeEa30(c30, &px2->eas, &cpu->s);                      // with inc
            if (cpu->bus != BUS_OK) return;
        }
    } else {                                                    // deux EA
        if (px2->eas.imode != EA_NONE) {
            doEa30(c30, &px2->eas, &cpu->s, true, true);             // with inc
            if (cpu->bus != BUS_OK) return;
        }
        if (px2->ead.imode != EA_NONE) {
            doEa30(c30, &px2->ead, &cpu->d, !(cpu->wead), false);    // inc if no write back
            if (cpu->bus != BUS_OK) return;
        }
        px2->op(c30, px2);
        if (cpu->bus != BUS_OK) return;
        if (cpu->vector != 0) return;
        if (cpu->wead) {
            writeEa30(c30, &px2->ead, &cpu->d);                      // do inc
            if (cpu->vector != 0) return;
            if (cpu->bus != BUS_OK) return;
        }
    }
}
