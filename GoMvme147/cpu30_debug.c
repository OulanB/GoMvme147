//
//  cpu30_debug.c
//  Mvme147
//
//  68030 core debugging helpers: instruction history (DEBUG_INS),
//  state dump, disassembly during execution (desassOk / desassOne), STOP/HALT.
//  (extracted from mc68030.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 11/02/2021. & Claude
//  Copyright © 2021 Olivier De Smet. All rights reserved.
//

#include "cpu30_int.h"
#include "mmu30.h"

static char __buf[512] __attribute__((unused));   // disassembly for messages

#ifdef DEBUG_INS
MC680x0 svg[256];
BYTE svg_ix = 0;
WORD svg_wait = 0;
#endif

void dump_mem_system(void) {
#ifdef DEBUG_INS
//    Cpu30_Disassemble(System.Cpu.savedPC, cpu->fc, __buf, true);
//    fprintf(stderr, "error %02X at %08X %s\n", cpu->vector, System.Cpu.savedPC, __buf);
//    WORD linea = PeekWORD(cpu->savedPC, cpu->fc);
//    WORD data = PeekWORD(cpu->savedPC+2, cpu->fc);
//    fprintf(stderr, "68020 exception %04X (%04X) %08X %04X %04X\n", cpu->vector, linea, cpu->savedPC, cpu->lastOp, data);
    MC680x0 c;
    for (int i=0; i < 0x100; i++) {
        c = svg[(svg_ix+i) & 0xFF];
        Cpu30_Disassemble(c.PC, c.fc, __buf, true);
        fprintf(stderr, "%08X (%08X %08X %08X %08X %08X %08X %08X %08X:%08X %08X %08X %08X %08X %08X %08X %08X) : %s\n", c.PC,
                c.R[0].l, c.R[1].l, c.R[2].l, c.R[3].l, c.R[4].l, c.R[5].l, c.R[6].l, c.R[7].l,
                c.R[8].l, c.R[9].l, c.R[10].l, c.R[11].l, c.R[12].l, c.R[13].l, c.R[14].l, c.R[15].l,
                __buf);
    }
    DWORD adr = c.R[15].l - 0x40;
    for (int i=0; i < 0x40; i++) {
        if ((i % 8) == 0) {
            if (i != 0) {
                fprintf(stderr, "\n");
            }
            fprintf(stderr, "%08X ", adr);
        }
        WORD w = PeekWORD(adr, c.fc);
        fprintf(stderr, "%04X ", w);
        adr += 2;
    }
    fprintf(stderr, "\n");
/*    adr = 0x0021A150;
    for (int i=0; i < 0x20; i++) {
        if ((i % 8) == 0) {
            if (i != 0) {
                fprintf(stderr, "\n");
            }
            fprintf(stderr, "%08X ", adr);
        }
        WORD w = PeekWORD(adr, c.fc);
        fprintf(stderr, "%04X ", w);
        adr += 2;
    }
    fprintf(stderr, "\n"); */
#endif
}

#include <math.h>

// Cold paths of Cpu30_DoOp, moved out to lighten the hot path prologue/epilogue
void __attribute__((noinline, cold)) desass30(void) {
            if (debugFd != NULL) {
                Cpu30_Disassemble(cpu->savedPC, cpu->fc, __buf, true);
                fprintf(debugFd, "%08X(%04X)D0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X A0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X %s\n", cpu->savedPC, cpu->SR.sr, cpu->R[0].l, cpu->R[1].l, cpu->R[2].l, cpu->R[3].l, cpu->R[4].l, cpu->R[5].l, cpu->R[6].l, cpu->R[7].l, cpu->R[8].l, cpu->R[9].l, cpu->R[10].l, cpu->R[11].l, cpu->R[12].l, cpu->R[13].l, cpu->R[14].l, cpu->R[15].l, __buf);
                // fprintf(stderr, "%08X(%04X)D0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X A0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X %s\n", cpu->savedPC, cpu->SR.sr, cpu->R[0].l, cpu->R[1].l, cpu->R[2].l, cpu->R[3].l, cpu->R[4].l, cpu->R[5].l, cpu->R[6].l, cpu->R[7].l, cpu->R[8].l, cpu->R[9].l, cpu->R[10].l, cpu->R[11].l, cpu->R[12].l, cpu->R[13].l, cpu->R[14].l, cpu->R[15].l, __buf);
                // fprintf(debugFd, "           %9.4Lf %9.4Lf %9.4Lf %9.4Lf %9.4Lf %9.4Lf %9.4Lf %9.4Lf\n", System.Fpu.R[0], System.Fpu.R[1], System.Fpu.R[2], System.Fpu.R[3], System.Fpu.R[4], System.Fpu.R[5], System.Fpu.R[6], System.Fpu.R[7]);
            } else {
                Cpu30_Disassemble(cpu->savedPC, cpu->fc, __buf, true);
                fprintf(stderr, "%08X(%04X)D0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X A0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X %s\n", cpu->savedPC, cpu->SR.sr, cpu->R[0].l, cpu->R[1].l, cpu->R[2].l, cpu->R[3].l, cpu->R[4].l, cpu->R[5].l, cpu->R[6].l, cpu->R[7].l, cpu->R[8].l, cpu->R[9].l, cpu->R[10].l, cpu->R[11].l, cpu->R[12].l, cpu->R[13].l, cpu->R[14].l, cpu->R[15].l, __buf);

            }
}

// exception: startop true = before the instruction starts (format 11 -> 10)

void __attribute__((noinline, cold)) finish30(void) {
    if (cpu->desassOne > 0) {
        Cpu30_Disassemble(cpu->savedPC, cpu->fc, __buf, true);
        fprintf(stderr, "%08X(%04X) %s\n", cpu->savedPC, cpu->savedSR, __buf);
        fprintf(stderr, "D0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X A0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X\n", cpu->R[0].l, cpu->R[1].l, cpu->R[2].l, cpu->R[3].l, cpu->R[4].l, cpu->R[5].l, cpu->R[6].l, cpu->R[7].l, cpu->R[8].l, cpu->R[9].l, cpu->R[10].l, cpu->R[11].l, cpu->R[12].l, cpu->R[13].l, cpu->R[14].l, cpu->R[15].l);
        fprintf(stderr, "D0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X A0:%08X,%08X,%08X,%08X,%08X,%08X,%08X,%08X\n", cpu->R[0].l, cpu->R[1].l, cpu->R[2].l, cpu->R[3].l, cpu->R[4].l, cpu->R[5].l, cpu->R[6].l, cpu->R[7].l, cpu->R[8].l, cpu->R[9].l, cpu->R[10].l, cpu->R[11].l, cpu->R[12].l, cpu->R[13].l, cpu->R[14].l, cpu->R[15].l);
//        fprintf(stderr, "%9.4Lf %9.4Lf %9.4Lf %9.4Lf %9.4Lf %9.4Lf %9.4Lf %9.4Lf\n", System.Fpu.R[0], System.Fpu.R[1], System.Fpu.R[2], System.Fpu.R[3], System.Fpu.R[4], System.Fpu.R[5], System.Fpu.R[6], System.Fpu.R[7]);
        // dump_mem_system();
        
        cpu->desassOne--;
    }
    
    if (cpu->state == STOP) {       // can restart
//        fprintf(stderr, "STOP state PC : %08X\n", cpu->PC);
        if (debugFd != NULL) {
            fprintf(debugFd, "%08X(%04X) %s\n", cpu->savedPC, cpu->vector << 2, __buf);
            fflush(debugFd);
            fclose(debugFd);
            debugFd = NULL;
            Cpu30_DumpRam();
        }
    }
    if (cpu->state == HALT) {       // Can not restart
        fprintf(stderr, "HALT state PC : %08X\n", cpu->PC);
        if (debugFd != NULL) {
            fprintf(debugFd, "%08X(%04X) %s\n", cpu->PC, cpu->vector << 2, __buf);
            fflush(debugFd);
            fclose(debugFd);
            fprintf(stderr, "closed\n");
            debugFd = NULL;
            Cpu30_DumpRam();
        }
        dump_mem_system();
    }
}

// writes RAM to /tmp/dump_ram.bin (debugging)
void Cpu30_DumpRam(void) {
    FILE *debugFd = NULL;
    if (debugFd == NULL) {
        debugFd = fopen("/tmp/dump_ram.bin", "w");
        fwrite(System.ram, 1, System.ramMax, debugFd);
        fflush(debugFd);
        fclose(debugFd);
        fprintf(stderr, "closed\n");
        debugFd = NULL;
    }
}
