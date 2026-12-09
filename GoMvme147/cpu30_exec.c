//
//  cpu30_exec.c
//  Mvme147
//
//  68030 execution: Cpu30_RunFor loop with the instruction inlined (doOp30),
//  interrupts, STOP, trace, statistics (PROFILE_OPS), reset.
//  (extracted from mc68030.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 11/02/2021. & Claude
//

#include "cpu30_int.h"
#include "mmu30.h"
#include "debugger.h"

static char __buf[512] __attribute__((unused));   // disassembly for messages

static void patchRom(bool ok) {

}

void Cpu30_Reset(void) {
    fprintf(stderr, "68030 reset\n");
    cpu->ope = &__ops[0];                   // pointers always valid (exception frames, debug)
    cpu->opf = &__opsf_0[0];
    cpu->opp = &__opsp_0[0];
    // RESET: E = 0 in TC, TT0 and TT1 BEFORE reading the reset vectors
    // (otherwise an old active TC would translate 0xFF800000 after a reboot); ATC flushed.
    cpu->TC.l = 0;
    cpu->TT0.l = 0;
    cpu->TT1.l = 0;
    Mmu30_AtcFlushAll();                       // also flushes the page cache

    cpu->R[0].l  = 0x00000000;      // D0
    cpu->R[1].l  = 0x00000000;
    cpu->R[2].l  = 0x00000000;
    cpu->R[3].l  = 0x00000000;
    cpu->R[4].l  = 0x00000000;
    cpu->R[5].l  = 0x00000000;
    cpu->R[6].l  = 0x00000000;
    cpu->R[7].l  = 0x00000000;
    cpu->R[8].l  = 0x00000000;
    cpu->R[9].l  = 0x00000000;
    cpu->R[10].l = 0x00000000;
    cpu->R[11].l = 0x00000000;
    cpu->R[12].l = 0x00000000;
    cpu->R[13].l = 0x00000000;
    cpu->R[14].l = 0x00000000;
    cpu->R[15].l = 0x00000000;      // A7
    cpu->R[16].l = 0x00000000;      // USP
    cpu->R[17].l = 0x00000000;      // ISP
    cpu->R[18].l = 0x00000000;      // SSP/MSP
    
    cpu->VBR = 0x00000000;          // 68010
    cpu->SFC = 0x0;                 // 68010
    cpu->DFC = 0x0;                 // 68010
    cpu->CAAR = 0x00000000;         // 68020 & 30
    cpu->CACR = 0x00000000;         // 68020 & 30

    cpu->pageSize = 0x01000000;
    cpu->pageMask = 0x00FFFFFF;


    cpu->SRmask = 0xF71F;
    cpu->SR.sr = 0x2700;            // ISP & MASK 7
    cpu->SSP = 1;
    cpu->CACRmaskR = 0x00003313;
    cpu->CACRmaskW = 0x00003F1F;

    doSSP30();
    cpu->state = EXCEPTION;
    cpu->lastVector = 0;
    
    get30((BYTE *) &cpu->PC, 0xFF800004, 4);
    get30((BYTE *) &cpu->R[15].l, 0xFF800000, 4);
    
    cpu->newI210 = 0;
    cpu->I210 = 0;
    cpu->reset = 0;

    cpu->TC.l = 0;
    cpu->TT0.l = 0;
    cpu->TT0_e = false;
    cpu->TT1.l = 0;
    cpu->TT1_e = false;

    if (System.is68881) {
        Fpu_Reset();
    }
    fprintf(stderr, "  ->PC: %08X SSP: %08X\n", cpu->PC, cpu->R[15].l);
    patchRom(true);
}


#define EXC30(s) do { exception30(s); goto finished; } while (0)

// one instruction; inlined in the Cpu30_RunFor loop (no call/return per instruction any more)
// #define PROFILE_OPS         // uncomment to count executed instructions per opcode:
                            // file MVME_OPSTATS (default OPSTATS_FILE_DEFAULT, build_options.h) written at exit
#ifdef PROFILE_OPS
static uint64_t __opcount[65536];
static void opstats_dump(void) {
    const char *path = getenv("MVME_OPSTATS");
    char xpath[1024];
    FILE *f = fopen(expandPathOr(path ? path : OPSTATS_FILE_DEFAULT, xpath), "w");
    if (f == NULL) return;
    for (int i = 0; i < 65536; i++)
        if (__opcount[i]) fprintf(f, "%04X %llu\n", i, (unsigned long long) __opcount[i]);
    fclose(f);
}
static void opstats_init(void) {             // called once (Cpu30_RunFor): written at exit
    static bool done = false;
    if (!done) { done = true; atexit(opstats_dump); }
}
#endif

// #define PROFILE_POLL        // uncomment to find TST.B d16(An) wait loops (4A28-4A2F):
                            // most frequent (PC, address read) pairs, file MVME_POLLSTATS (default POLLSTATS_FILE_DEFAULT)
#ifdef PROFILE_POLL
#define POLL_N 1024
typedef struct { DWORD pc, la, pa; WORD sr; uint64_t n, bit7; BYTE last; } PollEntry;
static PollEntry __poll[POLL_N];
static int __poll_lost;
static int poll_cmp(const void *a, const void *b) {
    const PollEntry *x = a, *y = b;
    return (x->n < y->n) ? 1 : (x->n > y->n) ? -1 : 0;
}
static void pollstats_dump(void) {
    const char *path = getenv("MVME_POLLSTATS");
    char xpath[1024];
    FILE *f = fopen(expandPathOr(path ? path : POLLSTATS_FILE_DEFAULT, xpath), "w");
    if (f == NULL) return;
    qsort(__poll, POLL_N, sizeof(PollEntry), poll_cmp);
    fprintf(f, "# PC       adr.log  adr.phys SR   exécutions  bit7=1     dernière valeur\n");
    for (int i = 0; i < POLL_N && __poll[i].n; i++)
        fprintf(f, "%08X %08X %08X %04X %12llu %12llu %02X\n", __poll[i].pc, __poll[i].la, __poll[i].pa, __poll[i].sr,
                (unsigned long long) __poll[i].n, (unsigned long long) __poll[i].bit7, __poll[i].last);
    if (__poll_lost) fprintf(f, "# %d entrées perdues (table pleine)\n", __poll_lost);
    fclose(f);
}
static __attribute__((noinline)) void poll_record(void) {
    static bool done = false;
    if (!done) { done = true; atexit(pollstats_dump); }
    DWORD pc = cpu->savedPC, la = cpu->s.addr.l;
    unsigned h = ((pc * 2654435761u) ^ (la * 40503u)) & (POLL_N - 1);
    for (int k = 0; k < POLL_N; k++, h = (h + 1) & (POLL_N - 1)) {
        PollEntry *e = &__poll[h];
        if (e->n == 0) {                            // new entry: physical address (no side effects)
            BYTE bus = System.bus;
            e->pc = pc; e->la = la; e->sr = cpu->SR.sr;
            e->pa = Mmu30_FindTranslate(cpu->SR.S ? 5 : 1, la, false);
            System.bus = bus;
        } else if ((e->pc != pc) || (e->la != la)) continue;
        e->n++;
        e->last = cpu->s.data.b[0];
        if (e->last & 0x80) e->bit7++;
        return;
    }
    __poll_lost++;
}
#endif

//#define PROFILE_DOOP        // uncomment to profile: doOp30 out of line, annotated source view
#ifdef PROFILE_DOOP
static __attribute__((noinline)) int doOp30(void) {
#else
static inline __attribute__((always_inline)) int doOp30(void) {
#endif
    WORD traceP;
    System.dcycles = 0;
    if (__builtin_expect(cpu->state == HALT, 0)) {       // Can not restart
        System.dcycles += 4000;         // elapse some cycles
        goto ending;
    }
    
#ifdef DEBUG_INS
    memcpy((void *)(&svg[svg_ix]), (const void*)(&System.Cpu), sizeof(MC680x0));
    svg_ix++;
//    if (svg_wait > 0) {
//        svg_wait--;
//        if (svg_wait == 0) {
//            dump_mem_system();
//        }
//    }
#endif
    
    cpu->savedPC = cpu->PC;
    const WORD sr = cpu->SR.sr;                             // SR before the instruction, read only once
    cpu->savedSR = sr;                                      // (nothing changes it before the op is called)
    
    // Io_Interrupt() only rescans the sources if irq_dirty, and rereads the serial vector if
    // the selected source is the SCC; otherwise it returns irq_il as is: same result without the call
    if (System.Io.irq_dirty || (System.Io.irq_src == IO_INT_SERIAL))
        cpu->newI210 = Io_Interrupt();
    else
        cpu->newI210 = System.Io.irq_il;
    
    // level unchanged and not above the mask: neither of the two tests below can succeed
    if (__builtin_expect((cpu->newI210 != cpu->I210) || (cpu->newI210 > ((sr >> 8) & 7)), 0)) {   // MASK
    if ((cpu->I210 < 7) && (cpu->newI210 == 7)) {    // got a level 7 interrupt
        cpu->I210 = cpu->newI210;
        cpu->vector = 24+7;
//        if (debugFd) {
//            fprintf(debugFd, "Interrupt I210 : %d\n", cpu->I210);
//        }
        EXC30(true);
    }
    cpu->I210 = cpu->newI210;
    if (cpu->I210 > cpu->SR.MASK) {                 // got an interrupt
//        if (debugFd) {
//            fprintf(debugFd, "Interrupt I210 : %d\n", cpu->I210);
//        }
        cpu->vector = 24 + cpu->I210;
        EXC30(true);
    }
    }
    
    if (cpu->state == STOP) {       // can restart
        // The WD33C93 advances one step per "instruction" (Scsi_DoTimer on each
        // pass). During a SCSI command, a STOP must count as an ordinary
        // instruction, otherwise each DMA byte costs 1200 cycles.
        System.dcycles += System.Io.Scsi.active ? 8 : 1200;
        goto ending;
    }
        
    traceP = sr >> 14;
    cpu->state = NORMAL;
    System.bus = BUS_OK;

//        cpu->desassOk = 1;
//    }
        
#ifdef HACK_ZSC_HALF_ATTACHED
//    if (cpu->PC == 0x00009D58) {                       // zsc_intr_hard for NETBSD11.1 TAPE
      if (cpu->SR.S && (cpu->PC == 0x00009D58 || cpu->PC == 0x0000A010)) {                       // zsc_intr_hard for NETBSD11.1 GENERIC
//        fprintf(stderr, "HACK: zsc_intr_hard try ...\n");
        int sb = System.bus;
        DWORD sp  = cpu->R[15].l;                        // A7 (SSP here)
        DWORD psp = Mmu30_FindTranslate(5, sp, false);
        
        DWORD arg;
        ReadMEM30NOMMU((BYTE *)&arg, psp + 4, 4);                   // struct zsc_softc *
        DWORD pcs = Mmu30_FindTranslate(5, arg + 8, false);
        DWORD cs1;
        ReadMEM30NOMMU((BYTE *)&cs1, pcs, 4);
        if (pcs != 0xFFFFFFFF && cs1 == 0) {   // zsc_cs[1] == NULL
            cpu->R[0].l  = 0;                            // D0 = 0: nothing handled
            ReadMEM30NOMMU((BYTE *)&cpu->PC, psp, 4);                    // RTS
            cpu->R[15].l = sp + 4;
            fprintf(stderr, "HACK: zsc_intr_hard(%08X) ignore (cs1 NULL)\n", arg);
        }
        System.bus = sb;
    }
#endif
    
    const WORD opw = fetch30op();                           // read opcode (also in lastOp)
#ifdef PROFILE_OPS
    __opcount[opw]++;
#endif
    
#ifdef DEBUG_TRANSLATE
#ifdef DEBUG_AFTER
    if (System.bus != BUS_OK) {     // failed fetch
        BYTE ix = svg_ix-2;
        Cpu30_Disassemble(svg[ix].PC, svg[ix].fc, __buf, true);
        fprintf(stderr, "after %08X(%04X) %s for %08X\n", svg[ix].PC, svg[ix].SR.sr, __buf, cpu->savedPC);
        if (debugFd) {
            fprintf(debugFd, " translate failed after %08X(%04X) %s for %08X\n", svg[ix].PC, svg[ix].SR.sr, __buf, cpu->savedPC);
        }
/*        if (cpu->savedPC == 0x047FFE) {
            if (cpu->desassOk) {
                cpu->desassOk = false;
                if (debugFd != NULL) {
                    fclose(debugFd);
                    debugFd = NULL;
                    fprintf(stderr, "closed\n");
                }
            } else {
                cpu->desassOk = true;
            }
        } */
    }
#endif
    __translate_failed = false;
#endif
    if (System.bus != BUS_OK) EXC30(true);
    if (__builtin_expect(cpu->desassOk, 0)) desass30();

    const OP *const o = &__ops[opw];                        // get integer op struct (read-only, no copy)
    cpu->ope = o;
    // instruction state: same initial values as the old table copy
    cpu->s.addr.l = 0;
    cpu->s.data2.l = 0;
    cpu->s.data.sl = (SDWORD) o->imm;            // opcode constant, if any
    cpu->d.addr.l = 0;
    cpu->d.data2.l = 0;
    cpu->d.data.l = 0;                                  // ead.imm is always 0 (checked over the whole table)
    memset(&cpu->result, 0, sizeof(cpu->fresult));      // result, result2 (and fresult)
    cpu->vector = o->vector;
    cpu->wead = o->wead;
    // savedR: only the registers of the two EAs are read back (format 11 frame, Fpu_fscc, Fpu_save),
    // plus the USP from before the instruction (format 11 frame) stored in savedR[16]
    // (reg may also carry a constant, e.g. 6-bit FBcc condition: & 15 keeps the index inside R)
    cpu->savedR[o->eas.reg & 15].l = cpu->R[o->eas.reg & 15].l;
    cpu->savedR[o->ead.reg & 15].l = cpu->R[o->ead.reg & 15].l;
    cpu->savedR[16].l = (sr & 0x2000) ? cpu->R[16].l : cpu->R[15].l;   // S

    if ((cpu->vector == 8) && (sr & 0x2000)) {              // S
        cpu->vector = 0;                                // take care of supervisor violations
    } else if (cpu->vector != 0) {
        cpu->PC -= 2;                                       // at start of op so adjust PC
        EXC30(true);
    }
#ifdef DEBUG_881
    if (((cpu->lastOp & 0xFE00) == 0xF200)) {  // FPU op
        cpu->desassOne = 2;
    }
#endif
    System.dcycles += (SDWORD) o->cycles;                              // all ok, add some cycles ;)
/*
    if (cpu->desassOne > 0) {
        Cpu30_Disassemble(cpu->savedPC, cpu->fc, __buf, true);
        fprintf(stderr, "%08X(%04X) %s\n", cpu->PC, cpu->SR.sr, __buf);
        cpu->desassOne--;
    }
*/
    o->op(o);                                               // all instructions use the fast format
    if (System.bus != BUS_OK) EXC30(false);                 // (cpu->excPre: before the start, see exception30)
    if (cpu->vector != 0) EXC30(false);                     // perhaps an operr on a .P write ?
#ifdef PROFILE_POLL
    if ((opw & 0xFFF8) == 0x4A28) poll_record();           // TST.B d16(An)
#endif
    if (__builtin_expect(traceP != 0, 0) && ((cpu->SR.sr >> 14) == traceP)) {
        cpu->vector = 9;                            // trace exception, TODO when flow change ...
        if (debugFd) {
            fprintf(debugFd, "  seen a Trace vector ... %d\n", cpu->SR.sr >> 14);
        }
        fprintf(stderr, "seen a Trace vector ... %d\n", cpu->SR.sr >> 14);
#ifdef DEBUG_INS
        svg_wait = 16;      // wait a bit before dumping
#endif
        EXC30(false);
    }
finished:
    if (__builtin_expect((cpu->desassOne > 0) || (cpu->state >= STOP), 0)) finish30();
ending:
/*    {
    DWORD delta = System.dcycles - startTime;
        if (delta > 5000) {
            Cpu30_Disassemble(cpu->savedPC, cpu->fc, __buf, true);
            fprintf(stderr, "%08X %s : %d\n", cpu->savedPC,  __buf, delta);
        }
    } */
//    System.dcycles++;
    
    System.cycles += System.dcycles; // - startTime;
    return System.dcycles;
}

int Cpu30_DoOp(void) {
    return doOp30();
}

#ifdef TRACE_HASH
void trace_hash_step(void);                     // system.c
#endif

// emulation loop (moved from system.c to inline doOp30; body unchanged)
void Cpu30_RunFor(int64_t cycles) {
    IO      *io  = &System.Io;
    PCC     *pcc = &io->Pcc;
    AM7990  *ln  = &io->Lance;
    SCSI    *sc  = &io->Scsi;
    uint64_t n   = 0;

    uint64_t st  = 0;
#ifdef PROFILE_OPS
    opstats_init();
#endif

    while (cycles >= 0) {
        int dcycles = doOp30();
        n++;
#ifdef TRACE_HASH
        trace_hash_step();
#endif
        if (System.Cpu.state == STOP)
            st += dcycles;                      // processor stopped: waiting for an interrupt
        cycles -= dcycles;

        pcc->tcycles += dcycles;
        if (pcc->tcycles >= pcc->cycles160k) {
            Pcc_DoTimers(0);                    // cycles already added to tcycles
        }

        ln->acc += dcycles;
        if (ln->acc >= ln->budget) {
            Lance_DoTimers();
        }

        io->Serials_cycles -= dcycles;
        if (io->Serials_cycles < 0) {
            Serials_Do();
            io->Serials_cycles += 1000;
        }

        if (sc->active) {
            Scsi_DoTimer();
        }
    }
    System.instructions += n;
    System.stop_cycles += st;
}

// debug variant of the emulation loop (debugger.c): same body, plus Dbg_BeforeOp / Dbg_AfterOp
// around each instruction (breakpoints, trace count, stop request). Used only while the
// debugger traces or has breakpoints; Cpu30_RunFor itself is unchanged. Returns early when
// the debugger stops, after the peripherals have been served for the last instruction.
void Cpu30_RunForDebug(int64_t cycles) {
    IO      *io  = &System.Io;
    PCC     *pcc = &io->Pcc;
    AM7990  *ln  = &io->Lance;
    SCSI    *sc  = &io->Scsi;
    uint64_t n   = 0;

    uint64_t st  = 0;
#ifdef PROFILE_OPS
    opstats_init();
#endif

    while (cycles >= 0) {
        if (Dbg_BeforeOp())
            break;
        bool was_stopped = (System.Cpu.state == STOP);
        int dcycles = doOp30();
        n++;
#ifdef TRACE_HASH
        trace_hash_step();
#endif
        if (System.Cpu.state == STOP)
            st += dcycles;                      // processor stopped: waiting for an interrupt
        cycles -= dcycles;

        pcc->tcycles += dcycles;
        if (pcc->tcycles >= pcc->cycles160k) {
            Pcc_DoTimers(0);                    // cycles already added to tcycles
        }

        ln->acc += dcycles;
        if (ln->acc >= ln->budget) {
            Lance_DoTimers();
        }

        io->Serials_cycles -= dcycles;
        if (io->Serials_cycles < 0) {
            Serials_Do();
            io->Serials_cycles += 1000;
        }

        if (sc->active) {
            Scsi_DoTimer();
        }

        if (Dbg_AfterOp(was_stopped))
            break;
    }
    System.instructions += n;
    System.stop_cycles += st;
}
