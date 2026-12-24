// cpu30_qf.inc: included by cpu30_ops.c (do not compile on its own)
//
// Fused functions (_QF_): same body as _QG1_/_QG2_ (same EAs, same tests, same
// cycles), but the operation is called directly (and inlined by the
// compiler) instead of going through ope->gop. Generated block (tools/gen_qf2.py): the 259
// most executed (operation, modes) combinations (opstats of a make kern_tc.o, 99.9 % of the
// instructions going through the _QG_); qg_bind picks the fused function when it exists.
//
#define QF1(ON, SN, SM) \
static void _QF1_##ON##_##SN(CPU30 *c30, const OP *op) { \
    if (SM != EA_NONE) { \
        ea30_do(c30, SM, &op->eas, &cpu->s, !(cpu->wead), op->reas); \
        if (cpu->bus != BUS_OK) return; \
    } \
    _OP_##ON(c30, op); \
    if (cpu->bus != BUS_OK) return; \
    if (cpu->vector != 0) return; \
    if (cpu->wead) ea30_write(c30, SM, &op->eas, &cpu->s); \
}
#define QF2(ON, SN, DN, SM, DM) \
static void _QF2_##ON##_##SN##_##DN(CPU30 *c30, const OP *op) { \
    if (SM != EA_NONE) { \
        ea30_do(c30, SM, &op->eas, &cpu->s, true, op->reas); \
        if (cpu->bus != BUS_OK) return; \
    } \
    if (DM != EA_NONE) { \
        ea30_do(c30, DM, &op->ead, &cpu->d, !(cpu->wead), op->read); \
        if (cpu->bus != BUS_OK) return; \
    } \
    _OP_##ON(c30, op); \
    if (cpu->bus != BUS_OK) return; \
    if (cpu->vector != 0) return; \
    if (cpu->wead) ea30_write(c30, DM, &op->ead, &cpu->d); \
}

QF1(tst, IDA, EA_IDA)
QF2(moveal, IDA, A, EA_IDA, EA_A)
QF2(movel, IDA, D, EA_IDA, EA_D)
QF2(cmp, IMM, D, EA_IMM, EA_D)
QF2(movel, D, D, EA_D, EA_D)
QF1(clr, D, EA_D)
QF2(adda, NONE, A, EA_NONE, EA_A)
QF1(rts, NONE, EA_NONE)
QF2(add, D, D, EA_D, EA_D)
QF2(cmp, D, D, EA_D, EA_D)
QF2(movel, D, IDA, EA_D, EA_IDA)
QF1(tst, D, EA_D)
QF2(movel, D, IAD, EA_D, EA_IAD)
QF2(movel, A, D, EA_A, EA_D)
QF2(moveal, D, A, EA_D, EA_A)
QF2(cmp, A, D, EA_A, EA_D)
QF2(movel, A, IAD, EA_A, EA_IAD)
QF2(lea, IDA, A, EA_IDA, EA_A)
QF2(and, D, D, EA_D, EA_D)
QF2(sub, D, D, EA_D, EA_D)
QF2(add, NONE, D, EA_NONE, EA_D)
QF2(lsl, NONE, D, EA_NONE, EA_D)
QF1(tst, A, EA_A)
QF2(moveb, IA, D, EA_IA, EA_D)
QF2(and, IMM, D, EA_IMM, EA_D)
QF2(movemlea, IMM, IAD, EA_IMM, EA_IAD)
QF2(moveb, IDA, D, EA_IDA, EA_D)
QF1(clr, IAI, EA_IAI)
QF2(movel, IDA, IAD, EA_IDA, EA_IAD)
QF2(sub, NONE, D, EA_NONE, EA_D)
QF2(movemeal, IMM, IAI, EA_IMM, EA_IAI)
QF2(or, D, D, EA_D, EA_D)
QF2(moveal, IDAX, A, EA_IDAX, EA_A)
QF2(movel, A, IDA, EA_A, EA_IDA)
QF2(lsr, D, D, EA_D, EA_D)
QF1(jmp, IDPX, EA_IDPX)
QF2(moveal, IA, A, EA_IA, EA_A)
QF2(moveal, A, A, EA_A, EA_A)
QF2(lea, IDPX, A, EA_IDPX, EA_A)
QF2(lsl, D, D, EA_D, EA_D)
QF2(adda, D, A, EA_D, EA_A)
QF2(moveb, D, D, EA_D, EA_D)
QF1(clr, IDA, EA_IDA)
QF2(movel, IDAX, D, EA_IDAX, EA_D)
QF2(movel, IA, D, EA_IA, EA_D)
QF2(adda, IMM, A, EA_IMM, EA_A)
QF2(btst, IMM, D, EA_IMM, EA_D)
QF2(cmpa, D, A, EA_D, EA_A)
QF2(dbcc1, D, DBCC, EA_D, EA_DBCC)
QF2(suba, NONE, A, EA_NONE, EA_A)
QF2(movel, D, IAI, EA_D, EA_IAI)
QF2(movel, IAI, IAI, EA_IAI, EA_IAI)
QF1(jsr, IXL, EA_IXL)
QF2(lea, IDAX, A, EA_IDAX, EA_A)
QF1(extb, D, EA_D)
QF2(movel, IAI, D, EA_IAI, EA_D)
QF2(cmp, IDA, D, EA_IDA, EA_D)
QF2(moveb, IAI, D, EA_IAI, EA_D)
QF2(movel, IDA, IDA, EA_IDA, EA_IDA)
QF1(jsr, IA, EA_IA)
QF2(moveal, IAI, A, EA_IAI, EA_A)
QF2(cmpa, IDA, A, EA_IDA, EA_A)
QF1(tst, IAI, EA_IAI)
QF2(movel, D, IA, EA_D, EA_IA)
QF2(lsr, NONE, D, EA_NONE, EA_D)
QF2(pea, IDA, IAD, EA_IDA, EA_IAD)
QF2(add, A, D, EA_A, EA_D)
QF1(clr, IAD, EA_IAD)
QF2(btst, IMM, IDA, EA_IMM, EA_IDA)
QF2(add, IDA, D, EA_IDA, EA_D)
QF2(eor, D, D, EA_D, EA_D)
QF2(moveal, IXL, A, EA_IXL, EA_A)
QF1(not, D, EA_D)
QF2(movew, IDA, D, EA_IDA, EA_D)
QF2(movel, IAD, IAD, EA_IAD, EA_IAD)
QF2(addx, D, D, EA_D, EA_D)
QF1(neg, D, EA_D)
QF2(cmpa, A, A, EA_A, EA_A)
QF2(movew, IA, D, EA_IA, EA_D)
QF2(add, IMM, D, EA_IMM, EA_D)
QF2(movel, IXL, D, EA_IXL, EA_D)
QF2(link, A, IMM, EA_A, EA_IMM)
QF1(unlk, A, EA_A)
QF2(mulsul, IMM, D, EA_IMM, EA_D)
QF2(subx, D, D, EA_D, EA_D)
QF2(pea, IXW, IAD, EA_IXW, EA_IAD)
QF2(btst, IMM, IDAX, EA_IMM, EA_IDAX)
QF2(moveb, IDA, IDA, EA_IDA, EA_IDA)
QF2(and, IDA, D, EA_IDA, EA_D)
QF2(moves30, IMM, IAI, EA_IMM, EA_IAI)
QF2(sub, IAI, D, EA_IAI, EA_D)
QF2(movel, IMM, D, EA_IMM, EA_D)
QF2(movemeal, IMM, IDA, EA_IMM, EA_IDA)
QF2(moveb, IDAX, D, EA_IDAX, EA_D)
QF2(cmp, IMM, IA, EA_IMM, EA_IA)
QF2(sub, A, D, EA_A, EA_D)
QF2(cmp, IA, D, EA_IA, EA_D)
QF2(movew, D, D, EA_D, EA_D)
QF2(lea, IXL, A, EA_IXL, EA_A)
QF2(add, NONE, IDA, EA_NONE, EA_IDA)
QF1(swap, D, EA_D)
QF2(movew, IDAX, D, EA_IDAX, EA_D)
QF2(moveb, D, IAI, EA_D, EA_IAI)
QF1(scc5, D, EA_D)
QF2(moveb, IAI, IAI, EA_IAI, EA_IAI)
QF2(cmp, IXL, D, EA_IXL, EA_D)
QF2(movel, IA, IAD, EA_IA, EA_IAD)
QF1(tst, IA, EA_IA)
QF2(movel, A, IA, EA_A, EA_IA)
QF2(bfextuD, IMM, D, EA_IMM, EA_D)
QF2(moveb, D, IA, EA_D, EA_IA)
QF2(movel, IDAX, IAD, EA_IDAX, EA_IAD)
QF2(cmp, IMM, IDA, EA_IMM, EA_IDA)
QF2(movel, IDA, IA, EA_IDA, EA_IA)
QF1(scc6, D, EA_D)
QF2(moveaw, IMM, A, EA_IMM, EA_A)
QF2(movew, IAI, D, EA_IAI, EA_D)
QF2(add, D, IDA, EA_D, EA_IDA)
QF2(movel, D, IXL, EA_D, EA_IXL)
QF2(movel, D, IDAX, EA_D, EA_IDAX)
QF1(clr, IA, EA_IA)
QF2(movel, IMM, IDA, EA_IMM, EA_IDA)
QF2(cmpa, IMM, A, EA_IMM, EA_A)
QF2(cas, IMM, IA, EA_IMM, EA_IA)
QF2(suba, D, A, EA_D, EA_A)
QF1(tst, IXL, EA_IXL)
QF2(cmp, IDAX, D, EA_IDAX, EA_D)
QF2(cmp, IAI, IAI, EA_IAI, EA_IAI)
QF2(moveaw, IDA, A, EA_IDA, EA_A)
QF2(moveb, IA, IA, EA_IA, EA_IA)
QF2(and, IMM, IDA, EA_IMM, EA_IDA)
QF2(add, D, IXL, EA_D, EA_IXL)
QF2(sub, IDA, D, EA_IDA, EA_D)
QF2(eor, IMM, D, EA_IMM, EA_D)
QF2(moveb, D, IDA, EA_D, EA_IDA)
QF2(adda, IDAX, A, EA_IDAX, EA_A)
QF1(rte30, NONE, EA_NONE)
QF2(movew, A, IDA, EA_A, EA_IDA)
QF2(moveal, USP, A, EA_USP, EA_A)
QF2(moveal, A, USP, EA_A, EA_USP)
QF1(trap, NONE, EA_NONE)
QF2(movel, IDAX, IDA, EA_IDAX, EA_IDA)
QF2(mulsul, IMM, IMM, EA_IMM, EA_IMM)
QF2(movew, D, IA, EA_D, EA_IA)
QF2(movel, IA, IDA, EA_IA, EA_IDA)
QF2(suba, A, A, EA_A, EA_A)
QF2(mulsul, IMM, IDA, EA_IMM, EA_IDA)
QF1(tst, IDAX, EA_IDAX)
QF2(moveb, IDA, IAI, EA_IDA, EA_IAI)
QF1(jsr, IDP, EA_IDP)
QF2(bftstD, IMM, D, EA_IMM, EA_D)
QF2(adda, IDA, A, EA_IDA, EA_A)
QF2(add, NONE, IDAX, EA_NONE, EA_IDAX)
QF2(or, IMM, D, EA_IMM, EA_D)
QF2(movew, IDPX, D, EA_IDPX, EA_D)
QF2(asr, NONE, D, EA_NONE, EA_D)
QF2(movew, A, D, EA_A, EA_D)
QF2(add, IA, D, EA_IA, EA_D)
QF1(scc2, D, EA_D)
QF2(adda, IA, A, EA_IA, EA_A)
QF2(movesr, D, SR, EA_D, EA_SR)
QF2(lea, IXW, A, EA_IXW, EA_A)
QF2(movesr, SR, D, EA_SR, EA_D)
QF1(sccB, D, EA_D)
QF2(movew, D, IAI, EA_D, EA_IAI)
QF2(movew, D, IDAX, EA_D, EA_IDAX)
QF2(add, D, IA, EA_D, EA_IA)
QF2(dbcc7, D, DBCC, EA_D, EA_DBCC)
QF2(cmpa, IA, A, EA_IA, EA_A)
QF2(asr, D, D, EA_D, EA_D)
QF2(movew, D, IDA, EA_D, EA_IDA)
QF2(moveb, IA, IDA, EA_IA, EA_IDA)
QF1(scc7, D, EA_D)
QF2(moveb, IAD, IAD, EA_IAD, EA_IAD)
QF2(bfffoD, IMM, D, EA_IMM, EA_D)
QF2(bfinsD, IMM, D, EA_IMM, EA_D)
QF2(cmp, IAI, D, EA_IAI, EA_D)
QF2(movesr, IMM, SR, EA_IMM, EA_SR)
QF2(moveb, IMM, IDA, EA_IMM, EA_IDA)
QF2(movel, A, IDAX, EA_A, EA_IDAX)
QF2(btst, D, D, EA_D, EA_D)
QF2(or, IDA, D, EA_IDA, EA_D)
QF2(cmp, IMM, IDAX, EA_IMM, EA_IDAX)
QF2(pea, IDAX, IAD, EA_IDAX, EA_IAD)
QF2(sub, D, IDA, EA_D, EA_IDA)
QF1(clr, IDAX, EA_IDAX)
QF2(movel, IA, IA, EA_IA, EA_IA)
QF2(btst, IMM, IXL, EA_IMM, EA_IXL)
QF2(sub, NONE, IDA, EA_NONE, EA_IDA)
QF2(and, IA, D, EA_IA, EA_D)
QF2(and, IDAX, D, EA_IDAX, EA_D)
QF2(cmpa, IDAX, A, EA_IDAX, EA_A)
QF2(cmpa, IAI, A, EA_IAI, EA_A)
QF2(moveaw, D, A, EA_D, EA_A)
QF2(movel, IXL, IAD, EA_IXL, EA_IAD)
QF2(bfextu, IMM, IDA, EA_IMM, EA_IDA)
QF2(movel, IAI, IDA, EA_IAI, EA_IDA)
QF1(jmp, IA, EA_IA)
QF2(movel, IDA, IDAX, EA_IDA, EA_IDAX)
QF2(moveb, IDA, IA, EA_IDA, EA_IA)
QF2(pea, IXL, IAD, EA_IXL, EA_IAD)
QF2(add, IDAX, D, EA_IDAX, EA_D)
QF2(moveb, IMM, IA, EA_IMM, EA_IA)
QF2(or, IMM, IDA, EA_IMM, EA_IDA)
QF2(suba, IDA, A, EA_IDA, EA_A)
QF2(add, NONE, IA, EA_NONE, EA_IA)
QF2(moveaw, IDAX, A, EA_IDAX, EA_A)
QF2(moveb, IAD, D, EA_IAD, EA_D)
QF2(add, D, IDAX, EA_D, EA_IDAX)
QF2(mulsul, IMM, IA, EA_IMM, EA_IA)
QF2(movew, A, IDAX, EA_A, EA_IDAX)
QF2(movew, IAI, IDA, EA_IAI, EA_IDA)
QF2(or, D, IDA, EA_D, EA_IDA)
QF2(ror, NONE, D, EA_NONE, EA_D)
QF2(and, IXL, D, EA_IXL, EA_D)
QF2(mulu, D, D, EA_D, EA_D)
QF2(or, IDAX, D, EA_IDAX, EA_D)
QF2(rol, D, D, EA_D, EA_D)
QF2(movew, IMM, IDA, EA_IMM, EA_IDA)
QF2(bfins, IMM, IDA, EA_IMM, EA_IDA)
QF2(rol, NONE, D, EA_NONE, EA_D)
QF2(lea, IDP, A, EA_IDP, EA_A)
QF2(adda, A, A, EA_A, EA_A)
QF1(scc1, IDA, EA_IDA)
QF2(movel, IDA, IAI, EA_IDA, EA_IAI)
QF2(bset, IMM, D, EA_IMM, EA_D)
QF2(add, NONE, IXL, EA_NONE, EA_IXL)
QF2(divsul, IMM, D, EA_IMM, EA_D)
QF2(movel, IAI, IA, EA_IAI, EA_IA)
QF2(add, IAI, D, EA_IAI, EA_D)
QF2(movew, IDA, IDA, EA_IDA, EA_IDA)
QF1(rtd, IMM, EA_IMM)
QF2(movew, IDAX, IDA, EA_IDAX, EA_IDA)
QF2(and, D, IDA, EA_D, EA_IDA)
QF2(sub, IA, D, EA_IA, EA_D)
QF1(movecnc, IMM, EA_IMM)
QF2(bftst, IMM, IDAX, EA_IMM, EA_IDAX)
QF2(movel, IMM, IA, EA_IMM, EA_IA)
QF2(moveb, IAI, IDA, EA_IAI, EA_IDA)
QF2(sub, NONE, IA, EA_NONE, EA_IA)
QF2(movel, IMM, IAD, EA_IMM, EA_IAD)
QF2(movel, A, IAI, EA_A, EA_IAI)
QF2(ror, D, D, EA_D, EA_D)
QF2(moveb, D, IDAX, EA_D, EA_IDAX)
QF1(ext, D, EA_D)
QF1(negx, D, EA_D)
QF2(pea, IDP, IAD, EA_IDP, EA_IAD)
QF2(pea, IA, IAD, EA_IA, EA_IAD)
QF1(jsr, IDAX, EA_IDAX)
QF2(moveb, IAI, IA, EA_IAI, EA_IA)
QF2(movel, IA, IAI, EA_IA, EA_IAI)
QF2(movew, IAD, IAD, EA_IAD, EA_IAD)
QF2(bclr, IMM, D, EA_IMM, EA_D)
QF2(movel, IDAX, IA, EA_IDAX, EA_IA)
QF2(moveal, IAD, A, EA_IAD, EA_A)
QF2(movel, A, IXL, EA_A, EA_IXL)
QF2(roxr, NONE, D, EA_NONE, EA_D)
QF1(scc0, IDA, EA_IDA)
QF1(scc3, D, EA_D)



const QFEntry qf_tab[] = {   // by decreasing frequency
    { _OP_tst, 1, EA_IDA, EA_NONE, _QF1_tst_IDA },
    { _OP_moveal, 0, EA_IDA, EA_A, _QF2_moveal_IDA_A },
    { _OP_movel, 0, EA_IDA, EA_D, _QF2_movel_IDA_D },
    { _OP_cmp, 0, EA_IMM, EA_D, _QF2_cmp_IMM_D },
    { _OP_movel, 0, EA_D, EA_D, _QF2_movel_D_D },
    { _OP_clr, 1, EA_D, EA_NONE, _QF1_clr_D },
    { _OP_adda, 0, EA_NONE, EA_A, _QF2_adda_NONE_A },
    { _OP_rts, 1, EA_NONE, EA_NONE, _QF1_rts_NONE },
    { _OP_add, 0, EA_D, EA_D, _QF2_add_D_D },
    { _OP_cmp, 0, EA_D, EA_D, _QF2_cmp_D_D },
    { _OP_movel, 0, EA_D, EA_IDA, _QF2_movel_D_IDA },
    { _OP_tst, 1, EA_D, EA_NONE, _QF1_tst_D },
    { _OP_movel, 0, EA_D, EA_IAD, _QF2_movel_D_IAD },
    { _OP_movel, 0, EA_A, EA_D, _QF2_movel_A_D },
    { _OP_moveal, 0, EA_D, EA_A, _QF2_moveal_D_A },
    { _OP_cmp, 0, EA_A, EA_D, _QF2_cmp_A_D },
    { _OP_movel, 0, EA_A, EA_IAD, _QF2_movel_A_IAD },
    { _OP_lea, 0, EA_IDA, EA_A, _QF2_lea_IDA_A },
    { _OP_and, 0, EA_D, EA_D, _QF2_and_D_D },
    { _OP_sub, 0, EA_D, EA_D, _QF2_sub_D_D },
    { _OP_add, 0, EA_NONE, EA_D, _QF2_add_NONE_D },
    { _OP_lsl, 0, EA_NONE, EA_D, _QF2_lsl_NONE_D },
    { _OP_tst, 1, EA_A, EA_NONE, _QF1_tst_A },
    { _OP_moveb, 0, EA_IA, EA_D, _QF2_moveb_IA_D },
    { _OP_and, 0, EA_IMM, EA_D, _QF2_and_IMM_D },
    { _OP_movemlea, 0, EA_IMM, EA_IAD, _QF2_movemlea_IMM_IAD },
    { _OP_moveb, 0, EA_IDA, EA_D, _QF2_moveb_IDA_D },
    { _OP_clr, 1, EA_IAI, EA_NONE, _QF1_clr_IAI },
    { _OP_movel, 0, EA_IDA, EA_IAD, _QF2_movel_IDA_IAD },
    { _OP_sub, 0, EA_NONE, EA_D, _QF2_sub_NONE_D },
    { _OP_movemeal, 0, EA_IMM, EA_IAI, _QF2_movemeal_IMM_IAI },
    { _OP_or, 0, EA_D, EA_D, _QF2_or_D_D },
    { _OP_moveal, 0, EA_IDAX, EA_A, _QF2_moveal_IDAX_A },
    { _OP_movel, 0, EA_A, EA_IDA, _QF2_movel_A_IDA },
    { _OP_lsr, 0, EA_D, EA_D, _QF2_lsr_D_D },
    { _OP_jmp, 1, EA_IDPX, EA_NONE, _QF1_jmp_IDPX },
    { _OP_moveal, 0, EA_IA, EA_A, _QF2_moveal_IA_A },
    { _OP_moveal, 0, EA_A, EA_A, _QF2_moveal_A_A },
    { _OP_lea, 0, EA_IDPX, EA_A, _QF2_lea_IDPX_A },
    { _OP_lsl, 0, EA_D, EA_D, _QF2_lsl_D_D },
    { _OP_adda, 0, EA_D, EA_A, _QF2_adda_D_A },
    { _OP_moveb, 0, EA_D, EA_D, _QF2_moveb_D_D },
    { _OP_clr, 1, EA_IDA, EA_NONE, _QF1_clr_IDA },
    { _OP_movel, 0, EA_IDAX, EA_D, _QF2_movel_IDAX_D },
    { _OP_movel, 0, EA_IA, EA_D, _QF2_movel_IA_D },
    { _OP_adda, 0, EA_IMM, EA_A, _QF2_adda_IMM_A },
    { _OP_btst, 0, EA_IMM, EA_D, _QF2_btst_IMM_D },
    { _OP_cmpa, 0, EA_D, EA_A, _QF2_cmpa_D_A },
    { _OP_dbcc1, 0, EA_D, EA_DBCC, _QF2_dbcc1_D_DBCC },
    { _OP_suba, 0, EA_NONE, EA_A, _QF2_suba_NONE_A },
    { _OP_movel, 0, EA_D, EA_IAI, _QF2_movel_D_IAI },
    { _OP_movel, 0, EA_IAI, EA_IAI, _QF2_movel_IAI_IAI },
    { _OP_jsr, 1, EA_IXL, EA_NONE, _QF1_jsr_IXL },
    { _OP_lea, 0, EA_IDAX, EA_A, _QF2_lea_IDAX_A },
    { _OP_extb, 1, EA_D, EA_NONE, _QF1_extb_D },
    { _OP_movel, 0, EA_IAI, EA_D, _QF2_movel_IAI_D },
    { _OP_cmp, 0, EA_IDA, EA_D, _QF2_cmp_IDA_D },
    { _OP_moveb, 0, EA_IAI, EA_D, _QF2_moveb_IAI_D },
    { _OP_movel, 0, EA_IDA, EA_IDA, _QF2_movel_IDA_IDA },
    { _OP_jsr, 1, EA_IA, EA_NONE, _QF1_jsr_IA },
    { _OP_moveal, 0, EA_IAI, EA_A, _QF2_moveal_IAI_A },
    { _OP_cmpa, 0, EA_IDA, EA_A, _QF2_cmpa_IDA_A },
    { _OP_tst, 1, EA_IAI, EA_NONE, _QF1_tst_IAI },
    { _OP_movel, 0, EA_D, EA_IA, _QF2_movel_D_IA },
    { _OP_lsr, 0, EA_NONE, EA_D, _QF2_lsr_NONE_D },
    { _OP_pea, 0, EA_IDA, EA_IAD, _QF2_pea_IDA_IAD },
    { _OP_add, 0, EA_A, EA_D, _QF2_add_A_D },
    { _OP_clr, 1, EA_IAD, EA_NONE, _QF1_clr_IAD },
    { _OP_btst, 0, EA_IMM, EA_IDA, _QF2_btst_IMM_IDA },
    { _OP_add, 0, EA_IDA, EA_D, _QF2_add_IDA_D },
    { _OP_eor, 0, EA_D, EA_D, _QF2_eor_D_D },
    { _OP_moveal, 0, EA_IXL, EA_A, _QF2_moveal_IXL_A },
    { _OP_not, 1, EA_D, EA_NONE, _QF1_not_D },
    { _OP_movew, 0, EA_IDA, EA_D, _QF2_movew_IDA_D },
    { _OP_movel, 0, EA_IAD, EA_IAD, _QF2_movel_IAD_IAD },
    { _OP_addx, 0, EA_D, EA_D, _QF2_addx_D_D },
    { _OP_neg, 1, EA_D, EA_NONE, _QF1_neg_D },
    { _OP_cmpa, 0, EA_A, EA_A, _QF2_cmpa_A_A },
    { _OP_movew, 0, EA_IA, EA_D, _QF2_movew_IA_D },
    { _OP_add, 0, EA_IMM, EA_D, _QF2_add_IMM_D },
    { _OP_movel, 0, EA_IXL, EA_D, _QF2_movel_IXL_D },
    { _OP_link, 0, EA_A, EA_IMM, _QF2_link_A_IMM },
    { _OP_unlk, 1, EA_A, EA_NONE, _QF1_unlk_A },
    { _OP_mulsul, 0, EA_IMM, EA_D, _QF2_mulsul_IMM_D },
    { _OP_subx, 0, EA_D, EA_D, _QF2_subx_D_D },
    { _OP_pea, 0, EA_IXW, EA_IAD, _QF2_pea_IXW_IAD },
    { _OP_btst, 0, EA_IMM, EA_IDAX, _QF2_btst_IMM_IDAX },
    { _OP_moveb, 0, EA_IDA, EA_IDA, _QF2_moveb_IDA_IDA },
    { _OP_and, 0, EA_IDA, EA_D, _QF2_and_IDA_D },
    { _OP_moves30, 0, EA_IMM, EA_IAI, _QF2_moves30_IMM_IAI },
    { _OP_sub, 0, EA_IAI, EA_D, _QF2_sub_IAI_D },
    { _OP_movel, 0, EA_IMM, EA_D, _QF2_movel_IMM_D },
    { _OP_movemeal, 0, EA_IMM, EA_IDA, _QF2_movemeal_IMM_IDA },
    { _OP_moveb, 0, EA_IDAX, EA_D, _QF2_moveb_IDAX_D },
    { _OP_cmp, 0, EA_IMM, EA_IA, _QF2_cmp_IMM_IA },
    { _OP_sub, 0, EA_A, EA_D, _QF2_sub_A_D },
    { _OP_cmp, 0, EA_IA, EA_D, _QF2_cmp_IA_D },
    { _OP_movew, 0, EA_D, EA_D, _QF2_movew_D_D },
    { _OP_lea, 0, EA_IXL, EA_A, _QF2_lea_IXL_A },
    { _OP_add, 0, EA_NONE, EA_IDA, _QF2_add_NONE_IDA },
    { _OP_swap, 1, EA_D, EA_NONE, _QF1_swap_D },
    { _OP_movew, 0, EA_IDAX, EA_D, _QF2_movew_IDAX_D },
    { _OP_moveb, 0, EA_D, EA_IAI, _QF2_moveb_D_IAI },
    { _OP_scc5, 1, EA_D, EA_NONE, _QF1_scc5_D },
    { _OP_moveb, 0, EA_IAI, EA_IAI, _QF2_moveb_IAI_IAI },
    { _OP_cmp, 0, EA_IXL, EA_D, _QF2_cmp_IXL_D },
    { _OP_movel, 0, EA_IA, EA_IAD, _QF2_movel_IA_IAD },
    { _OP_tst, 1, EA_IA, EA_NONE, _QF1_tst_IA },
    { _OP_movel, 0, EA_A, EA_IA, _QF2_movel_A_IA },
    { _OP_bfextuD, 0, EA_IMM, EA_D, _QF2_bfextuD_IMM_D },
    { _OP_moveb, 0, EA_D, EA_IA, _QF2_moveb_D_IA },
    { _OP_movel, 0, EA_IDAX, EA_IAD, _QF2_movel_IDAX_IAD },
    { _OP_cmp, 0, EA_IMM, EA_IDA, _QF2_cmp_IMM_IDA },
    { _OP_movel, 0, EA_IDA, EA_IA, _QF2_movel_IDA_IA },
    { _OP_scc6, 1, EA_D, EA_NONE, _QF1_scc6_D },
    { _OP_moveaw, 0, EA_IMM, EA_A, _QF2_moveaw_IMM_A },
    { _OP_movew, 0, EA_IAI, EA_D, _QF2_movew_IAI_D },
    { _OP_add, 0, EA_D, EA_IDA, _QF2_add_D_IDA },
    { _OP_movel, 0, EA_D, EA_IXL, _QF2_movel_D_IXL },
    { _OP_movel, 0, EA_D, EA_IDAX, _QF2_movel_D_IDAX },
    { _OP_clr, 1, EA_IA, EA_NONE, _QF1_clr_IA },
    { _OP_movel, 0, EA_IMM, EA_IDA, _QF2_movel_IMM_IDA },
    { _OP_cmpa, 0, EA_IMM, EA_A, _QF2_cmpa_IMM_A },
    { _OP_cas, 0, EA_IMM, EA_IA, _QF2_cas_IMM_IA },
    { _OP_suba, 0, EA_D, EA_A, _QF2_suba_D_A },
    { _OP_tst, 1, EA_IXL, EA_NONE, _QF1_tst_IXL },
    { _OP_cmp, 0, EA_IDAX, EA_D, _QF2_cmp_IDAX_D },
    { _OP_cmp, 0, EA_IAI, EA_IAI, _QF2_cmp_IAI_IAI },
    { _OP_moveaw, 0, EA_IDA, EA_A, _QF2_moveaw_IDA_A },
    { _OP_moveb, 0, EA_IA, EA_IA, _QF2_moveb_IA_IA },
    { _OP_and, 0, EA_IMM, EA_IDA, _QF2_and_IMM_IDA },
    { _OP_add, 0, EA_D, EA_IXL, _QF2_add_D_IXL },
    { _OP_sub, 0, EA_IDA, EA_D, _QF2_sub_IDA_D },
    { _OP_eor, 0, EA_IMM, EA_D, _QF2_eor_IMM_D },
    { _OP_moveb, 0, EA_D, EA_IDA, _QF2_moveb_D_IDA },
    { _OP_adda, 0, EA_IDAX, EA_A, _QF2_adda_IDAX_A },
    { _OP_rte30, 1, EA_NONE, EA_NONE, _QF1_rte30_NONE },
    { _OP_movew, 0, EA_A, EA_IDA, _QF2_movew_A_IDA },
    { _OP_moveal, 0, EA_USP, EA_A, _QF2_moveal_USP_A },
    { _OP_moveal, 0, EA_A, EA_USP, _QF2_moveal_A_USP },
    { _OP_trap, 1, EA_NONE, EA_NONE, _QF1_trap_NONE },
    { _OP_movel, 0, EA_IDAX, EA_IDA, _QF2_movel_IDAX_IDA },
    { _OP_mulsul, 0, EA_IMM, EA_IMM, _QF2_mulsul_IMM_IMM },
    { _OP_movew, 0, EA_D, EA_IA, _QF2_movew_D_IA },
    { _OP_movel, 0, EA_IA, EA_IDA, _QF2_movel_IA_IDA },
    { _OP_suba, 0, EA_A, EA_A, _QF2_suba_A_A },
    { _OP_mulsul, 0, EA_IMM, EA_IDA, _QF2_mulsul_IMM_IDA },
    { _OP_tst, 1, EA_IDAX, EA_NONE, _QF1_tst_IDAX },
    { _OP_moveb, 0, EA_IDA, EA_IAI, _QF2_moveb_IDA_IAI },
    { _OP_jsr, 1, EA_IDP, EA_NONE, _QF1_jsr_IDP },
    { _OP_bftstD, 0, EA_IMM, EA_D, _QF2_bftstD_IMM_D },
    { _OP_adda, 0, EA_IDA, EA_A, _QF2_adda_IDA_A },
    { _OP_add, 0, EA_NONE, EA_IDAX, _QF2_add_NONE_IDAX },
    { _OP_or, 0, EA_IMM, EA_D, _QF2_or_IMM_D },
    { _OP_movew, 0, EA_IDPX, EA_D, _QF2_movew_IDPX_D },
    { _OP_asr, 0, EA_NONE, EA_D, _QF2_asr_NONE_D },
    { _OP_movew, 0, EA_A, EA_D, _QF2_movew_A_D },
    { _OP_add, 0, EA_IA, EA_D, _QF2_add_IA_D },
    { _OP_scc2, 1, EA_D, EA_NONE, _QF1_scc2_D },
    { _OP_adda, 0, EA_IA, EA_A, _QF2_adda_IA_A },
    { _OP_movesr, 0, EA_D, EA_SR, _QF2_movesr_D_SR },
    { _OP_lea, 0, EA_IXW, EA_A, _QF2_lea_IXW_A },
    { _OP_movesr, 0, EA_SR, EA_D, _QF2_movesr_SR_D },
    { _OP_sccB, 1, EA_D, EA_NONE, _QF1_sccB_D },
    { _OP_movew, 0, EA_D, EA_IAI, _QF2_movew_D_IAI },
    { _OP_movew, 0, EA_D, EA_IDAX, _QF2_movew_D_IDAX },
    { _OP_add, 0, EA_D, EA_IA, _QF2_add_D_IA },
    { _OP_dbcc7, 0, EA_D, EA_DBCC, _QF2_dbcc7_D_DBCC },
    { _OP_cmpa, 0, EA_IA, EA_A, _QF2_cmpa_IA_A },
    { _OP_asr, 0, EA_D, EA_D, _QF2_asr_D_D },
    { _OP_movew, 0, EA_D, EA_IDA, _QF2_movew_D_IDA },
    { _OP_moveb, 0, EA_IA, EA_IDA, _QF2_moveb_IA_IDA },
    { _OP_scc7, 1, EA_D, EA_NONE, _QF1_scc7_D },
    { _OP_moveb, 0, EA_IAD, EA_IAD, _QF2_moveb_IAD_IAD },
    { _OP_bfffoD, 0, EA_IMM, EA_D, _QF2_bfffoD_IMM_D },
    { _OP_bfinsD, 0, EA_IMM, EA_D, _QF2_bfinsD_IMM_D },
    { _OP_cmp, 0, EA_IAI, EA_D, _QF2_cmp_IAI_D },
    { _OP_movesr, 0, EA_IMM, EA_SR, _QF2_movesr_IMM_SR },
    { _OP_moveb, 0, EA_IMM, EA_IDA, _QF2_moveb_IMM_IDA },
    { _OP_movel, 0, EA_A, EA_IDAX, _QF2_movel_A_IDAX },
    { _OP_btst, 0, EA_D, EA_D, _QF2_btst_D_D },
    { _OP_or, 0, EA_IDA, EA_D, _QF2_or_IDA_D },
    { _OP_cmp, 0, EA_IMM, EA_IDAX, _QF2_cmp_IMM_IDAX },
    { _OP_pea, 0, EA_IDAX, EA_IAD, _QF2_pea_IDAX_IAD },
    { _OP_sub, 0, EA_D, EA_IDA, _QF2_sub_D_IDA },
    { _OP_clr, 1, EA_IDAX, EA_NONE, _QF1_clr_IDAX },
    { _OP_movel, 0, EA_IA, EA_IA, _QF2_movel_IA_IA },
    { _OP_btst, 0, EA_IMM, EA_IXL, _QF2_btst_IMM_IXL },
    { _OP_sub, 0, EA_NONE, EA_IDA, _QF2_sub_NONE_IDA },
    { _OP_and, 0, EA_IA, EA_D, _QF2_and_IA_D },
    { _OP_and, 0, EA_IDAX, EA_D, _QF2_and_IDAX_D },
    { _OP_cmpa, 0, EA_IDAX, EA_A, _QF2_cmpa_IDAX_A },
    { _OP_cmpa, 0, EA_IAI, EA_A, _QF2_cmpa_IAI_A },
    { _OP_moveaw, 0, EA_D, EA_A, _QF2_moveaw_D_A },
    { _OP_movel, 0, EA_IXL, EA_IAD, _QF2_movel_IXL_IAD },
    { _OP_bfextu, 0, EA_IMM, EA_IDA, _QF2_bfextu_IMM_IDA },
    { _OP_movel, 0, EA_IAI, EA_IDA, _QF2_movel_IAI_IDA },
    { _OP_jmp, 1, EA_IA, EA_NONE, _QF1_jmp_IA },
    { _OP_movel, 0, EA_IDA, EA_IDAX, _QF2_movel_IDA_IDAX },
    { _OP_moveb, 0, EA_IDA, EA_IA, _QF2_moveb_IDA_IA },
    { _OP_pea, 0, EA_IXL, EA_IAD, _QF2_pea_IXL_IAD },
    { _OP_add, 0, EA_IDAX, EA_D, _QF2_add_IDAX_D },
    { _OP_moveb, 0, EA_IMM, EA_IA, _QF2_moveb_IMM_IA },
    { _OP_or, 0, EA_IMM, EA_IDA, _QF2_or_IMM_IDA },
    { _OP_suba, 0, EA_IDA, EA_A, _QF2_suba_IDA_A },
    { _OP_add, 0, EA_NONE, EA_IA, _QF2_add_NONE_IA },
    { _OP_moveaw, 0, EA_IDAX, EA_A, _QF2_moveaw_IDAX_A },
    { _OP_moveb, 0, EA_IAD, EA_D, _QF2_moveb_IAD_D },
    { _OP_add, 0, EA_D, EA_IDAX, _QF2_add_D_IDAX },
    { _OP_mulsul, 0, EA_IMM, EA_IA, _QF2_mulsul_IMM_IA },
    { _OP_movew, 0, EA_A, EA_IDAX, _QF2_movew_A_IDAX },
    { _OP_movew, 0, EA_IAI, EA_IDA, _QF2_movew_IAI_IDA },
    { _OP_or, 0, EA_D, EA_IDA, _QF2_or_D_IDA },
    { _OP_ror, 0, EA_NONE, EA_D, _QF2_ror_NONE_D },
    { _OP_and, 0, EA_IXL, EA_D, _QF2_and_IXL_D },
    { _OP_mulu, 0, EA_D, EA_D, _QF2_mulu_D_D },
    { _OP_or, 0, EA_IDAX, EA_D, _QF2_or_IDAX_D },
    { _OP_rol, 0, EA_D, EA_D, _QF2_rol_D_D },
    { _OP_movew, 0, EA_IMM, EA_IDA, _QF2_movew_IMM_IDA },
    { _OP_bfins, 0, EA_IMM, EA_IDA, _QF2_bfins_IMM_IDA },
    { _OP_rol, 0, EA_NONE, EA_D, _QF2_rol_NONE_D },
    { _OP_lea, 0, EA_IDP, EA_A, _QF2_lea_IDP_A },
    { _OP_adda, 0, EA_A, EA_A, _QF2_adda_A_A },
    { _OP_scc1, 1, EA_IDA, EA_NONE, _QF1_scc1_IDA },
    { _OP_movel, 0, EA_IDA, EA_IAI, _QF2_movel_IDA_IAI },
    { _OP_bset, 0, EA_IMM, EA_D, _QF2_bset_IMM_D },
    { _OP_add, 0, EA_NONE, EA_IXL, _QF2_add_NONE_IXL },
    { _OP_divsul, 0, EA_IMM, EA_D, _QF2_divsul_IMM_D },
    { _OP_movel, 0, EA_IAI, EA_IA, _QF2_movel_IAI_IA },
    { _OP_add, 0, EA_IAI, EA_D, _QF2_add_IAI_D },
    { _OP_movew, 0, EA_IDA, EA_IDA, _QF2_movew_IDA_IDA },
    { _OP_rtd, 1, EA_IMM, EA_NONE, _QF1_rtd_IMM },
    { _OP_movew, 0, EA_IDAX, EA_IDA, _QF2_movew_IDAX_IDA },
    { _OP_and, 0, EA_D, EA_IDA, _QF2_and_D_IDA },
    { _OP_sub, 0, EA_IA, EA_D, _QF2_sub_IA_D },
    { _OP_movecnc, 1, EA_IMM, EA_NONE, _QF1_movecnc_IMM },
    { _OP_bftst, 0, EA_IMM, EA_IDAX, _QF2_bftst_IMM_IDAX },
    { _OP_movel, 0, EA_IMM, EA_IA, _QF2_movel_IMM_IA },
    { _OP_moveb, 0, EA_IAI, EA_IDA, _QF2_moveb_IAI_IDA },
    { _OP_sub, 0, EA_NONE, EA_IA, _QF2_sub_NONE_IA },
    { _OP_movel, 0, EA_IMM, EA_IAD, _QF2_movel_IMM_IAD },
    { _OP_movel, 0, EA_A, EA_IAI, _QF2_movel_A_IAI },
    { _OP_ror, 0, EA_D, EA_D, _QF2_ror_D_D },
    { _OP_moveb, 0, EA_D, EA_IDAX, _QF2_moveb_D_IDAX },
    { _OP_ext, 1, EA_D, EA_NONE, _QF1_ext_D },
    { _OP_negx, 1, EA_D, EA_NONE, _QF1_negx_D },
    { _OP_pea, 0, EA_IDP, EA_IAD, _QF2_pea_IDP_IAD },
    { _OP_pea, 0, EA_IA, EA_IAD, _QF2_pea_IA_IAD },
    { _OP_jsr, 1, EA_IDAX, EA_NONE, _QF1_jsr_IDAX },
    { _OP_moveb, 0, EA_IAI, EA_IA, _QF2_moveb_IAI_IA },
    { _OP_movel, 0, EA_IA, EA_IAI, _QF2_movel_IA_IAI },
    { _OP_movew, 0, EA_IAD, EA_IAD, _QF2_movew_IAD_IAD },
    { _OP_bclr, 0, EA_IMM, EA_D, _QF2_bclr_IMM_D },
    { _OP_movel, 0, EA_IDAX, EA_IA, _QF2_movel_IDAX_IA },
    { _OP_moveal, 0, EA_IAD, EA_A, _QF2_moveal_IAD_A },
    { _OP_movel, 0, EA_A, EA_IXL, _QF2_movel_A_IXL },
    { _OP_roxr, 0, EA_NONE, EA_D, _QF2_roxr_NONE_D },
    { _OP_scc0, 1, EA_IDA, EA_NONE, _QF1_scc0_IDA },
    { _OP_scc3, 1, EA_D, EA_NONE, _QF1_scc3_D },
};
const int qf_count = (int)(sizeof(qf_tab) / sizeof(qf_tab[0]));
