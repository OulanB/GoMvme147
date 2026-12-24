//
//  system.h
//  Mvme147
//
//  Created by Olivier De Smet on 12/01/2017. & Claude
//

#ifndef SYSTEM_H
#define SYSTEM_H

#include "build_options.h"                     // TRACE_MODE, TRACE_HASH, RTC_FIXED, NET_OFF

#include <stdlib.h>
#include <stdio.h>

#if defined (__clang__) || defined (__APPLE_CC__)
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_dialog.h>
// #include <SDL3_image/SDL_image.h>
#else
#include <SDL.h>
#include <SDL_main.h>
#include <SDL_render.h>
#include <SDL_dialog.h>
//#include <SDL3_image/SDL_image.h>
#endif

#define VME10

#include "types.h"

#include "bus.h"
#include "cpu30.h"
#include "mmu30.h"
#include "fpu881.h"

#include "pcc.h"
#include "vmechip.h"

#include "scsi_sys.h"
#include "scsi.h"

#include "lance.h"
#include "net.h"

#include "serial.h"
#include "io.h"

#include "terminal.h"

#include "ui.h"
#include "debugger.h"
#include "fb.h"
#include "smp.h"

//
// s93 (SMP step 1): one emulated CPU, everything that is private to it. Passed as first
// parameter (c30) to every function of the core (cpu30_*, ea30, mem30, mmu30*, fpu881, bus).
//
struct CPU30 {
    MC680x0     Cpu;                            // 68030 (registers, current instruction, bus state)
    MC68881     Fpu;                            // 68881 / 68882
    CPU30_MMU   Mmu;                            // ATC and page cache
};

//
//   header file for mc 68000 processor and chipsets for chipmunk system
//

typedef struct {
    BYTE        CpuId;                          // only for debugger
//    BYTE        MmuId;

    MC680x0     saveCpu;
    CPU30       cpu0;                           // the CPU of the board (CPU0, below)

    BYTE        is68881;                        // FPU present (68881 or 68882)
    BYTE        is68882;                        // model: 68882 (FSAVE frames 0x38/0xD4) otherwise 68881 (0x18/0xB4)

//    bool        is68851;                        // mc68851 present ?
//    MC68851     Pmmu;                           // mc 68851 mmu

    bool        syncTime;

    DWORD       size_ramIN;
    DWORD       size_ramVMEL;
    BYTE        *ram;
    DWORD       ramMax;

    // framebuffer (FRAMEBUFFER line, fb.c): VRAM in System.ram right after the RAM,
    // invisible to 147Bug (ramMax unchanged)
    bool        fbEnabled;                      // framebuffer present (EMFB / EMKM registers decoded)
    bool        linuxRunning;                   // s80: Linux staged or booted (linux.c): supervisor code
                                                // below $8000 is the kernel, not 147Bug (turbo, BUG_FREQ_MAX)
    // Linux loader (s82, configuration lines LINUX_xxx; defaults in build_options.h)
    bool        linuxBoot;                      // LINUX_BOOT 1: Linux at every reset, without 147Bug
    bool        linuxBootOnce;                  // UI "Boot now": Linux at the next reset only
    DWORD       linuxMemMax;                    // LINUX_MEM_MAX, MB (0: all the RAM, capped at 3 GB)
    char        linuxKernel[1024];              // LINUX_KERNEL: vmlinux (uncompressed ELF)
    char        linuxInitrd[1024];              // LINUX_INITRD ("" = none)
    char        linuxCmdline[256];              // LINUX_CMDLINE (rest of the line, spaces allowed)
    DWORD       pasteRate;                      // s83: PASTE_RATE, framebuffer paste in characters/s, 0 = unlimited
    int         keymap;                         // s85: KEYMAP, guest layout for the paste / symbolic typing (0 host, fb.h)
    bool        keySymbolic;                    // s85: KEY_INPUT symbolic (characters) instead of physical (key positions)
    WORD        fbWidth;                        // requested size (0 = none), kept even if disabled
    WORD        fbHeight;
    BYTE        fbDepth;                        // bits per pixel: 8, 16 or 32
    DWORD       fbStride;                       // bytes per row
    DWORD       fbSize;                         // VRAM bytes (0 if disabled)
    DWORD       fbBase;                         // VRAM physical address (= ramMax rounded to 1 MB)
    DWORD       fbEnd;                          // end of the VRAM (excluded), = ramMax if disabled
    
    IO          Io;
    
    TERMINAL    TermA;
    TERMINAL    TermB;
    TERMINAL    TermC;
    TERMINAL    TermD;
    bool        ctrlH_del;
    
    QWORD       mstime;
    
    int         ncpu;                   // s95: NCPU line (1..SMP_MAX), taken into account at reset (smp.c)
    bool        smpThreads;             // s98: SMP_THREADS line: one host thread per CPU (NCPU > 1)
    DWORD       freq;                   // nominal frequency (normal mode target, config file)
    int         maxDuration;            // max cycles per slot (no longer used with the thread)

    // emulation thread (read by the main thread: aligned words)
    volatile bool   turbo;              // true: maximum speed
    volatile uint64_t freq_eff;         // peripheral time base (cycles per second of guest
                                        // time) = cycles160k * 160000; may exceed 4 GHz in turbo
                                        // when idle (STOP counts 1200 cycles per pass)
    volatile DWORD  mhz_x10;            // display: non-STOP cycles per real second / 100 000
    volatile DWORD  load_pct;           // display: share of non-STOP cycles (0..100 %)
    DWORD           serial_baud;        // serial channel rate (SERIAL_BAUD), 0 = instantaneous
    volatile DWORD  mips_x100;          // display: instructions per second / 10 000
    uint64_t        instructions;       // instructions executed (cumulative counter)
    uint64_t        stop_cycles;        // cycles spent in STOP (cumulative counter)
    BUS_STATE   bus_peek;               // for peek for debugger
    
    uint64_t    cycles;                         // cumulative instruction cycles
    
            
    volatile bool        ui;
    bool        puTest;                         // 147Bug confidence test at start-up and on RESET (PURESET)
    char        symFile[1024];                  // debugger: kernel symbols (GNU ld map file), SYMBOLS line
    char        dumpConsole[1024];              // DUMP_CONSOLE line: copy of the console output (SCC1 A), "" = none
    char        romFile[2][1024];               // ROM_BANK1 / ROM_BANK2 lines (as written, "" = empty bank)
    BYTE        *rom[2];                        // 2 MB bank buffers (bus.c), NULL = empty bank (reads FF)
    bool        sysreset_req;                   // VMEchip SRESET written: board reset after the slice
    long long   rtcFixedDate;                   // s84: RTC_FIXED_DATE line, start date of an RTC_FIXED build
                                                // (seconds since 1970, UTC), 0 = RTC_FIXED of build_options.h
    int         rtcBase;                        // MK48T02 year base, RTC_BASE line: 0 (= 1968, NetBSD), 1970 (Linux), 1900 (OS-9)...
    bool        cfgRuntime;                     // loadSystemConfig while running (UI Load Config)
    char        scsiNextPath[7][1024];          // image of a lun whose type changes (taken into account at restart)
    bool        scsiMmap[7];                    // SCSIMODE: image of the disk / CD-ROM mapped on its file (applied
                                                // at the next load of the image), false: RAM copy; ignored for tapes
    
    char        *configName;
    char        *homePath;
} SYSTEM;

extern SYSTEM System;
#define CPU0 (&System.cpu0)                     // board side, debugger, disassembler

// peripheral time base in cycles per second (serial, pty): freq_eff, else the nominal
// frequency, else 16 MHz (before the first System_SetTimeBase); freq_eff read once
static inline uint64_t System_FreqEff(void) {
    uint64_t f = System.freq_eff;
    if (f == 0)
        f = System.freq ? (uint64_t)System.freq : 16000000u;
    return f;
}

extern FILE *debugFd;

// system
void freqChange(void);

void initSystem(DWORD ramX, DWORD ramVMEL);
bool initSystemConfig(void);

void System_Reset(void);
void System_Restart(void);                  // new RAM (current sizes) + Io_Patch + System_Reset, emulation paused
void System_TraceConfig(void);              // TRACE_MODE: frozen configuration (build_options.h)
int  System_TraceResult(void);              // s84: -1 running, else exit code (MVME_TRACE_EXIT)
void Trace_MixCpu(const CPU30 *c30);         // s95: TRACE_HASH, state of a secondary CPU at the end of its turn
void System_TraceConsole(char c);           // s84: console output, for MVME_TRACE_UNTIL

// for config
bool expandPath(const char *path, char *expand);
const char *expandPathOr(const char *path, char *expand);   // expanded, or path itself
bool loadSystemConfig(char *name);
bool saveSystemConfig(char *name);

// emulation thread
void System_StartEmu(void);             // after complete initialisation
void System_StopEmu(void);              // before Terminal_Close / saves
void System_Pause(void);                // blocks until actually stopped (nestable)
void System_Resume(void);
void System_SetTimeBase(int cycles160k); // timer base (PCC 160 kHz, LANCE, serial)

DWORD getCpuReg(BYTE reg);

#endif /* system_h */
