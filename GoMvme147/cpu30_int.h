//
//  cpu30_int.h
//  Mvme147
//
//  Internal declarations shared by the 68030 core (cpu30_*.c), the MMU (mmu30*.c)
//  and the memory cache (mem30.c): debug options, vectors, stack, access to cpu.
//  (extracted from mc68030.c, reorganisation 2026-11-26)
//
//  Created by Olivier De Smet on 11/02/2021. & Claude
//  Copyright © 2021 Olivier De Smet. All rights reserved.
//

#ifndef CPU30_INT_H
#define CPU30_INT_H

#include <stdio.h>
#include <string.h>

#include "system.h"
#include "mem30.h"
#include "ea30.h"

// ----------------------------------------------------------------------------
//  Debug options (common to all core files)
// ----------------------------------------------------------------------------
// TRACE_HASH is set in build_options.h (directly or through TRACE_MODE).

// #define DEBUG_INS               // save instruction on a rolling buffer
// #define DEBUG_TX_TIME
// #define DEBUG_ZSC_WATCH

// #define HACK_ZSC_HALF_ATTACHED   // not needed if serial baud = 1200

// #define DEBUG_TRANSLATE         // dump faulted mmu translations
// #define DEBUG_AFTER             // see only pre instruction mmu faults
// #define DEBUG_DURING            // see only in instruction mmu faults
// #define DEBUG_FETCH             // only for later fetch in op
// #define DEBUG_MEMORY            // fault when access memory

// #define DEBUG_881

// #define DEBUG_MMU

// #define DEBUG_030
// #define DEBUG_30C
// #define DEBUG_030T

// #define DEBUG_IRQ30
// ============================================================================
//  Trace options (output to debugFd if open, otherwise stderr)
// ============================================================================
// #define MMU30_TRACE_FAULT        // each translation ending in a bus error
// #define MMU30_TRACE_PTEST        // each PTEST / PLOAD (+ resulting MMUSR)
// #define MMU30_TRACE_WALK         // each table walk for addresses within [LO, HI]
// #define MMU30_TRACE_REG          // each TC/CRP/SRP/TT0/TT1 write (decoded)
// #define MMU30_TRACE_ATC
// trace options (see mmu30.c):
// #define MMU30_TRACE_LO 0x00000000
// #define MMU30_TRACE_HI 0x0000FFFF

// exception vectors
#define V_LINEF 11
#define V_PROTOCOL 13
#define V_CONFIGURATION 56
#define V_ILLEGAL 57
#define V_ACCESS 58

// pile superviseur/utilisateur courante (A7)
#define DEC4SP { cpu->R[15].l -= 4; }
#define DEC2SP { cpu->R[15].l -= 2; }
#define INC4SP { cpu->R[15].l += 4; }
#define INC2SP { cpu->R[15].l += 2; }
#define PUSHW(data) put30(c30, (BYTE *)(&data), cpu->R[15].l, 2)
#define PUSHL(data) put30(c30, (BYTE *)(&data), cpu->R[15].l, 4)
#define POPW(data) get30(c30, (BYTE *)(&data), cpu->R[15].l, 2)
#define POPL(data) get30(c30, (BYTE *)(&data), cpu->R[15].l, 4)

// s93: every function of the core receives the instance of its CPU, `CPU30 *c30` (Cpu, Fpu and
// Mmu, system.h), as first parameter; cpu->, fpu-> and Mmu-> go through it.
#define cpu (&c30->Cpu)

// ----------------------------------------------------------------------------
//  Internal functions
// ----------------------------------------------------------------------------
// cpu30_exc.c
void exception30(CPU30 *c30, BYTE startop) __attribute__((noinline, cold));    // startop true: before the instruction
// cpu30_debug.c
void desass30(CPU30 *c30) __attribute__((noinline, cold));
void finish30(CPU30 *c30) __attribute__((noinline, cold));
void dump_mem_system(void);

#ifdef DEBUG_INS
extern MC680x0 svg[256];                    // cpu30_debug.c: last instructions
extern BYTE svg_ix;
extern WORD svg_wait;
#endif
#ifdef DEBUG_TRANSLATE
extern bool __translate_failed;             // cpu30_exc.c
extern DWORD __translate_addr;
extern BYTE __translate_fc;
extern bool __translate_write;
extern bool __translate_test;
#endif

#endif /* CPU30_INT_H */
