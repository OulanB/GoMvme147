//
//  cpu30_mt.c
//  Mvme147
//
//  s98: second copy of the 68030 / 68882 / MMU core, used when each CPU has its own host thread
//  (SMP_THREADS 1 and NCPU > 1, see smp.c). The sources are those of the normal core, compiled
//  with CPU30_MT: ordered memory accesses, atomic TAS / CAS / CAS2 and U / M updates, I/O lock.
//  The normal core does not change: with one CPU, or with the CPUs in turn, nothing here is used.
//
//  Every external name of the core gets the suffix _mt (list below: a new external function or
//  table of these files must be added, otherwise the link fails with a duplicate symbol).
//

#include "build_options.h"

#ifndef TRACE_HASH                              // traces: CPUs in turn only

#define CPU30_MT

#define Cpu30_DoOp               Cpu30_DoOp_mt
#define Cpu30_InitOps            Cpu30_InitOps_mt
#define Cpu30_Reset              Cpu30_Reset_mt
#define Cpu30_RunFor             Cpu30_RunFor_mt
#define Cpu30_RunForDebug        Cpu30_RunForDebug_mt
#define Cpu30_RunSecondary       Cpu30_RunSecondary_mt
#define Cpu30_UpdateSSP          Cpu30_UpdateSSP_mt
#define Fpu_DecodeOp0            Fpu_DecodeOp0_mt
#define Fpu_Reset                Fpu_Reset_mt
#define Fpu_SaveFormatWord       Fpu_SaveFormatWord_mt
#define Fpu_bcc16                Fpu_bcc16_mt
#define Fpu_bcc32                Fpu_bcc32_mt
#define Fpu_fdbcc                Fpu_fdbcc_mt
#define Fpu_fscc                 Fpu_fscc_mt
#define Fpu_read_ea              Fpu_read_ea_mt
#define Fpu_restore              Fpu_restore_mt
#define Fpu_save                 Fpu_save_mt
#define Fpu_trapcc               Fpu_trapcc_mt
#define Fpu_trapccl              Fpu_trapccl_mt
#define Fpu_trapccw              Fpu_trapccw_mt
#define Fpu_write_ea             Fpu_write_ea_mt
#define Mem30_CacheFlush         Mem30_CacheFlush_mt
#define Mem30_RmwPtr             Mem30_RmwPtr_mt
#define Mem30_WatchUpdate        Mem30_WatchUpdate_mt
#define Mmu30_AtcFlush           Mmu30_AtcFlush_mt
#define Mmu30_AtcFlushAll        Mmu30_AtcFlushAll_mt
#define Mmu30_DebugAtc           Mmu30_DebugAtc_mt
#define Mmu30_DebugWalk          Mmu30_DebugWalk_mt
#define Mmu30_DecodeFc           Mmu30_DecodeFc_mt
#define Mmu30_DecodeOp0          Mmu30_DecodeOp0_mt
#define Mmu30_FindTranslate      Mmu30_FindTranslate_mt
#define Mmu30_Load               Mmu30_Load_mt
#define Mmu30_ReadReg            Mmu30_ReadReg_mt
#define Mmu30_Test               Mmu30_Test_mt
#define Mmu30_Translate          Mmu30_Translate_mt
#define Mmu30_WriteReg           Mmu30_WriteReg_mt
#define ReadMEM30                ReadMEM30_mt
#define ReadMEM30NOMMU           ReadMEM30NOMMU_mt
#define WriteMEM30               WriteMEM30_mt
#define WriteMEM30NOMMU          WriteMEM30NOMMU_mt
#define _OP_abcd                 _OP_abcd_mt
#define _OP_add                  _OP_add_mt
#define _OP_adda                 _OP_adda_mt
#define _OP_addx                 _OP_addx_mt
#define _OP_and                  _OP_and_mt
#define _OP_andicr               _OP_andicr_mt
#define _OP_andisr               _OP_andisr_mt
#define _OP_asl                  _OP_asl_mt
#define _OP_aslm                 _OP_aslm_mt
#define _OP_asr                  _OP_asr_mt
#define _OP_asrm                 _OP_asrm_mt
#define _OP_bcc0                 _OP_bcc0_mt
#define _OP_bcc1                 _OP_bcc1_mt
#define _OP_bchg                 _OP_bchg_mt
#define _OP_bclr                 _OP_bclr_mt
#define _OP_bfchg                _OP_bfchg_mt
#define _OP_bfchgD               _OP_bfchgD_mt
#define _OP_bfclr                _OP_bfclr_mt
#define _OP_bfclrD               _OP_bfclrD_mt
#define _OP_bfexts               _OP_bfexts_mt
#define _OP_bfextsD              _OP_bfextsD_mt
#define _OP_bfextu               _OP_bfextu_mt
#define _OP_bfextuD              _OP_bfextuD_mt
#define _OP_bfffo                _OP_bfffo_mt
#define _OP_bfffoD               _OP_bfffoD_mt
#define _OP_bfins                _OP_bfins_mt
#define _OP_bfinsD               _OP_bfinsD_mt
#define _OP_bfset                _OP_bfset_mt
#define _OP_bfsetD               _OP_bfsetD_mt
#define _OP_bftst                _OP_bftst_mt
#define _OP_bftstD               _OP_bftstD_mt
#define _OP_bset                 _OP_bset_mt
#define _OP_btst                 _OP_btst_mt
#define _OP_cas                  _OP_cas_mt
#define _OP_cas2                 _OP_cas2_mt
#define _OP_chkl                 _OP_chkl_mt
#define _OP_chkw                 _OP_chkw_mt
#define _OP_clr                  _OP_clr_mt
#define _OP_cmp                  _OP_cmp_mt
#define _OP_cmp2                 _OP_cmp2_mt
#define _OP_cmpa                 _OP_cmpa_mt
#define _OP_dbcc0                _OP_dbcc0_mt
#define _OP_dbcc1                _OP_dbcc1_mt
#define _OP_dbcc2                _OP_dbcc2_mt
#define _OP_dbcc3                _OP_dbcc3_mt
#define _OP_dbcc4                _OP_dbcc4_mt
#define _OP_dbcc5                _OP_dbcc5_mt
#define _OP_dbcc6                _OP_dbcc6_mt
#define _OP_dbcc7                _OP_dbcc7_mt
#define _OP_dbcc8                _OP_dbcc8_mt
#define _OP_dbcc9                _OP_dbcc9_mt
#define _OP_dbccA                _OP_dbccA_mt
#define _OP_dbccB                _OP_dbccB_mt
#define _OP_dbccC                _OP_dbccC_mt
#define _OP_dbccD                _OP_dbccD_mt
#define _OP_dbccE                _OP_dbccE_mt
#define _OP_dbccF                _OP_dbccF_mt
#define _OP_divs                 _OP_divs_mt
#define _OP_divsul               _OP_divsul_mt
#define _OP_divu                 _OP_divu_mt
#define _OP_eor                  _OP_eor_mt
#define _OP_eoricr               _OP_eoricr_mt
#define _OP_eorisr               _OP_eorisr_mt
#define _OP_exgaa                _OP_exgaa_mt
#define _OP_exgad                _OP_exgad_mt
#define _OP_exgdd                _OP_exgdd_mt
#define _OP_ext                  _OP_ext_mt
#define _OP_extb                 _OP_extb_mt
#define _OP_jmp                  _OP_jmp_mt
#define _OP_jsr                  _OP_jsr_mt
#define _OP_lea                  _OP_lea_mt
#define _OP_link                 _OP_link_mt
#define _OP_lsl                  _OP_lsl_mt
#define _OP_lslm                 _OP_lslm_mt
#define _OP_lsr                  _OP_lsr_mt
#define _OP_lsrm                 _OP_lsrm_mt
#define _OP_moveal               _OP_moveal_mt
#define _OP_moveaw               _OP_moveaw_mt
#define _OP_moveb                _OP_moveb_mt
#define _OP_moveccn              _OP_moveccn_mt
#define _OP_moveccr              _OP_moveccr_mt
#define _OP_movecnc              _OP_movecnc_mt
#define _OP_movel                _OP_movel_mt
#define _OP_movemeal             _OP_movemeal_mt
#define _OP_movemlea             _OP_movemlea_mt
#define _OP_movep_1              _OP_movep_1_mt
#define _OP_movep_2              _OP_movep_2_mt
#define _OP_moves30              _OP_moves30_mt
#define _OP_movesr               _OP_movesr_mt
#define _OP_movew                _OP_movew_mt
#define _OP_muls                 _OP_muls_mt
#define _OP_mulsul               _OP_mulsul_mt
#define _OP_mulu                 _OP_mulu_mt
#define _OP_nbcd                 _OP_nbcd_mt
#define _OP_neg                  _OP_neg_mt
#define _OP_negx                 _OP_negx_mt
#define _OP_nil                  _OP_nil_mt
#define _OP_nop                  _OP_nop_mt
#define _OP_not                  _OP_not_mt
#define _OP_or                   _OP_or_mt
#define _OP_oricr                _OP_oricr_mt
#define _OP_orisr                _OP_orisr_mt
#define _OP_pack                 _OP_pack_mt
#define _OP_pea                  _OP_pea_mt
#define _OP_reset                _OP_reset_mt
#define _OP_rol                  _OP_rol_mt
#define _OP_rolm                 _OP_rolm_mt
#define _OP_ror                  _OP_ror_mt
#define _OP_rorm                 _OP_rorm_mt
#define _OP_roxl                 _OP_roxl_mt
#define _OP_roxlm                _OP_roxlm_mt
#define _OP_roxr                 _OP_roxr_mt
#define _OP_roxrm                _OP_roxrm_mt
#define _OP_rtd                  _OP_rtd_mt
#define _OP_rte30                _OP_rte30_mt
#define _OP_rtr                  _OP_rtr_mt
#define _OP_rts                  _OP_rts_mt
#define _OP_sbcd                 _OP_sbcd_mt
#define _OP_scc0                 _OP_scc0_mt
#define _OP_scc1                 _OP_scc1_mt
#define _OP_scc2                 _OP_scc2_mt
#define _OP_scc3                 _OP_scc3_mt
#define _OP_scc4                 _OP_scc4_mt
#define _OP_scc5                 _OP_scc5_mt
#define _OP_scc6                 _OP_scc6_mt
#define _OP_scc7                 _OP_scc7_mt
#define _OP_scc8                 _OP_scc8_mt
#define _OP_scc9                 _OP_scc9_mt
#define _OP_sccA                 _OP_sccA_mt
#define _OP_sccB                 _OP_sccB_mt
#define _OP_sccC                 _OP_sccC_mt
#define _OP_sccD                 _OP_sccD_mt
#define _OP_sccE                 _OP_sccE_mt
#define _OP_sccF                 _OP_sccF_mt
#define _OP_stop30               _OP_stop30_mt
#define _OP_sub                  _OP_sub_mt
#define _OP_suba                 _OP_suba_mt
#define _OP_subx                 _OP_subx_mt
#define _OP_swap                 _OP_swap_mt
#define _OP_tas                  _OP_tas_mt
#define _OP_trap                 _OP_trap_mt
#define _OP_trapcc0              _OP_trapcc0_mt
#define _OP_trapcc1              _OP_trapcc1_mt
#define _OP_trapcc2              _OP_trapcc2_mt
#define _OP_trapcc3              _OP_trapcc3_mt
#define _OP_trapcc4              _OP_trapcc4_mt
#define _OP_trapcc5              _OP_trapcc5_mt
#define _OP_trapcc6              _OP_trapcc6_mt
#define _OP_trapcc7              _OP_trapcc7_mt
#define _OP_trapcc8              _OP_trapcc8_mt
#define _OP_trapcc9              _OP_trapcc9_mt
#define _OP_trapccA              _OP_trapccA_mt
#define _OP_trapccB              _OP_trapccB_mt
#define _OP_trapccC              _OP_trapccC_mt
#define _OP_trapccD              _OP_trapccD_mt
#define _OP_trapccE              _OP_trapccE_mt
#define _OP_trapccF              _OP_trapccF_mt
#define _OP_trapv                _OP_trapv_mt
#define _OP_tst                  _OP_tst_mt
#define _OP_unlk                 _OP_unlk_mt
#define _OP_unpk                 _OP_unpk_mt
#define _QOP_bcc2                _QOP_bcc2_mt
#define _QOP_bcc3                _QOP_bcc3_mt
#define _QOP_bcc4                _QOP_bcc4_mt
#define _QOP_bcc5                _QOP_bcc5_mt
#define _QOP_bcc6                _QOP_bcc6_mt
#define _QOP_bcc7                _QOP_bcc7_mt
#define _QOP_bcc8                _QOP_bcc8_mt
#define _QOP_bcc9                _QOP_bcc9_mt
#define _QOP_bccA                _QOP_bccA_mt
#define _QOP_bccB                _QOP_bccB_mt
#define _QOP_bccC                _QOP_bccC_mt
#define _QOP_bccD                _QOP_bccD_mt
#define _QOP_bccE                _QOP_bccE_mt
#define _QOP_bccF                _QOP_bccF_mt
#define _QOP_bra                 _QOP_bra_mt
#define _QOP_bsr                 _QOP_bsr_mt
#define _QOP_fpu0                _QOP_fpu0_mt
#define _QOP_moveq               _QOP_moveq_mt
#define _QOP_pmmu0               _QOP_pmmu0_mt
#define __ops                    __ops_mt
#define __opsf_0                 __opsf_0_mt
#define __opsp_0                 __opsp_0_mt
#define doEa30                   doEa30_mt
#define ea30_bad_write           ea30_bad_write_mt
#define exception30              exception30_mt
#define fetchOp30                fetchOp30_mt
#define getData30                getData30_mt
#define putData30                putData30_mt
#define qf_tab                   qf_tab_mt
#define qf_count                 qf_count_mt
#define qg1_tab                  qg1_tab_mt
#define qg2_tab                  qg2_tab_mt
#define writeEa30                writeEa30_mt

#include "cpu30_int.h"
#include "bus.c"
#include "mem30.c"
#include "mmu30.c"
#include "ea30.c"
#include "cpu30_exc.c"
#undef PUSHW                                    // cpu30_ops.c has its own
#undef PUSHL
#undef POPW
#undef POPL
#include "cpu30_ops.c"
#include "mmu30_ops.c"
#include "fpu881.c"
#include "cpu30_decode.c"
#include "cpu30_exec.c"

#endif
