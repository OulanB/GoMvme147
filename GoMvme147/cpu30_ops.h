//
//  cpu30_ops.h
//  Mvme147
//
//  Link between the 68030 operations (cpu30_ops.c) and their decoding (cpu30_decode.c):
//  functions referenced by decodeOp, tables of the generated fast functions.
//  (extracted from mc68k.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 12/01/2017. & Claude
//

#ifndef CPU30_OPS_H
#define CPU30_OPS_H

#include "cpu30.h"

#define QF_FUSED            // fused _QF_ functions (cpu30_qf.inc; comment out to go back to _QG_ only)

// generated fast functions (cpu30_ops.c), indexed by qg_index (cpu30_decode.c)
extern const Top68k qg1_tab[18];
extern const Top68k qg2_tab[18][18];

#ifdef QF_FUSED
typedef struct {
    Top68k gop;                 // operation
    BYTE sd;                    // 1: _QF1_ (a single EA)
    BYTE sm, dm;                // EA modes
    Top68k fn;                  // fused function
} QFEntry;
extern const QFEntry qf_tab[];          // cpu30_qf.inc, by decreasing frequency
extern const int qf_count;
#endif

// operations and hand-written fast functions, referenced by decodeOp
void _QOP_moveq(CPU30 *c30, const OP *ope);
void _OP_trapcc0(CPU30 *c30, const OP *ope);
void _OP_trapcc1(CPU30 *c30, const OP *ope);
void _OP_trapcc2(CPU30 *c30, const OP *ope);
void _OP_trapcc3(CPU30 *c30, const OP *ope);
void _OP_trapcc4(CPU30 *c30, const OP *ope);
void _OP_trapcc5(CPU30 *c30, const OP *ope);
void _OP_trapcc6(CPU30 *c30, const OP *ope);
void _OP_trapcc7(CPU30 *c30, const OP *ope);
void _OP_trapcc8(CPU30 *c30, const OP *ope);
void _OP_trapcc9(CPU30 *c30, const OP *ope);
void _OP_trapccA(CPU30 *c30, const OP *ope);
void _OP_trapccB(CPU30 *c30, const OP *ope);
void _OP_trapccC(CPU30 *c30, const OP *ope);
void _OP_trapccD(CPU30 *c30, const OP *ope);
void _OP_trapccE(CPU30 *c30, const OP *ope);
void _OP_trapccF(CPU30 *c30, const OP *ope);
void _OP_pack(CPU30 *c30, const OP *ope);
void _OP_unpk(CPU30 *c30, const OP *ope);
void _OP_cmp2(CPU30 *c30, const OP *ope);
void _OP_cas(CPU30 *c30, const OP *ope);
void _OP_cas2(CPU30 *c30, const OP *ope);
void _OP_bftstD(CPU30 *c30, const OP *ope);
void _OP_bftst(CPU30 *c30, const OP *ope);
void _OP_bfclrD(CPU30 *c30, const OP *ope);
void _OP_bfclr(CPU30 *c30, const OP *ope);
void _OP_bfsetD(CPU30 *c30, const OP *ope);
void _OP_bfset(CPU30 *c30, const OP *ope);
void _OP_bfchgD(CPU30 *c30, const OP *ope);
void _OP_bfchg(CPU30 *c30, const OP *ope);
void _OP_bfinsD(CPU30 *c30, const OP *ope);
void _OP_bfins(CPU30 *c30, const OP *ope);
void _OP_bfextuD(CPU30 *c30, const OP *ope);
void _OP_bfextu(CPU30 *c30, const OP *ope);
void _OP_bfextsD(CPU30 *c30, const OP *ope);
void _OP_bfexts(CPU30 *c30, const OP *ope);
void _OP_bfffoD(CPU30 *c30, const OP *ope);
void _OP_bfffo(CPU30 *c30, const OP *ope);
void _OP_moveccn(CPU30 *c30, const OP *ope);
void _OP_movecnc(CPU30 *c30, const OP *ope);
void _OP_movep_1(CPU30 *c30, const OP *ope);
void _OP_movep_2(CPU30 *c30, const OP *ope);
void _OP_btst(CPU30 *c30, const OP *ope);
void _OP_bchg(CPU30 *c30, const OP *ope);
void _OP_bclr(CPU30 *c30, const OP *ope);
void _OP_bset(CPU30 *c30, const OP *ope);
void _OP_or(CPU30 *c30, const OP *ope);
void _OP_and(CPU30 *c30, const OP *ope);
void _OP_eor(CPU30 *c30, const OP *ope);
void _OP_add(CPU30 *c30, const OP *ope);
void _OP_adda(CPU30 *c30, const OP *ope);
void _OP_addx(CPU30 *c30, const OP *ope);
void _OP_sub(CPU30 *c30, const OP *ope);
void _OP_suba(CPU30 *c30, const OP *ope);
void _OP_subx(CPU30 *c30, const OP *ope);
void _OP_abcd(CPU30 *c30, const OP *ope);
void _OP_sbcd(CPU30 *c30, const OP *ope);
void _OP_cmp(CPU30 *c30, const OP *ope);
void _OP_cmpa(CPU30 *c30, const OP *ope);
void _OP_moveb(CPU30 *c30, const OP *ope);
void _OP_movew(CPU30 *c30, const OP *ope);
void _OP_movel(CPU30 *c30, const OP *ope);
void _OP_moveaw(CPU30 *c30, const OP *ope);
void _OP_moveal(CPU30 *c30, const OP *ope);
void _OP_lea(CPU30 *c30, const OP *ope);
void _OP_chkw(CPU30 *c30, const OP *ope);
void _OP_chkl(CPU30 *c30, const OP *ope);
void _OP_negx(CPU30 *c30, const OP *ope);
void _OP_neg(CPU30 *c30, const OP *ope);
void _OP_clr(CPU30 *c30, const OP *ope);
void _OP_not(CPU30 *c30, const OP *ope);
void _OP_orisr(CPU30 *c30, const OP *ope);
void _OP_andisr(CPU30 *c30, const OP *ope);
void _OP_eorisr(CPU30 *c30, const OP *ope);
void _OP_oricr(CPU30 *c30, const OP *ope);
void _OP_andicr(CPU30 *c30, const OP *ope);
void _OP_eoricr(CPU30 *c30, const OP *ope);
void _OP_movesr(CPU30 *c30, const OP *ope);
void _OP_moveccr(CPU30 *c30, const OP *ope);
void _OP_nbcd(CPU30 *c30, const OP *ope);
void _OP_swap(CPU30 *c30, const OP *ope);
void _OP_pea(CPU30 *c30, const OP *ope);
void _OP_ext(CPU30 *c30, const OP *ope);
void _OP_extb(CPU30 *c30, const OP *ope);
void _OP_movemlea(CPU30 *c30, const OP *ope);
void _OP_movemeal(CPU30 *c30, const OP *ope);
void _OP_tst(CPU30 *c30, const OP *ope);
void _OP_tas(CPU30 *c30, const OP *ope);
void _OP_jmp(CPU30 *c30, const OP *ope);
void _OP_jsr(CPU30 *c30, const OP *ope);
void _OP_trap(CPU30 *c30, const OP *ope);
void _OP_link(CPU30 *c30, const OP *ope);
void _OP_unlk(CPU30 *c30, const OP *ope);
void _OP_reset(CPU30 *c30, const OP *ope);
void _OP_nop(CPU30 *c30, const OP *ope);
void _OP_rtd(CPU30 *c30, const OP *ope);
void _OP_rts(CPU30 *c30, const OP *ope);
void _OP_trapv(CPU30 *c30, const OP *ope);
void _OP_rtr(CPU30 *c30, const OP *ope);
void _OP_dbcc0(CPU30 *c30, const OP *ope);
void _OP_dbcc1(CPU30 *c30, const OP *ope);
void _OP_dbcc2(CPU30 *c30, const OP *ope);
void _OP_dbcc3(CPU30 *c30, const OP *ope);
void _OP_dbcc4(CPU30 *c30, const OP *ope);
void _OP_dbcc5(CPU30 *c30, const OP *ope);
void _OP_dbcc6(CPU30 *c30, const OP *ope);
void _OP_dbcc7(CPU30 *c30, const OP *ope);
void _OP_dbcc8(CPU30 *c30, const OP *ope);
void _OP_dbcc9(CPU30 *c30, const OP *ope);
void _OP_dbccA(CPU30 *c30, const OP *ope);
void _OP_dbccB(CPU30 *c30, const OP *ope);
void _OP_dbccC(CPU30 *c30, const OP *ope);
void _OP_dbccD(CPU30 *c30, const OP *ope);
void _OP_dbccE(CPU30 *c30, const OP *ope);
void _OP_dbccF(CPU30 *c30, const OP *ope);
void _OP_scc0(CPU30 *c30, const OP *ope);
void _OP_scc1(CPU30 *c30, const OP *ope);
void _OP_scc2(CPU30 *c30, const OP *ope);
void _OP_scc3(CPU30 *c30, const OP *ope);
void _OP_scc4(CPU30 *c30, const OP *ope);
void _OP_scc5(CPU30 *c30, const OP *ope);
void _OP_scc6(CPU30 *c30, const OP *ope);
void _OP_scc7(CPU30 *c30, const OP *ope);
void _OP_scc8(CPU30 *c30, const OP *ope);
void _OP_scc9(CPU30 *c30, const OP *ope);
void _OP_sccA(CPU30 *c30, const OP *ope);
void _OP_sccB(CPU30 *c30, const OP *ope);
void _OP_sccC(CPU30 *c30, const OP *ope);
void _OP_sccD(CPU30 *c30, const OP *ope);
void _OP_sccE(CPU30 *c30, const OP *ope);
void _OP_sccF(CPU30 *c30, const OP *ope);
void _OP_bcc0(CPU30 *c30, const OP *ope);
void _OP_bcc1(CPU30 *c30, const OP *ope);
void _OP_divsul(CPU30 *c30, const OP *ope);
void _OP_divs(CPU30 *c30, const OP *ope);
void _OP_divu(CPU30 *c30, const OP *ope);
void _OP_mulsul(CPU30 *c30, const OP *ope);
void _OP_mulu(CPU30 *c30, const OP *ope);
void _OP_muls(CPU30 *c30, const OP *ope);
void _OP_exgaa(CPU30 *c30, const OP *ope);
void _OP_exgad(CPU30 *c30, const OP *ope);
void _OP_exgdd(CPU30 *c30, const OP *ope);
void _OP_asl(CPU30 *c30, const OP *ope);
void _OP_asr(CPU30 *c30, const OP *ope);
void _OP_lsl(CPU30 *c30, const OP *ope);
void _OP_lsr(CPU30 *c30, const OP *ope);
void _OP_roxl(CPU30 *c30, const OP *ope);
void _OP_roxr(CPU30 *c30, const OP *ope);
void _OP_rol(CPU30 *c30, const OP *ope);
void _OP_ror(CPU30 *c30, const OP *ope);
void _OP_aslm(CPU30 *c30, const OP *ope);
void _OP_asrm(CPU30 *c30, const OP *ope);
void _OP_lslm(CPU30 *c30, const OP *ope);
void _OP_lsrm(CPU30 *c30, const OP *ope);
void _OP_roxlm(CPU30 *c30, const OP *ope);
void _OP_roxrm(CPU30 *c30, const OP *ope);
void _OP_rolm(CPU30 *c30, const OP *ope);
void _OP_rorm(CPU30 *c30, const OP *ope);
void _OP_nil(CPU30 *c30, const OP *ope);
void _QOP_bra(CPU30 *c30, const OP *ope);
void _QOP_bsr(CPU30 *c30, const OP *ope);
void _QOP_bcc2(CPU30 *c30, const OP *ope);
void _QOP_bcc3(CPU30 *c30, const OP *ope);
void _QOP_bcc4(CPU30 *c30, const OP *ope);
void _QOP_bcc5(CPU30 *c30, const OP *ope);
void _QOP_bcc6(CPU30 *c30, const OP *ope);
void _QOP_bcc7(CPU30 *c30, const OP *ope);
void _QOP_bcc8(CPU30 *c30, const OP *ope);
void _QOP_bcc9(CPU30 *c30, const OP *ope);
void _QOP_bccA(CPU30 *c30, const OP *ope);
void _QOP_bccB(CPU30 *c30, const OP *ope);
void _QOP_bccC(CPU30 *c30, const OP *ope);
void _QOP_bccD(CPU30 *c30, const OP *ope);
void _QOP_bccE(CPU30 *c30, const OP *ope);
void _QOP_bccF(CPU30 *c30, const OP *ope);

// cpu30_exc.c
void _OP_stop30(CPU30 *c30, const OP *ope);
void _OP_rte30(CPU30 *c30, const OP *ope);
void _OP_moves30(CPU30 *c30, const OP *ope);

#endif /* CPU30_OPS_H */
