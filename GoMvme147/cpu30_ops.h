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
void _QOP_moveq(const OP *ope);
void _OP_trapcc0(const OP *ope);
void _OP_trapcc1(const OP *ope);
void _OP_trapcc2(const OP *ope);
void _OP_trapcc3(const OP *ope);
void _OP_trapcc4(const OP *ope);
void _OP_trapcc5(const OP *ope);
void _OP_trapcc6(const OP *ope);
void _OP_trapcc7(const OP *ope);
void _OP_trapcc8(const OP *ope);
void _OP_trapcc9(const OP *ope);
void _OP_trapccA(const OP *ope);
void _OP_trapccB(const OP *ope);
void _OP_trapccC(const OP *ope);
void _OP_trapccD(const OP *ope);
void _OP_trapccE(const OP *ope);
void _OP_trapccF(const OP *ope);
void _OP_pack(const OP *ope);
void _OP_unpk(const OP *ope);
void _OP_cmp2(const OP *ope);
void _OP_cas(const OP *ope);
void _OP_cas2(const OP *ope);
void _OP_bftstD(const OP *ope);
void _OP_bftst(const OP *ope);
void _OP_bfclrD(const OP *ope);
void _OP_bfclr(const OP *ope);
void _OP_bfsetD(const OP *ope);
void _OP_bfset(const OP *ope);
void _OP_bfchgD(const OP *ope);
void _OP_bfchg(const OP *ope);
void _OP_bfinsD(const OP *ope);
void _OP_bfins(const OP *ope);
void _OP_bfextuD(const OP *ope);
void _OP_bfextu(const OP *ope);
void _OP_bfextsD(const OP *ope);
void _OP_bfexts(const OP *ope);
void _OP_bfffoD(const OP *ope);
void _OP_bfffo(const OP *ope);
void _OP_moveccn(const OP *ope);
void _OP_movecnc(const OP *ope);
void _OP_movep_1(const OP *ope);
void _OP_movep_2(const OP *ope);
void _OP_btst(const OP *ope);
void _OP_bchg(const OP *ope);
void _OP_bclr(const OP *ope);
void _OP_bset(const OP *ope);
void _OP_or(const OP *ope);
void _OP_and(const OP *ope);
void _OP_eor(const OP *ope);
void _OP_add(const OP *ope);
void _OP_adda(const OP *ope);
void _OP_addx(const OP *ope);
void _OP_sub(const OP *ope);
void _OP_suba(const OP *ope);
void _OP_subx(const OP *ope);
void _OP_abcd(const OP *ope);
void _OP_sbcd(const OP *ope);
void _OP_cmp(const OP *ope);
void _OP_cmpa(const OP *ope);
void _OP_moveb(const OP *ope);
void _OP_movew(const OP *ope);
void _OP_movel(const OP *ope);
void _OP_moveaw(const OP *ope);
void _OP_moveal(const OP *ope);
void _OP_lea(const OP *ope);
void _OP_chkw(const OP *ope);
void _OP_chkl(const OP *ope);
void _OP_negx(const OP *ope);
void _OP_neg(const OP *ope);
void _OP_clr(const OP *ope);
void _OP_not(const OP *ope);
void _OP_orisr(const OP *ope);
void _OP_andisr(const OP *ope);
void _OP_eorisr(const OP *ope);
void _OP_oricr(const OP *ope);
void _OP_andicr(const OP *ope);
void _OP_eoricr(const OP *ope);
void _OP_movesr(const OP *ope);
void _OP_moveccr(const OP *ope);
void _OP_nbcd(const OP *ope);
void _OP_swap(const OP *ope);
void _OP_pea(const OP *ope);
void _OP_ext(const OP *ope);
void _OP_extb(const OP *ope);
void _OP_movemlea(const OP *ope);
void _OP_movemeal(const OP *ope);
void _OP_tst(const OP *ope);
void _OP_tas(const OP *ope);
void _OP_jmp(const OP *ope);
void _OP_jsr(const OP *ope);
void _OP_trap(const OP *ope);
void _OP_link(const OP *ope);
void _OP_unlk(const OP *ope);
void _OP_reset(const OP *ope);
void _OP_nop(const OP *ope);
void _OP_rtd(const OP *ope);
void _OP_rts(const OP *ope);
void _OP_trapv(const OP *ope);
void _OP_rtr(const OP *ope);
void _OP_dbcc0(const OP *ope);
void _OP_dbcc1(const OP *ope);
void _OP_dbcc2(const OP *ope);
void _OP_dbcc3(const OP *ope);
void _OP_dbcc4(const OP *ope);
void _OP_dbcc5(const OP *ope);
void _OP_dbcc6(const OP *ope);
void _OP_dbcc7(const OP *ope);
void _OP_dbcc8(const OP *ope);
void _OP_dbcc9(const OP *ope);
void _OP_dbccA(const OP *ope);
void _OP_dbccB(const OP *ope);
void _OP_dbccC(const OP *ope);
void _OP_dbccD(const OP *ope);
void _OP_dbccE(const OP *ope);
void _OP_dbccF(const OP *ope);
void _OP_scc0(const OP *ope);
void _OP_scc1(const OP *ope);
void _OP_scc2(const OP *ope);
void _OP_scc3(const OP *ope);
void _OP_scc4(const OP *ope);
void _OP_scc5(const OP *ope);
void _OP_scc6(const OP *ope);
void _OP_scc7(const OP *ope);
void _OP_scc8(const OP *ope);
void _OP_scc9(const OP *ope);
void _OP_sccA(const OP *ope);
void _OP_sccB(const OP *ope);
void _OP_sccC(const OP *ope);
void _OP_sccD(const OP *ope);
void _OP_sccE(const OP *ope);
void _OP_sccF(const OP *ope);
void _OP_bcc0(const OP *ope);
void _OP_bcc1(const OP *ope);
void _OP_divsul(const OP *ope);
void _OP_divs(const OP *ope);
void _OP_divu(const OP *ope);
void _OP_mulsul(const OP *ope);
void _OP_mulu(const OP *ope);
void _OP_muls(const OP *ope);
void _OP_exgaa(const OP *ope);
void _OP_exgad(const OP *ope);
void _OP_exgdd(const OP *ope);
void _OP_asl(const OP *ope);
void _OP_asr(const OP *ope);
void _OP_lsl(const OP *ope);
void _OP_lsr(const OP *ope);
void _OP_roxl(const OP *ope);
void _OP_roxr(const OP *ope);
void _OP_rol(const OP *ope);
void _OP_ror(const OP *ope);
void _OP_aslm(const OP *ope);
void _OP_asrm(const OP *ope);
void _OP_lslm(const OP *ope);
void _OP_lsrm(const OP *ope);
void _OP_roxlm(const OP *ope);
void _OP_roxrm(const OP *ope);
void _OP_rolm(const OP *ope);
void _OP_rorm(const OP *ope);
void _OP_nil(const OP *ope);
void _QOP_bra(const OP *ope);
void _QOP_bsr(const OP *ope);
void _QOP_bcc2(const OP *ope);
void _QOP_bcc3(const OP *ope);
void _QOP_bcc4(const OP *ope);
void _QOP_bcc5(const OP *ope);
void _QOP_bcc6(const OP *ope);
void _QOP_bcc7(const OP *ope);
void _QOP_bcc8(const OP *ope);
void _QOP_bcc9(const OP *ope);
void _QOP_bccA(const OP *ope);
void _QOP_bccB(const OP *ope);
void _QOP_bccC(const OP *ope);
void _QOP_bccD(const OP *ope);
void _QOP_bccE(const OP *ope);
void _QOP_bccF(const OP *ope);

// cpu30_exc.c
void _OP_stop30(const OP *ope);
void _OP_rte30(const OP *ope);
void _OP_moves30(const OP *ope);

#endif /* CPU30_OPS_H */
