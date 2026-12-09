//
//  cpu30_decode.c
//  Mvme147
//
//  Decoding of the 65536 68030 opcodes: OPD descriptor, choice of the
//  fast function (qg_bind), reduction to an OP table entry (op_pack), Cpu30_InitOps.
//  (extracted from mc68k.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 12/01/2017. & Claude
//

#include <stdio.h>
#include <string.h>

#include "system.h"
#include "cpu30_ops.h"

#define cpu (&System.Cpu)

OP __ops[65536];                 // ope for 680x0 (one cache line per opcode)

OPF0 __opsf_0[65536];    // opf for class 0  for FPU

OPP0 __opsp_0[65536];    // opp for class 0  for PPMU & 30 & 40 MMU

static BYTE _ea_qual(EA_MODE m) {
    switch (m) {
        case EA_D:
            return EA_DATA | EA_ALTERABLE;
        case EA_A:
            return EA_ALTERABLE;
        case EA_IA:
            return EA_DATA | EA_MEMORY | EA_CONTROL | EA_ALTERABLE;
        case EA_IAI:
        case EA_IAD:
            return EA_DATA | EA_MEMORY | EA_ALTERABLE;
        case EA_IDA:
        case EA_IDAX:
            return EA_DATA | EA_MEMORY | EA_CONTROL | EA_ALTERABLE;
        case EA_IDP:
        case EA_IDPX:
            return EA_DATA | EA_MEMORY | EA_CONTROL;
        case EA_IXW:
        case EA_IXL:
            return EA_DATA | EA_MEMORY | EA_CONTROL;
        case EA_IMM:
            return EA_DATA | EA_MEMORY;
        case EA_IM:             // ([bd,An,Xn,od) ([bd,An,Xn],od) ??
        case EA_IP:             // ([bd,PC,Xn,od) ([bd,PC,Xn],od) ??
            return EA_DATA | EA_MEMORY | EA_CONTROL | EA_ALTERABLE;
        default:
            return 0;
    }
    return 0;
}


typedef struct EAD {
    EA_MODE imode;
    BYTE qual;
    BYTE reg;
    BYTE isize;
    MEM imm;                    // initial value of data: opcode constant, 0 otherwise
} EAD;

typedef struct OPD {
    Top68k op;
    Top68k gop;
    EAD eas;
    EAD ead;
    SWORD cycles;
    WORD opcode;
    BYTE vector;
    bool quick;                 // fast function already chosen
    bool sd;                    // monadic op (read eas, do the op then write at source also)
    bool reas;
    bool read;
    bool wead;
} OPD;

static void decodeOp(WORD op, OPD *ope) {
    BYTE op4_3 = (op & 0x0018) >> 3;
    bool op5 = (op & 0x0020) ? 1 : 0;
    bool op6 = (op & 0x0040) ? 1 : 0;
    bool op7 = (op & 0x0080) ? 1 : 0;
    bool op8 = (op & 0x0100) ? 1 : 0;
    bool op11 = (op & 0x0800) ? 1 : 0;
    BYTE op11_8 = (op & 0x0F00) >> 8;
    BYTE op11_9 = (op & 007000) >> 9;
    BYTE op8_6 = (op & 0000700) >> 6;
    bool op14 = (op & 0x4000) ? 1 : 0;
    
    BYTE ea_reg = (op & 0x7);
    BYTE ea_mode = (op >> 3) & 0x7;
    BYTE ea_regR = ea_reg + ((ea_mode != 0) ? 8 : 0);
    BYTE ea_size = (op >> 6) & 0x3;
    bool ea_size11 = (ea_size == 0x3) ? 1 : 0;
    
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
    
    bool ea_valid = (ea_imode != EA_NONE);
    bool ea_data = ea_valid && !(ea_a);
    bool ea_memory = ea_valid && !(ea_d || ea_a);
    bool ea_control = ea_valid && !(ea_d || ea_a || ea_iai || ea_iad || ea_imm);
    bool ea_alterable = ea_valid && !(ea_idp || ea_idpx || ea_imm);
    
    BYTE ea2_reg = (op >> 9) & 0x07;
    BYTE ea2_mode = (op >> 6) & 0x07;
    BYTE ea2_regR = ea2_reg + ((ea2_mode != 0) ? 8 : 0);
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
    
    bool ea2_valid = (ea2_imode != EA_NONE);
    bool ea2_data = ea2_valid && !(ea2_a);
    //    bool ea2_memory = ea2_valid && !(ea2_d || ea2_a);
    //    bool ea2_control = ea2_valid && !(ea2_d || ea2_a || ea2_iai || ea2_iad || ea2_imm);
    bool ea2_alterable = ea2_valid && !(ea2_idp || ea2_idpx || ea2_imm);
    
    bool ill_op = false;
    
    EAD ea1, ea2;
    EAD ea1R, ea2R;
    
    ea1.isize = (ea_size == 0) ? 1 : (ea_size == 1) ? 2 : 4;
    ea1.imode = ea_imode;
    ea1.reg = ea_reg;
    ea1.imm.l = 0x00000000;
    
    ea1R.isize = (ea_size == 0) ? 1 : (ea_size == 1) ? 2 : 4;
    ea1R.imode = ea_imode;
    ea1R.reg = ea_regR;
    ea1R.imm.l = 0x00000000;
    
    ea2.isize = ea1.isize;
    ea2.imode = ea2_imode;
    ea2.reg = ea2_reg;
    ea2.imm.l = 0x00000000;
    
    ea2R.isize = ea1.isize;
    ea2R.imode = ea2_imode;
    ea2R.reg = ea2_regR;
    ea2R.imm.l = 0x00000000;
    
    ope->eas.imode = EA_NONE;    // no eas
    ope->eas.isize = 0;            // no isize
    ope->ead.imode = EA_NONE;    // no ead
    ope->ead.isize = 0;            // no isize
    ope->vector = 0;            // no exception
    ope->eas.imm.l = 0x00000000;
    ope->ead.imm.l = 0x00000000;
    ope->cycles = 0;            // cycles added to eas ead
    ope->op = _OP_nil;
    
    ope->quick = false;          // old code
    ope->opcode = op;
    
    bool _sd = false;           // diadic at first, single op set if needed
    bool _reas = true;            // read eas before op
    bool _read = true;            // read ead before op
    bool _wead = true;            // write ead after op also used by eas when sd op
    
    switch ((op & 0xF000) >> 12) {
        case 0x0:    // IMM and other
            if (op8) {                                        // other ?
                if (ea_a) {                                        // MOVEP ?
                    if (op7) {                                        // MOVEP Dx, (d,Ay)
                        ope->eas.imode = EA_D; ope->eas.reg = ea2.reg;
                        ope->ead.imode = EA_IDA; ope->ead.reg = ea1.reg | 8;
                        ope->eas.isize = (op6) ? 4 : 2;
                        _read = false;                                  // no read ead before op
                        _wead = false;                                  // no write after op either (done in the op)
                        ope->op = _OP_movep_1;
                    } else {                                        // MOVEP (d,Ay),Dx
                        ope->eas.imode = EA_IDA; ope->eas.reg = ea1.reg | 8;
                        ope->eas.isize = (op6) ? 4 : 2;
                        ope->ead.imode = EA_D; ope->ead.reg = ea2.reg;
                        ope->ead.isize = (op6) ? 4 : 2;                    // need it from write_ea
                        _reas = false;                                  // no read, will be done by the op_movep2
                        _read = false;                                  // no read ead before op
                        ope->op = _OP_movep_2;
                    }
                } else if (ea_size == 0) {                    // BTST Dn,Ea ?
                    if (ea_data) {                                // BTST Dn,Ea
                        ope->eas = ea2; ope->eas.imode = EA_D;
                        ope->eas.isize = 1;
                        ope->ead = ea1R;
                        ope->ead.isize = (ope->ead.imode == EA_D) ? 4 : 1;
                        ope->cycles += (ope->ead.imode == EA_D) ? 2 : 0;        // for Dn,Dm
                        ope->op = _OP_btst;
                        _wead = false;            // no write ead after for btst
                    } else ill_op = true;
                } else if (ea_data && ea_alterable) {            // BCHG BCLR BSET Dn,Ea
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->eas.isize = 1;
                    ope->ead = ea1R;
                    ope->ead.isize = (ope->ead.imode == EA_D) ? 4 : 1;
                    ope->op = (ea_size == 1) ? _OP_bchg : (ea_size == 2) ? _OP_bclr : _OP_bset;
                } else ill_op = true;
            } else {                                            // imm or other
                ope->eas.imode = EA_IMM;                        // imm
                ope->eas.isize = ea1.isize;
                ope->ead = ea1R;
                if (op8_6 == 0x03) {                        // bits 7-6 = 11: no ORI/ANDI/SUBI/ADDI/EORI/CMPI
                    if (ea_imm && (op11_9 >= 6)) {                  // 68020 CAS2.W CAS2.L (no CAS2.B)
                        ope->eas.imode = EA_IMM;        // to read 2 ext word
                        ope->eas.isize = 4;
                        ope->ead.imode = EA_NONE;       // do it ourself
                        ope->ead.isize = (op11_9 == 7) ? 4 : 2;
                        _sd = true;                     // single op, do all stuff ourself
                        _wead = false;
                        ope->op = _OP_cas2;
                        break;                                                      // found leave switch
                    } else if (ea_memory && ea_alterable && (op11_9 >= 5)) {      // 68020 CAS
                        ope->eas.imode = EA_IMM;
                        ope->eas.isize = 2;             // to read ext word
                        ope->ead = ea1R;
                        ope->ead.isize = (op11_9 == 7) ? 4 : (op11_9 == 6) ? 2 : 1;
                        _wead = true;                  // changed at runtime, set for (An)+ mode
                        ope->op = _OP_cas;
                        break;                                                      // found leave switch
                    } else if (ea_control && (op11_9 < 3)) {    // 68020 CHK2 & CMP2 (see ext word to differentiate)
                        ope->eas.imode = EA_IMM;
                        ope->eas.isize = 2;                     // extension word
                        ope->ead = ea1R;                        // lower bound read before the operation
                        ope->ead.isize = (op11_9 == 2) ? 4 : (op11_9 == 1) ? 2 : 1;
                        _wead = false;
                        ope->op = _OP_cmp2;
                        break;                                                      // found leave switch
                    } else if (op11_9 != 4) {                   // CALLM/RTM (68020 only), size 11: illegal
                        ill_op = true;                          // (4: BSET #,Ea, decoded further down)
                        break;
                    }
                }
                switch (op11_9) {
                    case 0x0:                                     // ORI
                    case 0x1:                                    // ANDI
                    case 0x5:                                    // EORI
                        ope->op = (op11_9 == 0) ? _OP_or : (op11_9 == 1) ? _OP_and : _OP_eor;
                        if (ea_imm) {
                            if (ea_size == 0) {                    // #,CCR
                                ope->eas.isize = 2;                 // corrected, to be clean
                                ope->ead.imode = EA_CCR;
                                ope->op = (op11_9 == 0) ? _OP_oricr : (op11_9 == 1) ? _OP_andicr : _OP_eoricr;
                                ope->cycles += 12;
                            } else if (ea_size == 1) {            // #,SR
                                ope->eas.isize = 2;                 // corrected, to be clean
                                ope->ead.imode = EA_SR;
                                ope->op = (op11_9 == 0) ? _OP_orisr : (op11_9 == 1) ? _OP_andisr : _OP_eorisr;
                                ope->cycles += 12;
                                ope->vector = 8;                    // priviledged instruction
                            } else ill_op = true;
                        } else if (!ea_data || !ea_alterable) ill_op = true;
                        // no else ill_op, ops are ok now
                        break;
                    case 0x2:                                // SUBI
                    case 0x3:                                // ADDI
                    case 0x6:                                // CMPI
                        if (ea_size11) ill_op = true;
                        else {                                // for 68020++
                            if (op11_9 == 6) {    // CMPI
                                if (ea_data && !ea_imm) {           // PC-relative allowed (68020+)
                                    ope->op = _OP_cmp;
                                    _wead = false;
                                } else ill_op = true;
                            } else if (ea_data && ea_alterable) {
                                ope->op = (op11_9 == 2) ? _OP_sub : _OP_add;
                            } else ill_op = true;
                        }
                        break;
                    case 0x4:                                // BTST BCHG BCLR BSET #,Ea ?
                        if (ea_size == 0) {                        // BTST #,Ea ?
                            if (ea_data && !ea_imm) {                // BTST #,Ea
                                ope->op = _OP_btst;
                                ope->eas.isize = 2;
                                ope->ead.isize = (ope->ead.imode == EA_D) ? 4 : 1;
                                ope->cycles += (ope->ead.isize == 4) ? 2 : 0;       // for #,dn
                                _wead = false;    // no write ead after btst
                            } else ill_op = true;
                        } else if (ea_data && ea_alterable) {// BCHG BCLR BSET #,Ea ?
                            ope->op = (ea_size == 1) ? _OP_bchg : (ea_size == 2) ? _OP_bclr : _OP_bset;
                            ope->eas.isize = 2;
                            ope->ead.isize = (ope->ead.imode == EA_D) ? 4 : 1;
                        } else ill_op = true;
                        break;
                    default:
                        if (ea_memory && ea_alterable) {               // MOVES
                            ope->op = _OP_moves30;
                            ope->eas.imode = EA_IMM;
                            ope->eas.isize = 2;                                 // to read extension word
                            ope->ead = ea1R;
                            _read = false;
                            _wead = false;
                            ope->vector = 8;
                        } else ill_op = true;
                        break;
                }
            }
            break;
        case 0x1:    // MOVE.B
            if (ea_valid && ea2_data && ea2_alterable && !ea_a) {
                ope->eas = ea1R; ope->ead = ea2R;
                ope->eas.isize = 1;
                ope->ead.isize = 1;
                _read = false;                                // no read ead before op
                ope->op = _OP_moveb;
            } else ill_op = true;
            break;
        case 0x2:    // MOVE.L MOVEA.L
            if (ea_valid && ((ea2_data && ea2_alterable) || ea2_a)) {
                ope->eas = ea1R; ope->ead = ea2R;
                ope->eas.isize = 4;
                ope->ead.isize = 4;
                _read = false;                                // no read ead before op
                ope->op = (ea2_a) ? _OP_moveal: _OP_movel;
            } else ill_op = true;
            break;
        case 0x3:    // MOVE.W MOVEA.W
            if (ea_valid && ((ea2_data && ea2_alterable) || ea2_a)) {
                ope->eas = ea1R; ope->ead = ea2R;
                ope->eas.isize = 2;
                ope->ead.isize = (ea2_a) ? 4 : 2;
                _read = false;                                // no read ead before op
                ope->op = (ea2_a) ? _OP_moveaw : _OP_movew;
            } else ill_op = true;
            break;
        case 0x4:    // MISC
            if (op8) {                                        // CHK LEA ?
                if (op6) {                                        // LEA ?
                    if (op7) {                                        // LEA ?
                        if (ea_control) {                                // LEA Ea,An
                            ope->eas = ea1R; ope->ead = ea2;
                            ope->eas.isize = 4;                                // usefull ?
                            ope->ead.imode = EA_A;
                            ope->ead.isize = 4;
                            ope->ead.reg += 8;                              // to be sure
                            _reas = false;                                // only calc eas
                            _read = false;                                // no read ead before op
                            ope->op = _OP_lea;
                        } else {
                            if (ea_d && (op11_9 == 4)) {            // 68020 EXTB
                                ope->eas = ea1;
                                ope->eas.isize = 4;                     // for write back
                                ope->op = _OP_extb;
                                _sd = true;
//                                ope->model = 2;             // 68020
                            } else ill_op = true;
                        }
                    } else ill_op = true;
                } else if (op7) {
                    if (ea_data) {                                    // CHK.W Ea,Dn
                        ope->eas = ea1R; ope->eas.isize = 2;
                        ope->ead = ea2; ope->ead.isize = 2;
                        ope->ead.imode = EA_D;
                        _wead = false;                                // no write after op
                        ope->op = _OP_chkw;
                    } else ill_op = true;
                } else {
                    if (ea_data) {                                  // CHK.L Ea, Dn
                        ope->eas = ea1R; ope->eas.isize = 4;
                        ope->ead = ea2; ope->ead.isize = 4;
                        ope->ead.imode = EA_D;
                        _wead = false;                                // no write after op
                        ope->op = _OP_chkl;
//                        ope->model = 2;             // 68020
                    } else ill_op = true;
                }
            } else {                                            // MISC ?
                switch (op11_9) {
                    case 0x0:                                    // NEGX MOVE SR ?
                        if (ea_data && ea_alterable) {
                            if (ea_size11) {                        // MOVE SR,Ea
                                ope->eas.imode = EA_SR;
                                ope->eas.isize = 2;
                                ope->ead = ea1R;
                                ope->ead.isize = 2;
                                _read = false;                      // no read ead before op
                                ope->op = _OP_movesr;
                                ope->cycles += (ope->ead.imode == EA_D) ? 2 : 4;
                                ope->vector = 8;                        // priviledged
                            } else {                                // NEGX Ea
                                ope->eas = ea1R;
                                _sd = true;
                                ope->op = _OP_negx;
                            }
                        } else ill_op = true;
                        break;
                    case 0x1:                                    // CLR MOVE CCR ?
                        if (ea_data && ea_alterable) {
                            if (ea_size11) {                        // MOVE CCR,Ea // for 68010 and up
                                ope->eas.imode = EA_CCR;
                                ope->eas.isize = 1;
                                ope->ead = ea1R;
                                ope->ead.isize = 2;
                                _read = false;                        // no read ead before op
                                ope->op = _OP_moveccr;
                            } else {                                // CLR Ea
                                ope->eas = ea1R;
                                _reas = false;                    // should read only for 68000
                                _sd = true;
                                ope->op = _OP_clr;
                            }
                        } else ill_op = true;
                        break;
                    case 0x2:                                    // NEG MOVE CCR ?
                        if (ea_size11) {                            // MOVE Ea,CCR ?
                            if (ea_data) {                                // MOVE Ea,CCR
                                ope->eas = ea1R;
                                ope->eas.isize = 2;                            // word size !
                                ope->ead.imode = EA_CCR;
                                _read = false;                              // no read ead before op
                                ope->op = _OP_moveccr;
                                ope->cycles += 8;
                            } else ill_op = true;
                        } else if (ea_data && ea_alterable) {        // NEG
                            ope->eas = ea1R;
                            _sd = true;
                            ope->op = _OP_neg;
                        } else ill_op = true;
                        break;
                    case 0x3:                                    // NOT MOVE SR ?
                        if (ea_size11) {                            // MOVE Ea,SR ?
                            if (ea_data) {                                // MOVE Ea,SR
                                ope->eas = ea1R;
                                ope->eas.isize = 2;
                                ope->ead.imode = EA_SR;
                                _read = false;                              // no read ead before op
                                ope->op = _OP_movesr;
                                ope->vector = 8;                            // priviledged
                                ope->cycles += 8;
                            } else ill_op = true;
                        } else if (ea_data && ea_alterable) {        // NOT
                            ope->eas = ea1R;
                            _sd = true;
                            ope->op = _OP_not;
                        } else ill_op = true;
                        break;
                    case 0x4:                                    // NBCD SWAP BKP PEA EXT MOVEM LINK.L ?
                        switch (ea_size) {
                            case 0:
                                if (ea_data && ea_alterable) {        // NBCD Ea
                                    ope->eas = ea1R;
                                    ope->eas.isize = 1;
                                    _sd = true;
                                    ope->op = _OP_nbcd;
                                } else {
                                    if (ea_imode == EA_A) {         // LINK.L
                                        ope->eas = ea1;
                                        ope->eas.imode = EA_A;
                                        ope->eas.reg |= 8;                                      // to be sure
                                        ope->eas.isize = 4;
                                        ope->ead.imode = EA_IMM;
                                        ope->ead.isize = 4;
                                        _wead = false;
                                        ope->op = _OP_link;
                                    } else ill_op = true;
                                }
                                break;
                            case 1:
                                if (ea_d) {                            // SWAP Dn
                                    ope->eas = ea1;
                                    ope->eas.isize = 4;
                                    _sd = true;
                                    ope->op = _OP_swap;
                                } else if (ea_a) {                    // BKPT (68010)
                                    ill_op = true;
                                } else if (ea_control) {            // PEA Ea
                                    ope->eas = ea1R;
                                    ope->eas.isize = 4;
                                    _reas = false;
                                    ope->ead.imode = EA_IAD;
                                    ope->ead.reg = 15;
                                    ope->ead.isize = 4;
                                    _read = false;
                                    _wead = true;
                                    _sd = false;
                                    ope->op = _OP_pea;
                                } else ill_op = true;
                                break;
                            default:
                                if (ea_d) {                            // EXT Dn
                                    ope->eas = ea1;
                                    ope->eas.isize = (ea_size == 2) ? 2 : 4;            // for write back
                                    _sd = true;
                                    ope->op = _OP_ext;
                                } else if ((ea_control && ea_alterable) || ea_iad) {    // MOVEM L,Ea
                                    ope->eas.imode = EA_IMM;                                // to get L
                                    ope->eas.isize = 2;
                                    ope->ead = ea1R;
                                    ope->ead.isize = (op6) ? 4 : 2;
                                    _read = false;                                          // no read ead before op
                                    _wead = false;                                          // no write after either
                                    ope->op = _OP_movemlea;
                                } else ill_op = true;
                                break;
                        }
                        break;
                    case 0x5:                                    // TST TAS ILLEGAL ?
                        if (ea_size11) {
                            if (ea_data && ea_alterable) {            // TAS Ea
                                ope->eas = ea1R;
                                ope->eas.isize = 1;
                                _sd = true;
                                ope->op = _OP_tas;
                            } else ill_op = true;                    // ILLEGAL and more
                        } else {                                // for 68020++
                            if (ea_size == 0) {                   // TST Ea.B
                                if (ea_data) {
                                    ope->eas = ea1R;
                                    _sd = true;
                                    _wead = false;
                                    ope->op = _OP_tst;
                                } else ill_op = true;
                            } else if (ea_valid) {                // TST Ea.WL
                                ope->eas = ea1R;
                                _sd = true;
                                _wead = false;
                                ope->op = _OP_tst;
                            } else ill_op = true;
                        }
                        break;
                    case 0x6:                                    // MOVEM or DIVxL 68020?
                        if (op7) {                                    // MOVEM Ea,L
                            if (ea_control || ea_iai) {
                                ope->eas.imode = EA_IMM;                // to get L
                                ope->eas.isize = 2;
                                ope->ead = ea1R;
                                ope->ead.isize = (op6) ? 4 : 2;
                                _read = false;                        // compute only ead
                                _wead = false;                        // write back if needed done in op
                                ope->op = _OP_movemeal;
                                ope->cycles += 4;
                            } else ill_op = true;
                        } else {              // DIV.L MUL.L ?
                            if (op6) {
                                if (ea_data) {                     // DIVx.L
                                    ope->eas.imode = EA_IMM;
                                    ope->eas.isize = 2;
                                    ope->ead = ea1R;
                                    ope->ead.isize = 4;
                                    _wead = false;
                                    ope->op = _OP_divsul;
                                } else ill_op = true;
                            } else if (ea_data) {                  // MULx.L
                                ope->eas.imode = EA_IMM;
                                ope->eas.isize = 2;
                                ope->ead = ea1R;
                                ope->ead.isize = 4;
                                _wead = false;
                                ope->op = _OP_mulsul;
                            } else ill_op = true;
                        }
                        break;
                    default:                                    // TRAP LINK UNLK MOVE USP RESET NOP STOP RTE RTD RTS TRAPV RTR JSR JMP MOVEC ?
                        if (op7) {                                    // JSR JMP ?
                            if (op6) {                                    // JMP ?
                                if (ea_control) {                            // JMP Ea
                                    ope->eas = ea1R;
                                    ope->eas.isize = 4;
                                    _reas = false;
                                    _wead = false;
                                    _sd = true;
                                    ope->op = _OP_jmp;
                                } else ill_op = true;
                            } else if (ea_control) {                        // JSR Ea
                                ope->eas = ea1R;
                                ope->eas.isize = 4;
                                _reas = false;
                                _wead = false;
                                _sd = true;
                                ope->op = _OP_jsr;
                            } else ill_op = true;
                        } else if (op6) {
                            if (ea_a || ea_d) {                                        // TRAP
                                ope->eas.imode = EA_NONE;
                                ope->eas.isize = 1;
                                ope->eas.imm.b[0] = (op & 0x000F);
                                _reas = false;
                                _sd = true;
                                _wead = false;
                                ope->op = _OP_trap;
                                ope->cycles += 10;
                            } else if (ea_ia) {                                        // LINK word
                                ope->eas = ea1;
                                ope->eas.imode = EA_A;
                                ope->eas.reg |= 8;                                      // to be sure
                                ope->eas.isize = 4;
                                ope->ead.imode = EA_IMM;
                                ope->ead.isize = 2;
                                _wead = false;
                                ope->op = _OP_link;
                            } else if (ea_iai) {                                        // UNLK
                                ope->eas = ea1; ope->eas.imode = EA_A;
                                ope->eas.reg |= 8;                                      // to be sure
                                ope->eas.isize = 4;
                                _wead = true;                                           // to put poped in
                                _sd = true;
                                ope->op = _OP_unlk;
                            } else if (ea_iad) {                                        // MOVE An,USP
                                ope->eas = ea1; ope->eas.imode = EA_A;
                                ope->eas.reg |= 8;                                      // to be sure
                                ope->eas.isize = 4;
                                ope->ead.imode = EA_USP;
                                ope->ead.isize = 4;
                                _read = false;                                          // no read ead before op
                                ope->op = _OP_moveal;
                                ope->vector = 8;                                        // priviledged
                            } else if (ea_ida) {                                        // MOVE USP,An
                                ope->ead = ea1; ope->ead.imode = EA_A;
                                ope->ead.reg |= 8;                                      // to be sure
                                ope->ead.isize = 4;
                                _read = false;                                          // no read ead before op
                                ope->eas.isize = 4;
                                ope->eas.imode = EA_USP;
                                ope->op = _OP_moveal;
                                ope->vector = 8;                                        // priviledged
                            } else if (ea_idax) {                                        // MISC ?
                                switch (ea_reg) {
                                    case 0:                                                // RESET
                                        ope->op = _OP_reset;
                                        ope->ead.imode = EA_NONE;
                                        ope->eas.imode = EA_NONE;
                                        _sd = true;
                                        _wead = false;
                                        ope->vector = 8;                                    // priviledged
                                        break;
                                    case 1:                                                // NOP
                                        ope->op = _OP_nop;
                                        ope->ead.imode = EA_NONE;
                                        ope->eas.imode = EA_NONE;
                                        _wead = false;
                                        _sd = true;
                                        break;
                                    case 2:                                                // STOP
                                        ope->eas.imode = EA_IMM;
                                        ope->eas.isize = 2;
                                        ope->op = _OP_stop30;
                                        ope->vector = 8;                                    // priviledged
                                        ope->ead.imode = EA_NONE;
                                        _sd = true;
                                        _wead = false;
                                        break;
                                    case 3:                                                // RTE
                                        ope->op = _OP_rte30;
                                        ope->ead.imode = EA_NONE;
                                        ope->eas.imode = EA_NONE;
                                        _sd = true;
                                        _wead = false;
                                        ope->vector = 8;                                    // priviledged
                                        ope->cycles += 4;
                                        break;
                                    case 5:                                                // RTS
                                        ope->op = _OP_rts;
                                        ope->ead.imode = EA_NONE;
                                        ope->eas.imode = EA_NONE;
                                        _sd = true;
                                        _wead = false;
                                        ope->cycles += 4;
                                        break;
                                    case 6:                                                // TRAPV
                                        ope->op = _OP_trapv;
                                        ope->ead.imode = EA_NONE;
                                        ope->eas.imode = EA_NONE;
                                        _sd = true;
                                        _wead = false;
                                        break;
                                    case 7:                                                // RTR
                                        ope->op = _OP_rtr;
                                        ope->ead.imode = EA_NONE;
                                        ope->eas.imode = EA_NONE;
                                        _sd = true;
                                        _wead = false;
                                        ope->cycles += 4;
                                        break;
                                    default:
                                        ope->op = _OP_rtd;
                                        ope->eas.imode = EA_IMM;
                                        ope->eas.isize = 2;
                                        _sd = true;
                                        _wead = false;
                                        break;
                                }
                            } else if (ea_idp || ea_idpx) {                                // MOVEC
                                if (ea_idpx) {                                              // MOVEC Rn, Rc
                                    ope->op = _OP_movecnc;
                                    ope->eas.imode = EA_IMM;                                // to read ext word
                                    ope->eas.isize = 2;
                                } else {                                                    // MOVEC Rc, Rn
                                    ope->op = _OP_moveccn;
                                    ope->eas.imode = EA_IMM;                                // to read ext word
                                    ope->eas.isize = 2;
                                }
                                _wead = false;
                                _sd = true;
                                ope->vector = 8;                                            // priviledged
                            } else ill_op = true;
                        } else ill_op = true;
                        break;
                }
            }
            break;
        case 0x5:    // ADDQ SUBQ DBcc Scc
            if (ea_size11) {                                // DBcc Scc ?
                if (ea_a) {                                        // DBcc Dn,d16
                    ope->eas = ea1; ope->eas.imode = EA_D;          // only data reg :) so not ea1R ;)
                    ope->eas.isize = 2;
                    ope->ead.imode = EA_DBCC;
                    _read = false;
                    _wead = false;
                    switch (op11_8) {
                        case 0: ope->op = _OP_dbcc0; break;
                        case 1: ope->op = _OP_dbcc1; break;
                        case 2: ope->op = _OP_dbcc2; break;
                        case 3: ope->op = _OP_dbcc3; break;
                        case 4: ope->op = _OP_dbcc4; break;
                        case 5: ope->op = _OP_dbcc5; break;
                        case 6: ope->op = _OP_dbcc6; break;
                        case 7: ope->op = _OP_dbcc7; break;
                        case 8: ope->op = _OP_dbcc8; break;
                        case 9: ope->op = _OP_dbcc9; break;
                        case 10: ope->op = _OP_dbccA; break;
                        case 11: ope->op = _OP_dbccB; break;
                        case 12: ope->op = _OP_dbccC; break;
                        case 13: ope->op = _OP_dbccD; break;
                        case 14: ope->op = _OP_dbccE; break;
                        default: ope->op = _OP_dbccF; break;
                    }
                } else if (ea_data && ea_alterable) {            // Scc Ea
                    ope->eas = ea1R;
                    ope->eas.isize = 1;
                    _reas = false;
                    _sd = true;
                    switch (op11_8) {
                        case 0: ope->op = _OP_scc0; break;
                        case 1: ope->op = _OP_scc1; break;
                        case 2: ope->op = _OP_scc2; break;
                        case 3: ope->op = _OP_scc3; break;
                        case 4: ope->op = _OP_scc4; break;
                        case 5: ope->op = _OP_scc5; break;
                        case 6: ope->op = _OP_scc6; break;
                        case 7: ope->op = _OP_scc7; break;
                        case 8: ope->op = _OP_scc8; break;
                        case 9: ope->op = _OP_scc9; break;
                        case 10: ope->op = _OP_sccA; break;
                        case 11: ope->op = _OP_sccB; break;
                        case 12: ope->op = _OP_sccC; break;
                        case 13: ope->op = _OP_sccD; break;
                        case 14: ope->op = _OP_sccE; break;
                        default: ope->op = _OP_sccF; break;
                    }
                } else {
                    if (ea_mode == 7) {                               // 68020 TRAPcc
                        switch (op11_8) {
                            case 0: ope->op = _OP_trapcc0; break;
                            case 1: ope->op = _OP_trapcc1; break;
                            case 2: ope->op = _OP_trapcc2; break;
                            case 3: ope->op = _OP_trapcc3; break;
                            case 4: ope->op = _OP_trapcc4; break;
                            case 5: ope->op = _OP_trapcc5; break;
                            case 6: ope->op = _OP_trapcc6; break;
                            case 7: ope->op = _OP_trapcc7; break;
                            case 8: ope->op = _OP_trapcc8; break;
                            case 9: ope->op = _OP_trapcc9; break;
                            case 10: ope->op = _OP_trapccA; break;
                            case 11: ope->op = _OP_trapccB; break;
                            case 12: ope->op = _OP_trapccC; break;
                            case 13: ope->op = _OP_trapccD; break;
                            case 14: ope->op = _OP_trapccE; break;
                            default: ope->op = _OP_trapccF; break;
                        }
                        switch (ea_reg) {
                            case 2:     // word size imm
                                ope->eas.imode = EA_IMM;
                                ope->eas.isize = 2;
                                _sd = true;
                                _wead = false;
                                break;
                            case 3:     // long word size imm
                                ope->eas.imode = EA_IMM;
                                ope->eas.isize = 4;
                                _sd = true;
                                _wead = false;
                                break;
                            case 4:     // no imm
                                ope->eas.imode = EA_NONE;
                                _sd = true;
                                _wead = false;
                                break;
                            default:
                                ill_op = true;
                        }
                    } else ill_op = true;
                }
            } else {                                            // ADDQ SUBQ ?
                if (ea_alterable) {                                // ADDQ SUBQ
                    ope->eas.imode = EA_NONE; // was EA_CST;
                    ope->eas.imm.b[0] = (op11_9 == 0) ? 8 : op11_9;    // _eas.data.l is 0 at start so no extension problems
                    _reas = false;
                    ope->ead = ea1R;
                    if (ope->ead.imode == EA_A) {                // no size, always long even with word ;)
                        if (ea_size == 0) ill_op = true;            // but illegal for byte
                        else {
                            ope->ead.isize = 4;
                            ope->eas.isize = 4;
                            ope->op = (op8) ? _OP_suba : _OP_adda;    // no condition codes modified
                        }
                    } else {
                        ope->eas.isize = ope->ead.isize;
                        ope->op = (op8) ? _OP_sub : _OP_add;
                    }
                } else ill_op = true;
            }
            break;
        case 0x6:    // BRA BSR Bcc
            ope->quick = true;                         // same decoding as the generic path
            switch (op11_8) {
                case 0:                                            // BRA d16
                    ope->eas.imm.sl = (SBYTE)(op & 0x00FF);
                    ope->eas.imode = EA_BCC;
                    _reas = false;
                    _sd = true;
                    _wead = false;
                    ope->op = _QOP_bra;
                    ope->cycles += 6;
                    break;
                case 1:                                            // BSR d16
                    ope->eas.imm.sl = (SBYTE)(op & 0x00FF);
                    ope->eas.imode = EA_BCC;
                    _reas = false;
                    _sd = true;
                    _wead = false;
                    ope->op = _QOP_bsr;
                    ope->cycles += 6;
                    break;
                default:                                        // Bcc d16
                    ope->eas.imm.sl = (SBYTE)(op & 0x00FF);
                    ope->eas.imode = EA_BCC;
                    _reas = false;
                    _sd = true;
                    _wead = false;
                    switch (op11_8) {
                        case 0: ope->op = _OP_bcc0; break;     // (BRA/BSR: handled above)
                        case 1: ope->op = _OP_bcc1; break;     // (BRA/BSR: handled above)
                        case 2: ope->op = _QOP_bcc2; break;
                        case 3: ope->op = _QOP_bcc3; break;
                        case 4: ope->op = _QOP_bcc4; break;
                        case 5: ope->op = _QOP_bcc5; break;
                        case 6: ope->op = _QOP_bcc6; break;
                        case 7: ope->op = _QOP_bcc7; break;
                        case 8: ope->op = _QOP_bcc8; break;
                        case 9: ope->op = _QOP_bcc9; break;
                        case 10: ope->op = _QOP_bccA; break;
                        case 11: ope->op = _QOP_bccB; break;
                        case 12: ope->op = _QOP_bccC; break;
                        case 13: ope->op = _QOP_bccD; break;
                        case 14: ope->op = _QOP_bccE; break;
                        case 15: ope->op = _QOP_bccF; break;
                    }
                    break;
            }
            break;
        case 0x7:    // MOVEQ
            if (op8) ill_op = true;
            else {                                                // MOVEQ #,Dn
                ope->quick = true;
                ope->op = _QOP_moveq;
            }
            break;
        case 0x8:    // PACK, UNPK, SBCD, OR, DIVx
            if (ea_size11) {                                // DIVx ?
                if (ea_data) {                                    // DIVx
                    ope->eas = ea1R;
                    ope->eas.isize = 2;
                    ope->ead = ea2; ope->ead.imode = EA_D;      // same always D regs
                    ope->ead.isize = 4;
                    ope->op = (op8) ? _OP_divs : _OP_divu;
                } else ill_op = true;
            } else if (op8) {                                    // SBCD OR ?
                if (ea_d) {                                        // SBCD ?
                    if (ea_size == 0) {                                // SBCD Dx,Dy
                        ope->eas = ea1; ope->eas.imode = EA_D;
                        ope->eas.isize = 1;
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->ead.isize = 1;
                        ope->op = _OP_sbcd;
                        ope->cycles += 2;
                    } else {                  // 68020 PACK UNPACK ?
                        if (ea_size == 1) {                             // PACK Dx,DY,#IM.W
                            ope->eas = ea1; ope->eas.imode = EA_D;
                            ope->eas.isize = 2;
                            ope->ead = ea2; ope->ead.imode = EA_D;
                            ope->ead.isize = 1;
                            _read = false;
                            ope->op = _OP_pack;
                        } else if (ea_size == 2) {                      // UNPK Dx,Dy,#IM.W
                            ope->eas = ea1; ope->eas.imode = EA_D;
                            ope->eas.isize = 1;
                            ope->ead = ea2; ope->ead.imode = EA_D;
                            ope->ead.isize = 2;
                            _read = false;
                            ope->op = _OP_unpk;
                        } else ill_op = true;
                    }
                } else if (ea_a) {                                // SBCD ?
                    if (ea_size == 0) {                                // SBCD -(Ax),-(Ay)
                        ope->eas = ea1R; ope->eas.imode = EA_IAD;
                        ope->eas.isize = 1;
                        ope->ead = ea2R; ope->ead.imode = EA_IAD;
                        ope->ead.isize = 1;
                        ope->op = _OP_sbcd;
                        ope->cycles += -2;
                    } else  {                  // 68020 PACK UNPACK ?
                        if (ea_size == 1) {                             // PACK -(Ax),-(Ay),#IM.W
                            ope->eas = ea1R; ope->eas.imode = EA_IAD;
                            ope->eas.isize = 2;
                            ope->ead = ea2R; ope->ead.imode = EA_IAD;
                            ope->ead.isize = 1;
                            ope->op = _OP_pack;
                            _read = false;
                        } else if (ea_size == 2) {                      // UNPK -(Ax),-(Ay),#IM.W
                            ope->eas = ea1R; ope->eas.imode = EA_IAD;
                            ope->eas.isize = 1;
                            ope->ead = ea2R; ope->ead.imode = EA_IAD;
                            ope->ead.isize = 2;
                            ope->op = _OP_unpk;
                            _read = false;
                        } else ill_op = true;
                    }
                } else if (ea_memory && ea_alterable) {            // OR Dn,Ea
                    ope->ead = ea1R;
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->op = _OP_or;
                } else ill_op = true;
            } else if (ea_data) {                            // OR Ea,Dn
                ope->eas = ea1R;
                ope->ead = ea2; ope->ead.imode = EA_D;
                ope->op = _OP_or;
            } else ill_op = true;
            break;
        case 0x9:    // SUB
        case 0xD:    // ADD
            if (ea_size11) {                                // ADDA ?
                if (ea_valid) {                                    // ADDA Ea,An
                    ope->eas = ea1R;
                    ope->eas.isize = (op8) ? 4 : 2;
                    ope->ead = ea2; ope->ead.imode = EA_A;
                    ope->ead.isize = 4; ope->ead.reg |= 8;      // to be sure
                    ope->op = (op14) ? _OP_adda : _OP_suba;
                    ope->cycles += 4;
                    if (ope->eas.isize == 4)
                        if (!((ope->eas.imode == EA_D) || (ope->eas.imode == EA_A) || (ope->eas.imode == EA_IMM)))
                            ope->cycles -= 2;
                } else ill_op = true;
            } else {                                        // ADD ADDX ?
                if (op8) {                                        // ADD ADDX ?
                    if (ea_a) {                                        // ADDX -(Ay),-(Ax)
                        ope->eas = ea1; ope->eas.imode = EA_IAD;
                        ope->ead = ea2; ope->ead.imode = EA_IAD;
                        ope->eas.reg |= 8; ope->ead.reg |= 8;           // to be sure
                        ope->op = (op14) ? _OP_addx : _OP_subx;
                        ope->cycles += -2;
                    } else if (ea_d) {                                // ADDX Dy,Dx
                        ope->eas = ea1; ope->eas.imode = EA_D;
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->op = (op14) ? _OP_addx : _OP_subx;
                    } else if (ea_memory && ea_alterable) {            // ADD Dn,Ea
                        ope->eas = ea2; ope->eas.imode = EA_D;
                        ope->ead = ea1R;
                        ope->op = (op14) ? _OP_add : _OP_sub;
                    } else ill_op = true;
                } else if (ea_valid) {                        // ADD Ea,Dn
                    if ((ea_a) && (ea_size == 0)) ill_op = true;    // ADD.B An,Dn forbidden
                    else {
                        ope->eas = ea1R;
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->op = (op14) ? _OP_add : _OP_sub;
                    }
                } else ill_op = true;
            }
            break;
        case 0xA:    // LINEA
            ope->vector = 0x0A;
            break;
        case 0xB:    // CMP EOR CMPA CMPM
            if (ea_size11) {                                // CMPA ?
                if (ea_valid) {                                    // CMPA Ea,An
                    ope->eas = ea1R;
                    ope->eas.isize = (op8) ? 4 : 2;
                    ope->ead = ea2; ope->ead.imode = EA_A;
                    ope->ead.reg |= 8;           // to be sure
                    ope->ead.isize = 4;
                    _wead = false;
                    ope->op = _OP_cmpa;
                } else ill_op = true;
            } else if (op8) {                                // EOR CMPM ?
                if (ea_a) {                                        // CMPM (Ay)+,(Ax)+
                    ope->eas = ea1; ope->eas.imode = EA_IAI;
                    ope->ead = ea2; ope->ead.imode = EA_IAI;
                    ope->eas.reg |= 8; ope->ead.reg |= 8;           // to be sure
                    _wead = false;                                // no write ead after op
                    ope->op = _OP_cmp;
                } else if (ea_data && ea_alterable) {            // EOR Dn,Ea
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->ead = ea1R;
                    ope->op = _OP_eor;
                } else ill_op = true;
            } else if (ea_valid) {                            // CMP Ea,Dn
                if ((ea_a) && (ea_size == 0)) ill_op = true;    // CMP.B An,Dn forbidden
                else {
                    ope->eas = ea1R;
                    ope->ead = ea2; ope->ead.imode = EA_D;
                    _wead = false;                                // no write ead after op
                    ope->op = _OP_cmp;
                }
            } else ill_op = true;
            break;
        case 0xC:    // AND MUL ABCD EXG
            if (ea_size11) {                                // MULx ?
                if (ea_data) {                                    // MUL Ea,Dn
                    ope->eas = ea1R;
                    ope->eas.isize = 2;
                    ope->ead = ea2; ope->ead.imode = EA_D;
                    ope->ead.isize = 4;
                    ope->op = (op8) ? _OP_muls : _OP_mulu;
                } else ill_op = true;
            } else if (op8) {                                // AND ABCD EXG ?
                if (ea_a) {                                        // ABCD EXG ?
                    if (ea_size == 0) {                                // ABCD -(Ay),-(Ax)
                        ope->eas = ea1; ope->eas.imode = EA_IAD;
                        ope->eas.isize = 1;
                        ope->ead = ea2; ope->ead.imode = EA_IAD;
                        ope->ead.isize = 1;
                        ope->eas.reg |= 8; ope->ead.reg |= 8;           // to be sure
                        ope->op = _OP_abcd;
                        ope->cycles += -2;
                    } else if (ea_size == 1) {                        // EXG Ax,Ay
                        ope->eas = ea1; ope->eas.imode = EA_A;
                        ope->eas.isize = 4;
                        ope->ead = ea2; ope->ead.imode = EA_A;
                        ope->eas.reg |= 8; ope->ead.reg |= 8;           // to be sure
                        ope->ead.isize = 4;
                        ope->op = _OP_exgaa;
                    } else {                                        // EXG Dx,Ay
                        ope->eas = ea1; ope->eas.imode = EA_A;
                        ope->eas.reg |= 8;                              // to be sure
                        ope->eas.isize = 4;
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->ead.isize = 4;
                        ope->op = _OP_exgad;
                    }
                } else if (ea_d) {                                // ABCD EXG ?
                    if (ea_size == 0) {                                // ABCD Dy,Dx
                        ope->eas = ea1; ope->eas.imode = EA_D;
                        ope->eas.isize = 1;
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->ead.isize = 1;
                        ope->op = _OP_abcd;
                    } else if (ea_size == 1) {                        // EXG Dy,Dx
                        ope->eas = ea1; ope->eas.imode = EA_D;
                        ope->eas.isize = 4;
                        ope->ead = ea2; ope->ead.imode = EA_D;
                        ope->ead.isize = 4;
                        ope->op = _OP_exgdd;
                    } else ill_op = true;
                } else if (ea_memory && ea_alterable) {            // AND Dn,Ea
                    ope->ead = ea1R;
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->op = _OP_and;
                } else ill_op = true;
            } else {                                        // AND ?
                if (ea_data) {                                    // AND Ea,Dn
                    ope->eas = ea1R;
                    ope->ead = ea2; ope->ead.imode = EA_D;
                    ope->op = _OP_and;
                } else ill_op = true;
            }
            break;
        case 0xE:    // ASx LSx ROXs ROx BFxxx
            if (ea_size11) {                                // xxx Ea ?
                if (op11) {
                    switch (op11_8) {
                        case 8: ope->op = (ea_d) ? _OP_bftstD : _OP_bftst; break;
                        case 9: ope->op = (ea_d) ? _OP_bfextuD : _OP_bfextu; break;
                        case 10: ope->op = (ea_d) ? _OP_bfchgD : _OP_bfchg; break;
                        case 11: ope->op = (ea_d) ? _OP_bfextsD : _OP_bfexts; break;
                        case 12: ope->op = (ea_d) ? _OP_bfclrD : _OP_bfclr; break;
                        case 13: ope->op = (ea_d) ? _OP_bfffoD : _OP_bfffo; break;
                        case 14: ope->op = (ea_d) ? _OP_bfsetD : _OP_bfset; break;
                        case 15: ope->op = (ea_d) ? _OP_bfinsD : _OP_bfins; break;
                        default: ill_op = true; break;                // can not happen but anyway
                    }
                    if (ea_control || ea_d) {
                        ope->ead = ea1R;
                        _read = false;
                        ope->eas.imode = EA_IMM;        // get extension word
                        ope->eas.isize = 2;
                        _wead = false;          // write done in the op if needed
                    } else ill_op = true;
                } else if (ea_memory && ea_alterable) {            // xxx Ea
                    switch (op11_9) {
                        case 0: ope->op = (op8) ? _OP_aslm : _OP_asrm; break;
                        case 1: ope->op = (op8) ? _OP_lslm : _OP_lsrm; break;
                        case 2: ope->op = (op8) ? _OP_roxlm : _OP_roxrm; break;
                        case 3: ope->op = (op8) ? _OP_rolm : _OP_rorm; break;
                    }
                    ope->eas = ea1R;
                    ope->eas.isize = 2;
                    _sd = true;
                } else ill_op = true;
            } else {                                        // xxx ,Dn ?
                switch (op4_3) {
                    case 0: ope->op = (op8) ? _OP_asl : _OP_asr; break;
                    case 1: ope->op = (op8) ? _OP_lsl : _OP_lsr; break;
                    case 2: ope->op = (op8) ? _OP_roxl : _OP_roxr; break;
                    case 3: ope->op = (op8) ? _OP_rol : _OP_ror; break;
                }
                if (op5) {                                        // xxx Dx,Dn
                    ope->eas = ea2; ope->eas.imode = EA_D;
                    ope->eas.isize = 1;
                    ope->ead = ea1; ope->ead.imode = EA_D;
                    ope->cycles = (ope->ead.isize == 2) ? 2 : 4;
                } else {                                        // xxx #,Dn
                    ope->eas.imode = EA_NONE;
                    ope->eas.imm.b[0] = (op11_9 == 0) ? 8 : op11_9;
                    _reas = false;
                    ope->ead = ea1; ope->ead.imode = EA_D;
                    ope->cycles = (ope->ead.isize == 2) ? 2 : 4;
                }
            }
            break;
        case 0xF:    // LINEF
            if (op11_9 == 1) {              // my M68881
                if (true) { // there is a 68881/2 System.is68881) {
                    switch(op8_6) {
                        case 0:     // cp general instruction
                            ope->eas = ea1R;                    // could be changed later ;)
                            ope->ead = ea1R;                    // could be changed later ;)
                            ope->op = _QOP_fpu0;                // fonction rapide (qg_bind)
                            ope->cycles = 0;
                            break;
                        case 1:     // set on condition & test decrement & branch & trap
                            ope->eas.imode = EA_IMM;        // get cc
                            ope->eas.isize = 2;
                            _read = false;
                            _wead = false;
                            ope->ead = ea1R;
                            ope->ead.isize = 1;
                            switch (ea_mode) {
                                case 0:
                                case 2:
                                case 3:
                                case 4:
                                case 5:
                                case 6:         // FScc Ea
                                    ope->op = Fpu_fscc;     // the byte is written by Fpu_fscc (_wead stays false)
                                    ope->cycles = 20;       // average
                                    break;
                                case 1:         // FDBcc Dn, displacement 16
                                    ope->ead.imode = EA_NONE;
                                    ope->eas.isize = 4;         // get cc & displacement
                                    ope->op = Fpu_fdbcc;
                                    ope->cycles = 20;       // average
                                    break;
                                case 7:
                                    switch (ea_reg) {
                                        case 0:         // FScc abs.W
                                        case 1:         // FScc abs.L
                                            ope->op = Fpu_fscc;     // the byte is written by Fpu_fscc
                                            ope->cycles = 20;       // average
                                            break;
                                        case 2:         // FTRAPcc.W #data
                                            ope->ead.imode = EA_NONE;
                                            ope->op = Fpu_trapccw;
                                            ope->cycles = 20;       // add 20 when taken
                                            break;
                                        case 3:         // FTRAPcc.L #data
                                            ope->ead.imode = EA_NONE;
                                            ope->op = Fpu_trapccl;
                                            ope->cycles = 22;       // add 20 when taken
                                            break;
                                        case 4:         // FTRAPcc
                                            ope->ead.imode = EA_NONE;
                                            ope->op = Fpu_trapcc;
                                            ope->cycles = 19;       // add 20 when taken
                                            break;
                                        default:
                                            ope->vector = 0xB;
                                            break;
                                    }
                            }
                            break;
                        case 2:     // cp branch on condition & nop
                            _sd = true;                     // monadic
                            ope->eas.imode = EA_IMM;        // get displacement
                            ope->eas.isize = 2;
                            ope->ead.imode = EA_NONE;
                            ope->eas.reg = (op & 0x1F);     // is cc
                            ope->op = Fpu_bcc16;
                            _wead = false;                  // and nothing to write back
                            break;
                        case 3:     // cp branch on condition
                            _sd = true;
                            ope->eas.imode = EA_IMM;        // get displacement
                            ope->eas.isize = 4;
                            ope->ead.imode = EA_NONE;
                            ope->eas.reg = (op & 0x1F);     // is cc
                            ope->op = Fpu_bcc32;
                            ope->cycles = 19;               // average
                            _wead = false;                  // and nothing to write back
                            break;
                        case 4:     // cp save ??
                            if ((ea_control && ea_alterable) || ea_iad) {   // fsave : control alterable or -(An)
                                _sd = true;
                                ope->eas = ea1R;
                                _reas = false;
                                ope->eas.isize = 0;                  // prepare for an null frame
                                ope->ead.imode = EA_NONE;
                                _read = false;
                                _wead = false;
                                ope->op = Fpu_save;
                                ope->vector = 0x08;                        // privilegied
                                ope->cycles = 100;
                            } else ope->vector = 0x0B;
                            break;
                        case 5:     // cp restore ??
                            if (ea_control || ea_iai) {   // yes frestore
                                _sd = true;
                                ope->eas = ea1R;
                                _reas = false;
                                ope->eas.isize = 4;                  // prepare for an null frame
                                ope->ead.imode = EA_NONE;
                                _read = false;
                                _wead = false;
                                ope->op = Fpu_restore;
                                ope->vector = 0x08;                        // privilegied
                                ope->cycles = 100;
                            } else ope->vector = 0x0B;
                            break;
                        default:
                            ope->vector = 0x0B;
                            break;
                    }
                } else {
                    ope->vector = 0x0B;
                }
                break;
            } else if (op11_9 == 0) {       // PMMU & 68030 MMU ?
                if (true) { // 68030
                    ope->vector = 8;            // priviledged by default
                    switch(op8_6) {
                        case 0:     // cp general instruction
                            ope->eas = ea1R;                    // could be changed later ;)
                            ope->ead.imode = EA_NONE;           // could be changed later ;)
                            _reas = false;                      // do not read eas
                            _read = false;                      // do not read ead
                            _wead = false;                      // do not write ead
                            _sd = true;                         // always single op ?
                            ope->op = _QOP_pmmu0;               // fonction rapide (qg_bind)
                            ope->cycles = 0;                    // later
                            break;
                        case 1:     // set on condition & test decrement & branch & trap
                            ope->vector = 11;               // line F for 68030
                            break;
                        case 2:     // cp branch on condition & nop
                            ope->vector = 11;               // line F for 68030
                            break;
                        case 3:     // cp branch on condition
                            ope->vector = 11;               // line F for 68030
                            break;
                        case 4:     // cp save ??
                            ope->vector = 11;               // line F for 68030
                            break;
                        case 5:     // cp restore ??
                            ope->vector = 11;               // line F for 68030
                            break;
                        default:
                            ope->vector = 11;       // Line F
                            break;
                    }
                } else {
                    ope->vector = 11;           // no PMMU so Line F
                }
                break;
            } else if (op11_9 == 2) {       // 68040, MMU
                ope->vector = 11;               // line F
            } else if (op11_9 == 2) {       // 68040, MOVE16
                ope->vector = 11;               // line F
            } else {
                ope->vector = 11;               // line F
            }
            break;
    }
    if (ill_op) {
        ope->vector = 4;        // Illegal instruction
        ope->quick = false;
    }
    
    if (ope->eas.imode == EA_NONE) {
        _reas = false;
        if (ope->ead.imode == EA_NONE) {
            _sd = true;                     // for no params ops
        }
    } else {
        ope->eas.qual = _ea_qual(ope->eas.imode);
    }
    if (ope->ead.imode == EA_NONE) {
        _read = false;
        if (!_sd)
            _wead = false; // ?? usefull
    } else {
        ope->ead.qual = _ea_qual(ope->ead.imode);
    }
    
    ope->sd = _sd;
    ope->reas = _reas;
    ope->read = _read;
    ope->wead = _wead;
}

static int qg_index(int m) {
    switch (m) {
        case EA_NONE: return 0;
        case EA_D: return 1;
        case EA_A: return 2;
        case EA_IA: return 3;
        case EA_IAI: return 4;
        case EA_IAD: return 5;
        case EA_IDA: return 6;
        case EA_IDAX: return 7;
        case EA_IXW: return 8;
        case EA_IXL: return 9;
        case EA_IDP: return 10;
        case EA_IDPX: return 11;
        case EA_IMM: return 12;
        case EA_BCC: return 13;
        case EA_DBCC: return 14;
        case EA_CCR: return 15;
        case EA_SR: return 16;
        case EA_USP: return 17;
        default: return -1;
    }
}


// replaces the generic path of a table entry with its fast function:
// generated (_QG_), or dedicated for general FPU and PMMU instructions
static void qg_bind(OPD *o) {
    if (o->quick || (o->op == NULL)) return;                    // already fast (_QOP_)
    if ((o->op == _QOP_fpu0) || (o->op == _QOP_pmmu0)) { o->quick = true; return; }
    int si = qg_index(o->eas.imode);
    int di = qg_index(o->ead.imode);
    if (o->sd) {
        if (si < 0) return;
        o->gop = o->op;
        o->op = qg1_tab[si];
    } else {
        if ((si < 0) || (di < 0)) return;
        o->gop = o->op;
        o->op = qg2_tab[si][di];
    }
    o->quick = true;
#ifdef QF_FUSED
    // fused function if the operation and the modes have one (same body, direct call)
    for (int k = 0; k < qf_count; k++) {
        const QFEntry *q = &qf_tab[k];
        if ((q->gop == o->gop) && (q->sd == (o->sd ? 1 : 0)) && (q->sm == o->eas.imode) &&
            (o->sd || (q->dm == o->ead.imode))) {
            o->op = q->fn;
            break;
        }
    }
#endif
}

// reduction of the decode descriptor to a table entry (checks that nothing is lost)
static int op_pack(WORD i, OP *o, const OPD *d) {
    int bad = 0;
    memset(o, 0, sizeof(*o));
    o->op = d->op;
    o->gop = d->gop;
    o->eas.imode = (BYTE) d->eas.imode;
    o->eas.qual = d->eas.qual;
    o->eas.reg = d->eas.reg;
    o->eas.isize = d->eas.isize;
    o->ead.imode = (BYTE) d->ead.imode;
    o->ead.qual = d->ead.qual;
    o->ead.reg = d->ead.reg;
    o->ead.isize = d->ead.isize;
    o->cycles = d->cycles;
    o->imm = (SBYTE) d->eas.imm.l;
    o->vector = d->vector;
    o->reas = d->reas;
    o->read = d->read;
    o->wead = d->wead;
    if (((SDWORD) o->imm != d->eas.imm.sl) || (d->ead.imm.l != 0)) {
        fprintf(stderr, "Cpu30_InitOps : %04X constante %08X/%08X non représentable\n", i, d->eas.imm.l, d->ead.imm.l);
        bad++;
    }
    // no generic path any more: every executable instruction (vector 0, or 8 in supervisor)
    // must have a fast function
    if (((d->vector == 0) || (d->vector == 8)) && ((d->op == NULL) || !d->quick)) {
        fprintf(stderr, "Cpu30_InitOps : %04X sans fonction rapide\n", i);
        bad++;
    }
    return bad;
}

void Cpu30_InitOps(void) {
    int i;
    int bad = 0;
    for (i = 0; i < 65536; i++) {
        OPD d;
        memset(&d, 0, sizeof(d));                   // like the old static table (reset to zero)
        decodeOp(i, &d);
        qg_bind(&d);
        if (bad < 16)
            bad += op_pack(i, &__ops[i], &d);
        else
            (void) op_pack(i, &__ops[i], &d);
        Fpu_DecodeOp0(i, &__opsf_0[i]);
        Mmu30_DecodeOp0(i, &__opsp_0[i]);
    }
    if (bad) fprintf(stderr, "Cpu30_InitOps : table incomplète (voir ci-dessus)\n");
}

