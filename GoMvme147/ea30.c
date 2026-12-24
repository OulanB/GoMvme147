//
//  ea30.c
//  Mvme147
//
//  Variable-mode EAs (outside the fast path: general FPU, PMMU) and error
//  message for unknown modes. The computation itself is in ea30.h (inline).
//  (extracted from mc68030.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 11/02/2021. & Claude
//

#include "cpu30_int.h"
#include "mmu30.h"

static char __buf[512] __attribute__((unused));   // disassembly for messages

void doEa30(CPU30 *c30, const EA *ea, EAV *v, bool inc, bool read) {     // code : ea30.h
    ea30_do(c30, ea->imode, ea, v, inc, read);
}
    
void writeEa30(CPU30 *c30, const EA *ea, EAV *v) {             // always in data space here (code : ea30.h)
    ea30_write(c30, ea->imode, ea, v);
}

void ea30_bad_write(CPU30 *c30, const EA *ea) {
    Cpu30_Disassemble(cpu->savedPC, cpu->fc, __buf, true);
    fprintf(stderr, "%06X(%04X) %s\n", cpu->savedPC, cpu->vector << 2, __buf);

    fprintf(stderr, "%08X %04X write an loose ea : %d\n", cpu->savedPC, cpu->lastOp, ea->imode);
}

