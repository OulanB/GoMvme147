//
//  debugger.h
//  Mvme147
//
//  Created by Olivier De Smet on 27/11/2026. & Claude
//
//  68030 debugger (step D1): auxiliary SDL window with registers (CPU, MMU, FPU),
//  disassembly, memory dump and a command line; stop / go / trace / proceed and
//  PC breakpoints.
//
//  Execution control: the emulation thread asks Dbg_SliceMode() at the start of each
//  1 ms slice which loop to run:
//    - DBG_SLICE_FAST  : the normal Cpu30_RunFor (no debugger cost at all)
//    - DBG_SLICE_DEBUG : Cpu30_RunForDebug (cpu30_exec.c), which calls Dbg_BeforeOp /
//                        Dbg_AfterOp around each instruction (breakpoints, steps, stop)
//    - DBG_SLICE_HALT  : stopped; the thread sleeps without emulating (Dbg_Park), like
//                        System_Pause: emulated time does not advance, and it resumes
//                        without catching up (kernel time lags behind, never goes back)
//  The debug loop is only used while stepping, or while breakpoints, vector stops,
//  watchpoints or the instruction history are active.
//

#ifndef DEBUGGER_H
#define DEBUGGER_H

#include <stdbool.h>
#include "types.h"

enum { DBG_SLICE_FAST, DBG_SLICE_DEBUG, DBG_SLICE_HALT };

// emulation thread
int  Dbg_SliceMode(void);                   // start of a slice: loop to run
void Dbg_Park(bool parked);                 // true: the thread sleeps (state readable without race)
bool Dbg_BeforeOp(void);                    // true: stop before the instruction at PC
bool Dbg_AfterOp(bool wasStopped);          // true: stop after it (steps done, stop request)

// memory accesses (mem30.c): watchpoints, only tested outside the inline fast paths
extern volatile bool dbg_watch_on;          // at least one watchpoint
void Dbg_Watch(DWORD la, BYTE s, bool write, const BYTE *data);   // data: a[0] = least significant byte
bool Dbg_WatchGranule(DWORD la, DWORD len); // true: granule watched (page cache entry marked)
extern CPU30 *Dbg_Cpu;                      // s96: CPU shown (registers, code and memory through its MMU)
void Mem30_WatchUpdate(CPU30 *c30);               // mem30.c: watchpoints changed, mark / unmark the cache

// main thread
void Dbg_Toggle(void);                      // open / close the debugger window (F10)
bool Dbg_Event(void *event);                // SDL_Event of the debugger window: handled here
void Dbg_Draw(void);                        // once per frame
bool Dbg_IsWindow(void *window);            // SDL_Window of the debugger
bool Dbg_LoadSymbols(const char *path);     // kernel symbols at start-up (SYMBOLS line), emulation not running
void Dbg_ClearSymbols(void);                // no symbol table (UI), emulation not running
int  Dbg_SymbolCount(void);                 // symbols loaded (0: none)

#endif /* DEBUGGER_H */
