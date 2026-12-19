//
//  cpu30_exc.c
//  Mvme147
//
//  68030 exceptions: vector handling and frame building
//  (formats 0, 2, 9, 10, 11), and system instructions STOP, RTE, MOVES.
//  (extracted from mc68030.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 11/02/2021. & Claude
//

#include "cpu30_int.h"
#include "mmu30.h"

static char __buf[512] __attribute__((unused));   // disassembly for messages


// format 0 : pre-instruction

static WORD __format20[256] = {
     0,  0, 11, 11,  0,  2,  2,  2,  0,  2,  0,  0,  0,  9,  0,  0,     //   0 -  15        // 2 & 3 midinstruction
     0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,     //  16 -  31
     0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,     //  32 -  47
     0,  0,  0,  0,  0,  0,  0,  0,  2,  2,  2,  0,  0,  0,  0,  0,     //  48 -  63        // 2 : MMU
};

#ifdef DEBUG_TRANSLATE
    bool __translate_failed = false;
    DWORD __translate_addr = 0x0;
    BYTE __translate_fc = 0x0;
    bool __translate_write = 0x0;
    bool __translate_test = false;
#endif

// STOP #
void _OP_stop30(const OP *ope) {
    cpu->SR.sr = cpu->s.data.w[0] & cpu->SRmask;
    doSSP30();
    cpu->state = STOP;                          // now wait for an IPL
}

// RTE
void _OP_rte30(const OP *ope) {
WORD sr_copy;
    WORD ssw;
    WORD data;
    WORD format;
    DWORD ldata;
    DWORD ssp;
    BYTE reg;
    bool rerun = true;
    DWORD nextPC = 0;
rte_again:
    ssp = cpu->R[15].l;                     // save ssp to restore later if problem
    POPW(sr_copy);                                      // +$00    pop sr copy
    if (System.bus != BUS_OK) goto error20;
    INC2SP;
    POPL(cpu->PC);                                     // +$02 pop PC ... can be changed later
    if (System.bus != BUS_OK) goto error20;
    INC4SP;
    POPW(format);                                       // +$06    pop format
    if (System.bus != BUS_OK) goto error20;
    INC2SP;
    switch ((format >> 12) & 0x0F) {
        case 0:                        // format 0, done
            break;
        case 1:
            cpu->SR.sr = sr_copy & cpu->SRmask;
            doSSP30();
            goto rte_again;
        case 2:
            POPL(ldata);                                // +$08 pop instruction address ... not used here
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            break;
        case 9:
            POPL(ldata);                                // +$08 pop instruction address ... not used here
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$0C pop internal registers ... not used here
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$10 pop internal registers ... not used here
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            break;
        case 10:
            POPW(data);                                // +$08 pop internal register
            if (System.bus != BUS_OK) goto error20;
            INC2SP;
            POPW(ssw);                                 // +$0A pop special status word
#ifdef DEBUG_SSW
            fprintf(stderr, "pop Ssw %04X at %08X\n", ssw, m68k->R[15].l);
            if (debugFd) {
                fprintf(debugFd, "pop Ssw %04X at %08X\n", ssw, m68k->R[15].l);
            }
#endif
            if (System.bus != BUS_OK) goto error20;
            INC2SP;
            POPL(ldata);                                // +$0C pop pipe stages
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$10 pop data cycle fault address
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$14 pop internal registers
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$18 pop data output buffer
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                             // +$1C pop real PC
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            if ((ssw & 0x3100)) { // do the re-run
                cpu->PC = ldata;
#ifdef DEBUG_AFTER
                if (cpu->readyAlt)
                    fprintf(stderr, "  restart frame 10 at %08X\n", ldata);
#endif
            } else {
                /*
                fprintf(stderr, "68020 : RTE format 10 with do not rerun bus cycle set ");
                fprintf(stderr, "%08X -> %08X : ssw : %04X\n", ldata, cpu->PC, ssw);
                Cpu30_Disassemble(ldata, ssw & 7, __buf, true);
                fprintf(stderr, "%06X(%04X) %s\n", ldata, cpu->vector << 2, __buf);
                Cpu30_Disassemble(cpu->PC, ssw & 7, __buf, true);
                fprintf(stderr, "%06X(%04X) %s\n", cpu->PC, cpu->vector << 2, __buf);
                 */
            }
            break;
        case 11:
            POPW(data);                                // +$08 pop internal register
            if (System.bus != BUS_OK) goto error20;
            INC2SP;
            POPW(ssw);                                 // +$0A pop special status word
#ifdef DEBUG_SSW
            fprintf(stderr, "pop Ssw %04X at %08X\n", ssw, m68k->R[15].l);
            if (debugFd) {
                fprintf(debugFd, "pop Ssw %04X at %08X\n", ssw, m68k->R[15].l);
            }
#endif
            if (System.bus != BUS_OK) goto error20;
            INC2SP;
            POPL(ldata);                                // +$0C pop pipe stages
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$10 pop data cycle fault address
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$14 pop internal registers
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$18 pop data output buffer
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(nextPC);                               // +$1C internal: next PC (s76)
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$20 pop internal registers
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$24 pop stage b address
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$28 pop internal registers
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$2C pop data input buffer
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPL(ldata);                                // +$30 pop internal registers
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPW(data);                                 // +$34 pop internal register
            if (System.bus != BUS_OK) goto error20;
            INC2SP;
            POPW(data);                                 // +$36 pop version
            if (System.bus != BUS_OK) goto error20;
            INC2SP;
            if (data != 0x1C00) {cpu->vector = 14; goto error20;}
            POPW(sr_copy);                              // +$38 pop previous sr
            if (System.bus != BUS_OK) goto error20;
            INC2SP;
            POPL(ldata);                                // +$3A pop previous PC for restart instruction
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            if (ssw & 0x3100) { // for re-run
                cpu->PC= ldata;
#ifdef DEBUG_DURING
                if (cpu->readyAlt)
                    fprintf(stderr, "  restart frame 11 at %08X\n", ldata);
#endif
            } else {
                rerun = false;
                // no rerun: resume after the instruction, as before s76 (+$02 held the next
                // PC), unless the handler changed +$02
                if (cpu->PC == ldata) cpu->PC = nextPC;
/*                fprintf(stderr, "68020 : RTE format 11 with do not rerun bus cycle set ");
                fprintf(stderr, "%08X -> %08X : ssw : %04X A0:%08X\n", ldata, cpu->PC, ssw, cpu->R[8].l);
                Cpu30_Disassemble(ldata, ssw & 7, __buf, true);
                fprintf(stderr, "%06X(%04X) %s\n", ldata, cpu->vector << 2, __buf);
                Cpu30_Disassemble(cpu->PC, ssw & 7, __buf, true);
                fprintf(stderr, "%06X(%04X) %s\n", cpu->PC, cpu->vector << 2, __buf); */
            }
            POPL(cpu->R[16].l);                        // +$3E pop previous USP for restart
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            POPW(data);                                 // +$42 pop saved A regs numbers
            if (System.bus != BUS_OK) goto error20;
            INC2SP;
            POPL(ldata);                                // +$44 pop saved ead reg
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            reg = (BYTE)(data & 0xF);                       // ead
            if ((reg > 7) && rerun) {                                      //  only for A regs
                if (reg == 15) {
                    if (ssw & 0x0004) {                             // was in super so ... what to do .???.
                        fprintf(stderr, "BUS error with A7 as ead in super ???\n");
                    } else {
                        // cpu->R[16].l = ldata;                       // USP already done ...
                    }
                } else {
                    cpu->R[reg].l = ldata;
                }
            }
            POPL(ldata);                                // +$48 pop saved eas reg
            if (System.bus != BUS_OK) goto error20;
            INC4SP;
            reg = (BYTE)((data >> 8) & 0xF);                // eas
            if ((reg > 7) && rerun) {                                      // only for A regs
                if (reg == 15) {
                    if (ssw & 0x0004) {                             // was in super so ... what to do .???.
                        fprintf(stderr, "BUS error with A7 as eas in super ???\n");
                    } else {
                       // cpu->R[16].l = ldata;                       // USP already done
                    }
                } else {
                    cpu->R[reg].l = ldata;
                }
            }
            POPW(data);                                 // +$4C pop SFC,DFC usefull ???
            if (System.bus != BUS_OK) goto error20;
            INC2SP;
            cpu->SFC = (BYTE)(data & 0x07);
            cpu->DFC = (BYTE)((data >> 8) & 0x07);

            INC4SP;                                     // +$4E
            INC4SP;                                     // +$52
            INC4SP;                                     // +$56
            INC2SP;                                     // +$5A
            break;
        default:
            // #ifdef DEBUG_010
            fprintf(stderr, "RTE format error %d\n", (format >> 12) & 0x0F);
            // #endif
            cpu->vector = 14;        // format error
            goto error20;
            break;
    }
    
    cpu->SR.sr = sr_copy & cpu->SRmask;
    doSSP30();
    //        fprintf(stderr, "%08X RTE -> %08X %08X %08X ok\n", System.saveCpu.PC, m68k->PC, m68k->A[7].l, m68k->A[8].l);
    return;
error20:
    cpu->R[15].l = ssp;     // restore ssp to avoid erase of bad stack
    return;
}

// MOVES
//
// not correct, MOVES.L A0,(A0)+ should store A0+4 at (A0) .... but not very usefull ???
//

void _OP_moves30(const OP *ope) {
    BYTE fc = cpu->fc;
    BYTE reg = cpu->s.data.w[0] >> 12;
    if (cpu->s.data.w[0] & 0x0800) {  // write reg to ea
        cpu->fc = cpu->DFC;
        put30(&cpu->R[reg].b[0], cpu->d.addr.l, ope->ead.isize);
        cpu->fc = fc;
    } else {                            // read from Ea
        cpu->fc = cpu->SFC;
        get30(&cpu->result.b[0], cpu->d.addr.l, ope->ead.isize);
        cpu->fc = fc;
        if (reg > 7) {                      // to An
            switch (ope->ead.isize) {
                case 1:
                    cpu->R[reg].l = cpu->result.sb[0];
                    break;
                case 2:
                    cpu->R[reg].l = cpu->result.sw[0];
                    break;
                default:
                    cpu->R[reg].l = cpu->result.l;
            }
        } else {
            switch (ope->ead.isize) {
                case 1:
                    cpu->R[reg].b[0] = cpu->result.b[0];
                    break;
                case 2:
                    cpu->R[reg].w[0] = cpu->result.w[0];
                    break;
                default:
                    cpu->R[reg].l = cpu->result.l;
                    break;
            }
        }
    }
    if (ope->ead.imode == EA_IAI) {
        if (ope->ead.reg == 15) {
            cpu->R[15].l += (ope->ead.isize == 1) ? 2 : ope->ead.isize;            // force word align on SP
        } else {
            cpu->R[ope->ead.reg].l += ope->ead.isize;
        }
    } else if (ope->ead.imode == EA_IAD) {
        if (ope->ead.reg == 15) {
            cpu->R[15].l -= (ope->ead.isize == 1) ? 2 : ope->ead.isize;            // force word align on SP
        } else {
            cpu->R[ope->ead.reg].l -= ope->ead.isize;
        }
    }
}

void __attribute__((noinline, cold)) exception30(BYTE startop) {
    WORD sr_copy;
    if (cpu->excPre) {                      // failed read of the extension word (FPU/PMMU): before the start
        startop = true;
        cpu->excPre = false;
    }
exception_vect:
#ifdef DEBUG_INS
//    if ((System.bus == BUS_ERROR) && (System.lastMEM == 0x00000014)) {
//        fprintf(stderr, "=== fault at 0x14: last %d instructions ===\n", 256);
//        dump_mem_system();
//    }
#endif
    cpu->vector = (System.bus == BUS_ERROR) ? 2 : (System.bus == ADDRESS_ERROR) ? 3 : cpu->vector;
/*
    fprintf(stderr, "execption %d\n", cpu->vector);
    if (cpu->vector == 4) {
        dump_mem_system();
    }
    cpu->desassOne = 3;
 */
    
#ifdef DEBUG_TRANSLATE
    if (System.bus != BUS_OK) {     // op failed ??
        if ((__translate_failed) && cpu->readyAlt) {
            if (cpu->ssw & 0xF000) {
#ifdef DEBUG_DURING
                WORD ix = svg_ix-1;
                if (__translate_test) {
                    Cpu30_Disassemble(svg[ix].PC, svg[ix].fc, __buf, true);
                    fprintf(stderr, "during %08X(%04X) %s -> op failed for %08X access %d\n", svg[ix].PC, svg[ix].SR.sr, __buf, __translate_addr, startop);
                    if (debugFd) {
                        fprintf( debugFd, "  during %08X(%04X) %s -> op failed for %08X access %d\n", svg[ix].PC, svg[ix].SR.sr, __buf, __translate_addr, startop);
                    }
//                    if (System.debug) {
//                            fprintf(System.debug, "  during %08X(%04X) %s -> op failed for %08X access %d\n", svg[ix].PC, svg[ix].SR.sr, __buf, __translate_addr, startop);
//                        }
                }
#endif
            } else {
#ifdef DEBUG_MEMORY
//                if (!startop) {
                    WORD ix = svg_ix-1;
                    Cpu30_Disassemble(svg[ix].PC, svg[ix].fc, __buf, true);
                    fprintf(stderr, "during %08X(%04X) %s access error(%d) at %08X %c\n", svg[ix].PC, svg[ix].SR.sr, __buf, System.bus, System.lastMEM, System.lastRW ? 'R' : 'W');
//                    if (System.debug) {
//                        fprintf(System.debug, "during %08X(%04X) %s access error(%d) at %08X %c\n", svg[ix].PC, svg[ix].SR.sr, __buf, System.bus, System.lastMEM, System.lastRW ? 'R' : 'W');
//                    }
//                }
#endif
            }
//        } else {
//            WORD ix = svg_ix-1;
//            Cpu30_Disassemble(svg[ix].PC, svg[ix].fc, __buf, true);
//            fprintf(stderr, "during %08X(%04X) %s bus error(%d) at %08X %c\n", svg[ix].PC, svg[ix].SR.sr, __buf, System.bus, System.lastMEM, System.lastRW ? 'R' : 'W');
        }
        __translate_failed = false;
#ifdef DEBUG_VECTOR
    } else {
        if ((cpu->vector != 0x20) && (cpu->vector != 0x1E) && (cpu->vector != 0x19) &&  cpu->readyAlt) {
            WORD ix = svg_ix-1;
            Cpu30_Disassemble(svg[ix].PC, svg[ix].fc, __buf, true);
            fprintf(stderr, "during %08X(%04X) %s -> vector %04X\n", svg[ix].PC, svg[ix].SR.sr, __buf, cpu->vector);
        }
#endif
    }
#endif

    System.bus = BUS_OK;
    cpu->state = EXCEPTION;
    cpu->lastVector = cpu->vector;
    cpu->excCount++;                                // debugger: stop on vector (debugger.c)
    sr_copy = cpu->SR.sr;

//    if ((cpu->vector == 0x0A) || (cpu->vector == 0x0B)) {
//        dump_mem_system();
//    }
#ifdef DEBUG_020
    if (cpu->vector != 0x1E) {
        fprintf(stderr, "68020 exception %04X (%08X) %08X %s\n", cpu->vector, cpu->R[0].l, cpu->PC, __vectorName[cpu->vector]);
    }
#endif
//    if ((cpu->vector << 2) < 0x10) {
#ifdef DEBUG_020
        if (debugFd != NULL) {
            fprintf(debugFd, "error %d at %06X/%02x\n", cpu->vector, System.lastMEM, System.lastRW);
        }
        //fprintf(stderr, "error %d at %06X/%02x\n", cpu->vector, System.lastMEM, System.lastRW);
#endif
//    }

    WORD format = 0;
    WORD data;
    DWORD info = 0;
    WORD sswfault = cpu->ssw;

    // interrupt: the stacked vector must be the one supplied by the IACK cycle
    // (System.Io.vector), not the autovector 24+level; it is fetched BEFORE building the stack
    bool isIrq = (cpu->vector > 24) && (cpu->vector < 32);
    if (isIrq) {
        cpu->SR.MASK = cpu->vector - 24;
        cpu->vector = System.Io.vector;
#ifdef DEBUG_IRQ30
    {
        static DWORD irqCount[256];
        static DWORD irqTotal = 0;
        irqCount[cpu->vector & 0xFF]++;
        if ((++irqTotal % 2000) == 0) {
            fprintf(stderr, "IRQ: 43(zs)=%u 45(scsi)=%u 48(timer1)=%u 49(timer2)=%u autres:",
                    irqCount[0x43], irqCount[0x45], irqCount[0x48], irqCount[0x49]);
            for (int v = 0; v < 256; v++)
                if (irqCount[v] && v != 0x43 && v != 0x45 && v != 0x48 && v != 0x49)
                    fprintf(stderr, " %02X=%u", v, irqCount[v]);
            fprintf(stderr, "\n");
        }
    }
#endif
    }
    if (cpu->vector < 64) {
        format = __format20[cpu->vector];
    }

    if ((format == 11) && startop) format = 10;     // start of op take format 10
    cpu->SR.S = 1;
    doSSP30();
    cpu->SR.T1 = 0;
    cpu->SR.T0 = 0;
//    if (format == 11) {
//        Cpu30_Disassemble(System.saveCpu.PC, System.saveCpu.fc, __buf, true);
//        fprintf(stderr, "error %d(%d) at %06X/%02x for %08X %s (PC:%08X)\n", cpu->vector, format, System.lastMEM, System.lastRW, System.saveCpu.PC, __buf,cpu->PC);
//    }
make_stack:
    switch (format) {
        case 0:                 // format 0
            break;
        case 1:                 // format 1     throwaway
            break;
        case 2:                 // format 2
            DEC4SP; PUSHL(cpu->savedPC);                   // stack real PC            1 words
            if (System.bus != BUS_OK) goto exception_vect;
            break;
        case 9:                 // format 9
            DEC4SP; PUSHL(info);                                // stack internal registers 2 words
            if (System.bus != BUS_OK) goto exception_vect;
            DEC4SP; PUSHL(info);                                // stack internal registers 4 words
            if (System.bus != BUS_OK) goto exception_vect;
            DEC4SP; PUSHL(cpu->savedPC);                   // stack real PC            6 words
            if (System.bus != BUS_OK) goto exception_vect;
            break;
        case 10:                // format 10 address error or bus error start of instruction
            cpu->PC -= 4; // take care of stage B&C, HP-UX 9.x look at PC+4 for error when stage B&C faulted
            DEC4SP; PUSHL(cpu->savedPC);                        // +$1C stack real PC
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(info);                                // +$18 stack data output buffer
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(info);                                // +$14 stack internal registers
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(System.lastMEM);                      // +$10 stack cycle fault address
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(info);                                // +$0C stack instruction pipes C & B
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC2SP; PUSHW(sswfault);                            // +$0A stack special status word
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC2SP; PUSHW(data);                                // +$08 stack internal register
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            break;
        case 11:                // format 11 address error or bus error middle of instruction
            DEC2SP; DEC4SP; DEC4SP; DEC4SP;                     // +$5A
            data = ((WORD)(cpu->DFC) << 8) | (WORD)(cpu->SFC);
            DEC2SP; PUSHW(data);                                // +$4C stack SFC DFC ??
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            info = cpu->savedR[cpu->ope->eas.reg & 15].l;
            DEC4SP; PUSHL(info);// +$48 stack eas saved A reg
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            info = cpu->savedR[cpu->ope->ead.reg & 15].l;
            DEC4SP; PUSHL(info);// +$44 stack ead saved A reg
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            if ((cpu->ope->eas.imode == EA_IAI) || (cpu->ope->eas.imode == EA_IAD)) {
                data = (WORD)(cpu->ope->eas.reg << 8);
            } else { data = 0x0000; }
            if ((cpu->ope->ead.imode == EA_IAI) || (cpu->ope->ead.imode == EA_IAD)) {
                data |= (WORD)(cpu->ope->ead.reg);
            } else { data |= 0x0000; }
            DEC2SP; PUSHW(data);                                // +$42 stack saved A regs numbers
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            info = cpu->savedR[16].l;                           // USP from before the instruction
            DEC4SP; PUSHL(info);                                // +$3E stack initial USP
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(cpu->savedPC);                   // +$3A stack initial PC
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC2SP; PUSHW(cpu->savedSR);                // +$38 stack initial sr
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            data = 0x1C00;
            DEC2SP; PUSHW(data);                                // +$36 stack version
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC2SP; PUSHW(data);                                // +$34 stack internal registers
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(info);                                // +$30 stack internal registers
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(cpu->s.data.l);                 // +$2C stack data input buffer
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(info);                                // +$28 stack internal registers
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(System.lastMEM);                      // +$24 stack stage B address
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(info);                                // +$20 stack internal registers
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(cpu->PC);                             // +$1C internal: next PC (RTE without rerun)
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(info);                                // +$18 stack data output buffer
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(info);                                // +$14 stack internal registers
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(System.lastMEM);                      // +$10 stack cycle fault address
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC4SP; PUSHL(info);                                // +$0C stack instruction pipes C & B
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC2SP; PUSHW(sswfault);                            // +$0A stack special status word
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            DEC2SP; PUSHW(data);                                // +$08 stack internal register
            if (System.bus != BUS_OK) { cpu->state = HALT; return; }
            break;
        default:
            fprintf(stderr, "wrong format at exception, not normal\n");
            cpu->state = HALT;
            break;
    }
    data = (format << 12) | (cpu->vector << 2);
    DEC2SP; PUSHW(data);                                        // +$06 stack format & offset
    // System.dcycles += 2;
    if (System.bus != BUS_OK) goto exception_vect;
    // Format B (fault in the middle of an instruction): the PC at +$02 is the address of the
    // faulted instruction, as on a real 68030. Linux looks it up in its exception table
    // (copy_from_user: the fixup entry is on the MOVES); with the next PC there, a fault in
    // an atomic user copy (page faults disabled) was a kernel Oops (s76).
    info = (format == 11) ? cpu->savedPC : cpu->PC;
    DEC4SP; PUSHL(info);                                       // +$02 stack PC
    // System.dcycles += 3;
    if (System.bus != BUS_OK) goto exception_vect;
    DEC2SP; PUSHW(sr_copy);                                     // +$00 stack saved SR
    // System.dcycles += 2;
    if (System.bus != BUS_OK) goto exception_vect;

    if (isIrq && cpu->SR.M) {                                   // create the throwaway exception stack
        format = 1;
        sr_copy = cpu->SR.sr;                                       // just get S bit set
        cpu->SR.M = 0;
        doSSP30();
        goto make_stack;                                            // same vector in the format 1 frame
    }
    
    get30((BYTE *)(&cpu->PC), (DWORD) (cpu->VBR+(cpu->vector << 2)), 4);
    // System.dcycles += 3;
    if (System.bus != BUS_OK) goto exception_vect;
}
