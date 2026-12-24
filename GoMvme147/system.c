//
//  system.c
//  Mvme147
//
//  Created by Olivier De Smet on 12/01/2017. & Claude
//

#include "system.h"
#include "snapshot.h"
#include "linux.h"
#include "fb.h"                                     // s85: KEYMAP names
#include <strings.h>      // strcasecmp
#include <time.h>         // timegm (RTC_FIXED_DATE)

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>

#include <termios.h>
#include <unistd.h>

#include "bus.h"
#include "net.h"

SYSTEM System;

FILE *debugFd;

void freqChange(void) {
    Pcc_Freq_Change(System.freq);
    System.maxDuration = (System.freq/1000)*(30);   // max cycles per slot
    System.freq_eff = (uint64_t)System.Io.Pcc.cycles160k * 160000u;
}

//
// Peripheral time base: number of CPU cycles per 6.25 us PCC tick.
// The LANCE derives from it directly (cycles160k), the serial ports via freq_eff.
// Called from the emulation thread only (or before it starts).
//
void System_SetTimeBase(int cycles160k) {
    if (cycles160k < 1) cycles160k = 1;
    System.Io.Pcc.cycles160k = cycles160k;          // tcycles kept: no tick lost
    System.freq_eff = (uint64_t)cycles160k * 160000u;
}

static DWORD ramAlloc = 0;                          // size of the allocated RAM (System.ram)

void initSystem(DWORD ramIN, DWORD ramVMEL) {
    fprintf(stderr, "System want %08X %08X\n", ramIN, ramVMEL);
    
    System.CpuId = 3;   // 68030
//    System.is68851 = false;
    Cpu30_InitOps();
        
    if (ramIN > 0x02000000) ramIN = 0x02000000;
    System.size_ramIN = ramIN;  // max internal ram
    
    if (ramVMEL > 0xFF800000 - System.size_ramIN) ramVMEL = 0xFF800000 - System.size_ramIN;

    System.size_ramVMEL = ramVMEL;

    System.ramMax = System.size_ramIN+System.size_ramVMEL;

    Fb_Layout();                                    // framebuffer: fbBase..fbEnd after the RAM

    if (System.ram && (System.fbEnd != ramAlloc)) {     // new size (UI): new RAM
        free(System.ram);
        System.ram = NULL;
    }
    if (System.ram == NULL) {                       // RESET without size change: RAM kept
        System.ram = (System.fbEnd) ? (BYTE *)malloc(System.fbEnd) : NULL;      // RAM + framebuffer
        if (System.ram && System.fbSize)
            memset(System.ram + System.fbBase, 0, System.fbSize);              // black screen
    }
    ramAlloc = System.ram ? System.fbEnd : 0;
    
    fprintf(stderr, "got ram upto %08X\n", System.ramMax);
    
//    Vme_Init(&System.Vme, System.ramVMEL, System.ramVMEH);    // some memory
    
//    if (System.isMvme400) {
//        Mvme400_Init(&System.Mvme400);
//    }
//    if (System.isMvme410) {
//        Mvme410_Init(&System.Mvme410);
//    }
    
//    Terminal_Reset(&System.Term1);

//    Cpu30_Reset();
    freqChange();
//    SystemReset(true);
}


DWORD getCpuReg(BYTE reg) {
    Cpu30_UpdateSSP(CPU0);
    switch (reg) {
        case 0:         // D0
        case 1:
        case 2:
        case 3:
        case 4:
        case 5:
        case 6:
        case 7:
        case 8:
        case 9:
        case 10:
        case 11:
        case 12:
        case 13:
        case 14:
        case 15:        // A7
        case 16:        // USP
        case 17:        // SSP
            return CPU0->Cpu.R[reg].l;
        case 20:
            return CPU0->Cpu.PC;
        case 21:
            return (DWORD)(CPU0->Cpu.SR.sr);
        default:
            return 0xFFFFFFFF;
    }
}

//
// Step 1: peripherals are only serviced when they have something to do.
// Inline tests, same behaviour as calling them after every instruction:
//   - PCC    : Pcc_DoTimers() only when a 6.25 us tick is reached
//   - LANCE  : Lance_DoTimers() only at the nearest deadline (budget)
//   - serial : unchanged (every 1000 cycles, one channel per call)
//   - SCSI   : Scsi_DoTimer() only if a timer can be armed (active)
//
//
// TRACE_HASH (CPU non-regression tests): 64-bit FNV-1a hash of the state after
// every pass through Cpu30_DoOp (PC, SR, D0-A7, cycles), written every 2^SHIFT
// passes, together with a hash of the FPU and MMU registers at these points.
// Two deterministic runs (TRACE_MODE in build_options.h: TRACE_HASH, RTC_FIXED,
// NET_OFF, turbo forced off; plus no input) give the same file.
//
// Only TRACE_HASH is a compile-time option (build_options.h); the rest is set through
// environment variables, read on the first call:
//   MVME_TRACE_FILE   output file (default TRACE_FILE_DEFAULT, build_options.h)
//   MVME_TRACE_SHIFT  one check line every 2^SHIFT passes (default TRACE_SHIFT_DEFAULT)
//   MVME_TRACE_REF    reference file (default TRACE_REF_DEFAULT): every written line is compared with it;
//                     on the first difference, message on stderr and the line
//                     "TRACE_HASH: STOP" (breakpoint), then no more comparison
//   MVME_TRACE_FROM   detail window [FROM, TO[ (pass numbers): one line
//   MVME_TRACE_TO     per instruction (registers + disassembly)
//   MVME_TRACE_STOP   (s84) stop after this many passes (to record a new reference)
//   MVME_TRACE_UNTIL  (s84) text seen on the console (SCC1 A, e.g. "login:"): the run
//                     stops at the next check line, so that a new reference ends at a
//                     known point of the boot. Ignored while a reference is compared
//                     (its end decides)
//   MVME_TRACE_SEND   (s84) scripted console input: "expect|send;expect|send…". Each send
//                     is queued on the console input (SCC1 A) when its expect text has
//                     been written on the console, in order (emulation thread: the run
//                     stays deterministic). MVME_TRACE_UNTIL is armed after the last
//                     send. Escapes in SEND and UNTIL: \r \n \s (space) \| \; and \\ (backslash)
//                     e.g. OS-9: "147-Bug>|g\r;RomBug:|hs\r" (prompts to check)
//   MVME_TRACE_EXIT   (s84) 1: quit the emulator when the run is decided: end of the
//                     reference reached (exit code 0), first divergence (exit code 1),
//                     MVME_TRACE_STOP or MVME_TRACE_UNTIL reached (0). Unset: the
//                     emulation goes on (interactive use, breakpoint on "TRACE_HASH: STOP")
//   MVME_TRACE_FAST   (s84, TRACE_MODE only) 1: no real-time pacing of the 1 ms slices.
//                     The time base is fixed (cycles160k = freq / 160000) and every
//                     device follows CPU cycles, so the trace is the same; the run is
//                     only limited by the host (about 3x faster at 200 MHz)
// The reference and the compared run must use the same SHIFT/FROM/TO,
// and FILE must never name the REF file.
// Regression script: tools/regress.sh (s84).
//
#ifdef TRACE_HASH
static bool        th_ready = false;
static uint64_t    th_shift = TRACE_SHIFT_DEFAULT, th_from = 0, th_to = 0, th_mask;
static const char *th_file = TRACE_FILE_DEFAULT;          // build_options.h
static const char *th_refname = TRACE_REF_DEFAULT;

static FILE    *th_fd = NULL;
static FILE    *th_ref = NULL;
static bool     th_ref_on = false;          // comparison active
static uint64_t th_line = 0;
static uint64_t th_n = 0;                   // passes through Cpu30_DoOp since start
static uint64_t th_h = 0xcbf29ce484222325ULL;
static uint64_t th_stop = 0;                // MVME_TRACE_STOP (0: none)
static bool     th_exit = false;            // MVME_TRACE_EXIT
static volatile int th_result = -1;         // -1 running, 0 passed / stopped, 1 divergence
static uint64_t th_t0 = 0;                  // host time at the first pass (ns)
static const char *th_until = NULL;         // MVME_TRACE_UNTIL
static size_t   th_um = 0;                  // characters of th_until matched so far
static bool     th_until_hit = false;
#define TH_SEND_MAX 8
static char     th_expect[TH_SEND_MAX][64];  // MVME_TRACE_SEND, unescaped
static char     th_send[TH_SEND_MAX][64];
static int      th_ns = 0, th_si = 0;       // pairs, next pair to wait for
static size_t   th_sm = 0;                  // characters of th_expect[th_si] matched
static char     th_until_buf[64];

// s84: copy src (up to the stop character, or the end) into dst with the escapes of
// MVME_TRACE_SEND; returns the position after the stop character (or the end)
static const char *th_unescape(const char *src, char stop, char *dst, size_t size) {
    size_t n = 0;
    while (*src && *src != stop) {
        char c = *src++;
        if (c == '\\' && *src) {
            c = *src++;
            if (c == 'r') c = '\r';
            else if (c == 'n') c = '\n';
            else if (c == 's') c = ' ';
        }
        if (n + 1 < size) dst[n++] = c;
    }
    dst[n] = 0;
    return *src ? src + 1 : src;
}

static void th_parse_send(const char *v) {
    while (*v && th_ns < TH_SEND_MAX) {
        v = th_unescape(v, '|', th_expect[th_ns], sizeof(th_expect[0]));
        v = th_unescape(v, ';', th_send[th_ns], sizeof(th_send[0]));
        if (th_expect[th_ns][0])
            th_ns++;
    }
}

// one pattern step: true when pat is fully matched (naive restart, enough for prompts)
static bool th_match(const char *pat, size_t *m, char c) {
    if (c == pat[*m]) {
        if (pat[++*m] == 0) {
            *m = 0;
            return true;
        }
    } else {
        *m = (c == pat[0]) ? 1 : 0;
    }
    return false;
}

// s84: run decided. With MVME_TRACE_EXIT the emulation thread stops (th_result >= 0
// parks it) and SDL_AppIterate quits with the matching exit code.
static void th_finish(int result, const char *what) {
    if (th_result >= 0) return;
    double s = (double)(SDL_GetTicksNS() - th_t0) / 1e9;
    fprintf(stderr, "TRACE_HASH: %s after %llu passes, %llu lines compared, %.1f s host time (%.1f MIPS)\n",
            what, (unsigned long long)th_n, (unsigned long long)th_line, s,
            s > 0 ? (double)th_n / s / 1e6 : 0.0);
    if (th_fd && th_fd != stderr) fflush(th_fd);
    if (th_exit) th_result = result;
}

// -1 while the run goes on (or without MVME_TRACE_EXIT), else the exit code
int System_TraceResult(void) {
    return th_result;
}

// s84: every character written on the console (Terminal_Send of SCC1 A, emulation
// thread: deterministic), for MVME_TRACE_UNTIL
void System_TraceConsole(char c) {
    if (!th_ready)
        return;
    if (th_si < th_ns) {                        // scripted input first, in order
        if (th_match(th_expect[th_si], &th_sm, c)) {
            fprintf(stderr, "TRACE_HASH: send %d at pass %llu after \"%s\"\n",
                    th_si + 1, (unsigned long long)th_n, th_expect[th_si]);
            for (const char *p = th_send[th_si]; *p; p++)
                Terminal_Input(&System.TermA, (uint8_t)*p);
            th_si++;
        }
        return;
    }
    if (th_until == NULL || th_until_hit)
        return;
    if (th_match(th_until, &th_um, c)) {
        th_until_hit = true;
        fprintf(stderr, "TRACE_HASH: \"%s\" seen on the console at pass %llu\n",
                th_until, (unsigned long long)th_n);
    }
}


static void th_config(void) {
    const char *v;
    if ((v = getenv("MVME_TRACE_SHIFT")) && *v) th_shift = strtoull(v, NULL, 0);
    if ((v = getenv("MVME_TRACE_FROM"))  && *v) th_from  = strtoull(v, NULL, 0);
    if ((v = getenv("MVME_TRACE_TO"))    && *v) th_to    = strtoull(v, NULL, 0);
    if ((v = getenv("MVME_TRACE_FILE"))  && *v) th_file  = v;
    if ((v = getenv("MVME_TRACE_REF"))   && *v) th_refname = v;
    if ((v = getenv("MVME_TRACE_STOP"))  && *v) th_stop  = strtoull(v, NULL, 0);
    if ((v = getenv("MVME_TRACE_EXIT"))  && *v) th_exit  = atoi(v) != 0;
    if ((v = getenv("MVME_TRACE_UNTIL")) && *v) {
        th_unescape(v, 0, th_until_buf, sizeof(th_until_buf));
        th_until = th_until_buf;
    }
    if ((v = getenv("MVME_TRACE_SEND"))  && *v) th_parse_send(v);
    th_t0 = SDL_GetTicksNS();
    if (th_shift > 62) th_shift = 62;
    th_mask = (1ULL << th_shift) - 1;
    fprintf(stderr, "TRACE_HASH shift=%llu from=%llu to=%llu stop=%llu exit=%d file=%s ref=%s\n",
            (unsigned long long)th_shift, (unsigned long long)th_from, (unsigned long long)th_to,
            (unsigned long long)th_stop, th_exit ? 1 : 0, th_file, th_refname ? th_refname : "-");
    static char th_alt[1024];
    if (th_refname && strcmp(th_refname, th_file) == 0) {   // never overwrite the reference
        snprintf(th_alt, sizeof(th_alt), "%s.cur", th_file);
        th_file = th_alt;
        fprintf(stderr, "TRACE_HASH: FILE == REF, trace written to %s\n", th_file);
    }
    char xpath[1024];
    th_fd = fopen(expandPathOr(th_file, xpath), "w");
    if (th_fd == NULL) {
        fprintf(stderr, "TRACE_HASH: cannot create %s, output on stderr\n", th_file);
        th_fd = stderr;
    }
    if (th_refname) {
        th_ref = fopen(expandPathOr(th_refname, xpath), "r");
        if (th_ref == NULL)
            fprintf(stderr, "TRACE_HASH: reference %s not found, no comparison\n", th_refname);
        th_ref_on = (th_ref != NULL);
    }
    th_ready = true;
}

// s84: per-instruction state hash in 4 independent FNV-1a lanes (two 32-bit values per
// 64-bit step), combined into th_h only at check lines. One chain of 19 dependent
// multiplies per instruction cost about a third of the run time; the lanes cut the
// dependency to 3 multiplies. The h= values differ from the single-lane hash of the
// references recorded before s84 (ref5): n, cyc, pc, sr and x= are unchanged.
static uint64_t th_lane[4] = { 0xcbf29ce484222325ULL, 0x84222325cbf29ce4ULL, 0x9ce484222325cbf2ULL, 0x2325cbf29ce48422ULL };
#define TH_P 0x100000001b3ULL
static inline void th_lanes_mix(const MC680x0 *c) {
    uint64_t l0 = th_lane[0], l1 = th_lane[1], l2 = th_lane[2], l3 = th_lane[3];
    l0 = (l0 ^ c->PC ^ ((uint64_t)c->SR.sr << 32)) * TH_P;
    l1 = (l1 ^ c->R[0].l ^ ((uint64_t)c->R[1].l << 32)) * TH_P;
    l2 = (l2 ^ c->R[2].l ^ ((uint64_t)c->R[3].l << 32)) * TH_P;
    l3 = (l3 ^ System.cycles) * TH_P;
    l0 = (l0 ^ c->R[4].l ^ ((uint64_t)c->R[5].l << 32)) * TH_P;
    l1 = (l1 ^ c->R[6].l ^ ((uint64_t)c->R[7].l << 32)) * TH_P;
    l2 = (l2 ^ c->R[8].l ^ ((uint64_t)c->R[9].l << 32)) * TH_P;
    l3 = (l3 ^ c->R[10].l ^ ((uint64_t)c->R[11].l << 32)) * TH_P;
    l0 = (l0 ^ c->R[12].l ^ ((uint64_t)c->R[13].l << 32)) * TH_P;
    l1 = (l1 ^ c->R[14].l ^ ((uint64_t)c->R[15].l << 32)) * TH_P;
    th_lane[0] = l0; th_lane[1] = l1; th_lane[2] = l2; th_lane[3] = l3;
}

void Trace_MixCpu(const CPU30 *c30) { if (th_ready) th_lanes_mix(&c30->Cpu); }

static void th_emit(const char *line) {
    fputs(line, th_fd);
    fflush(th_fd);
    if (!th_ref_on) return;
    char ref[512];
    th_line++;
    if (fgets(ref, sizeof(ref), th_ref) == NULL) {
        fprintf(stderr, "TRACE_HASH: end of the reference at line %llu, no divergence\n",
                (unsigned long long)th_line);
        th_ref_on = false;
        th_line--;                                  // lines actually compared
        th_finish(0, "PASS");
        return;
    }
    if (strcmp(ref, line) != 0) {
        fprintf(stderr, "TRACE_HASH: divergence line %llu\n  ref : %s  cur : %s",
                (unsigned long long)th_line, ref, line);
        fprintf(stderr, "TRACE_HASH: STOP\n");            // <- breakpoint here
        th_ref_on = false;
        th_finish(1, "FAIL");
    }
}

void trace_hash_step(void) {
    if (!th_ready) th_config();
    if (th_result >= 0) return;                 // decided: nothing more is written
    const MC680x0 *c = &CPU0->Cpu;
    char line[512];
    th_lanes_mix(c);
    ++th_n;
    if ((th_n >= th_from) && (th_n < th_to)) {
        char dis[256];
        Cpu30_Disassemble(c->savedPC, c->fc, dis, true);       // instruction just executed
        snprintf(line, sizeof(line),
                 "d n=%llu cyc=%llu st=%d pc=%08X sr=%04X "
                 "D=%08X %08X %08X %08X %08X %08X %08X %08X "
                 "A=%08X %08X %08X %08X %08X %08X %08X %08X | %08X %s\n",
                 (unsigned long long)th_n, (unsigned long long)System.cycles, (int)c->state,
                 c->PC, c->SR.sr,
                 c->R[0].l, c->R[1].l, c->R[2].l, c->R[3].l, c->R[4].l, c->R[5].l, c->R[6].l, c->R[7].l,
                 c->R[8].l, c->R[9].l, c->R[10].l, c->R[11].l, c->R[12].l, c->R[13].l, c->R[14].l, c->R[15].l,
                 c->savedPC, dis);
        th_emit(line);
    }
    if ((th_n & th_mask) == 0) {
        th_h = th_lane[0] ^ (th_lane[1] * 3) ^ (th_lane[2] * 5) ^ (th_lane[3] * 7);
        uint64_t hx = 0xcbf29ce484222325ULL;            // FPU, MMU, stacks: only at check points
        for (int i = 0; i < 8; i++) {
            hx = (hx ^ CPU0->Fpu.X[i].m) * 0x100000001b3ULL;
            hx = (hx ^ CPU0->Fpu.X[i].se) * 0x100000001b3ULL;
        }
        hx = (hx ^ CPU0->Fpu.FPCR.l) * 0x100000001b3ULL;
        hx = (hx ^ CPU0->Fpu.FPSR.l) * 0x100000001b3ULL;
        hx = (hx ^ c->TC.l) * 0x100000001b3ULL;
        hx = (hx ^ c->CRP.qw) * 0x100000001b3ULL;
        hx = (hx ^ c->SRP.qw) * 0x100000001b3ULL;
        for (int i = 16; i < 19; i++)
            hx = (hx ^ c->R[i].l) * 0x100000001b3ULL;
        snprintf(line, sizeof(line), "n=%llu cyc=%llu pc=%08X sr=%04X h=%016llX x=%016llX\n",
                 (unsigned long long)th_n, (unsigned long long)System.cycles,
                 c->PC, c->SR.sr, (unsigned long long)th_h, (unsigned long long)hx);
        th_emit(line);
        if (th_until_hit && !th_ref_on)
            th_finish(0, "UNTIL reached");
    }
    if (th_stop && th_n >= th_stop) {
        if (th_ref_on) {                        // comparing: did the reference end here too?
            int ch = fgetc(th_ref);
            if (ch == EOF) {
                th_ref_on = false;
                th_finish(0, "PASS");
            } else {
                ungetc(ch, th_ref);
                fprintf(stderr, "TRACE_HASH: MVME_TRACE_STOP before the end of the reference\n");
                th_finish(1, "FAIL (stop before the end of the reference)");
            }
        } else {
            th_finish(0, "STOP reached");
        }
    }
}

// s94: the counters and the hash go on after a load: the check lines are those of an
// uninterrupted run, and the lines of the reference before the snapshot are skipped
void Trace_Snapshot(SNAP *s) {
    struct { uint64_t n, lane[4]; int si; size_t sm, um; } v;
    memset(&v, 0, sizeof(v));
    v.n = th_n; memcpy(v.lane, th_lane, sizeof(th_lane)); v.si = th_si; v.sm = th_sm; v.um = th_um;
    if (!Snapshot_Optional(s, "TRACE", &v, sizeof(v)) || Snapshot_Mode(s) != SNAP_LOAD) return;
    if (!th_ready) th_config();
    th_n = v.n; memcpy(th_lane, v.lane, sizeof(th_lane)); th_si = v.si; th_sm = v.sm; th_um = v.um;
    char ref[512];
    uint64_t skipped = 0;
    while (th_ref_on && skipped < (th_n >> th_shift) && fgets(ref, sizeof(ref), th_ref)) skipped++;
    fprintf(stderr, "TRACE_HASH: going on from pass %llu, %llu reference lines skipped\n",
            (unsigned long long)th_n, (unsigned long long)skipped);
}
// MVME_SNAP_SAVE="passes|name": snapshot at the first end of slice after this pass, then the run goes on
static void trace_snap_save(void) {
    static uint64_t at = 0;
    static const char *name = NULL;
    static bool read = false;
    if (!read) {
        read = true;
        const char *v = getenv("MVME_SNAP_SAVE");
        if (v && strchr(v, '|')) { at = strtoull(v, NULL, 0); name = strchr(v, '|') + 1; }
    }
    if (name && th_n >= at) {
        char m[1400];
        Snapshot_Save(name, m, sizeof(m));
        fprintf(stderr, "TRACE_HASH: snapshot at pass %llu\n", (unsigned long long)th_n);
        name = NULL;
    }
}
#else
void Trace_Snapshot(SNAP *s) { (void)s; }
int System_TraceResult(void) {
    return -1;
}
void System_TraceConsole(char c) {
    (void)c;
}
#endif
//################
//#
//#    Emulation thread
//#
//################
//
// Slices of 1 ms nominal (N = System.freq / 1000 cycles).
//
// Normal mode: wait until the deadline of each slice (SDL_DelayNS, wake-up drift
//   is compensated by the deadline); more than 30 ms late: resynchronise without
//   catching up. Fixed time base: cycles160k = freq / 160000, as before the
//   thread (deterministic).
//
// Turbo mode: no wait while the processor is working. If more than half of the
//   slice was spent in STOP, pace as in normal mode (1 ms deadlines with catch-up),
//   unless a SCSI command is in progress (waiting for the emulated disk, not idle):
//   never slower than System.freq, and no idle spinning of the host. The time base
//   is locked to real time: the PCC ticks actually produced are counted, and
//   cycles160k for the next slice is chosen to produce the elapsed real time plus
//   half of the accumulated error. NetBSD time thus stays real time, without long
//   term drift, whatever the speed (STOP counts 1200 cycles per pass: a simple
//   frequency measurement does not work).
//
#define EMU_SLICE_NS     1000000ULL         // 1 ms
#define EMU_MAX_LATE_NS 30000000ULL         // 30 ms
#define EMU_MEASURE_NS 1000000000ULL        // display: 1 s
#define EMU_TICK_NS          6250ULL        // tick PCC 160 kHz
#define EMU_MAX_ERR_TICKS  160000LL         // error > 1 s: resynchronise instead of catching up

static SDL_Thread   *emu_thread = NULL;
static SDL_Mutex    *emu_lock = NULL;
static SDL_Condition *emu_cond = NULL;
static SDL_AtomicInt emu_pause_req;
static volatile bool emu_quit = false;
static bool         emu_paused = false;     // protected by emu_lock
static int          emu_pause_depth = 0;    // main thread only

static int SDLCALL emu_main(void *arg) {
    (void)arg;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);    // fewer wake-up delays
    PCC     *pcc = &System.Io.Pcc;
    uint64_t now = SDL_GetTicksNS();
    uint64_t next = now;
    bool     turbo = false;
    DWORD    f_cur = System.freq;               // nominal frequency of the current slices
    // turbo time base control
    uint64_t t_ref = now, t_prev = now;     // real time origin, start of the slice
    int64_t  ticks_done = 0;                // PCC ticks produced since t_ref
    // display
    uint64_t m_t = now, m_c = System.cycles, m_s = System.stop_cycles, m_i = System.instructions;
    // s84: MVME_TRACE_FAST, deterministic runs only (see TRACE_HASH above)
    bool     no_pace = false;
#ifdef TRACE_MODE
    const char *fv = getenv("MVME_TRACE_FAST");
    no_pace = (fv != NULL) && (atoi(fv) != 0);
    if (no_pace)
        fprintf(stderr, "TRACE_MODE: MVME_TRACE_FAST, no real-time pacing\n");
#endif

    while (!emu_quit) {
        if (System_TraceResult() >= 0) {    // s84: trace run decided, waiting for the quit
            SDL_DelayNS(2000000);
            continue;
        }
        if (SDL_GetAtomicInt(&emu_pause_req)) {
            SDL_LockMutex(emu_lock);
            emu_paused = true;
            SDL_BroadcastCondition(emu_cond);
            while (SDL_GetAtomicInt(&emu_pause_req) && !emu_quit)
                SDL_WaitCondition(emu_cond, emu_lock);
            emu_paused = false;
            SDL_UnlockMutex(emu_lock);
            // resume: no catch-up
            f_cur = 0;                      // s94: nominal time base set again (a snapshot may have been loaded)
            now = next = t_ref = t_prev = m_t = SDL_GetTicksNS();
            ticks_done = 0;
            m_c = System.cycles; m_s = System.stop_cycles; m_i = System.instructions;
            continue;
        }

        // effective turbo: off while the processor runs 147Bug, which measures the frequency
        // and watches the MK48T02 clock by counting loops: its ROM (FF800000-FF83FFFF), and
        // the code it copies into low RAM (the frequency measurement runs on its stack, around
        // $3B00): supervisor PC below $8000, where the NetBSD kernel never executes
        // (tested once per 1 ms slice: no cost in the instruction loop)
        DWORD pc = CPU0->Cpu.PC;
        // (s80: not once Linux is loaded, its kernel text starts at $2000)
        bool in_bug = ((pc >= 0xFF800000) && (pc < 0xFF840000)) ||
                      ((pc < 0x8000) && (CPU0->Cpu.SR.sr & 0x2000) && !System.linuxRunning);
        bool want = System.turbo && !in_bug;
        // nominal frequency of the slice: capped while 147Bug runs (see BUG_FREQ_MAX)
        DWORD fnom = System.freq;
#if defined(BUG_FREQ_MAX) && !defined(TRACE_MODE)
        if (in_bug && fnom > BUG_FREQ_MAX)
            fnom = BUG_FREQ_MAX;
#endif
#ifdef TRACE_MODE
        want = false;                       // deterministic run: fixed nominal time base
#endif
        if (want != turbo || fnom != f_cur) {   // mode or nominal frequency change
            turbo = want;
            f_cur = fnom;
            now = next = t_ref = t_prev = SDL_GetTicksNS();
            ticks_done = 0;
            if (!turbo)
                System_SetTimeBase((int)(fnom / 160000));           // fixed nominal time base
        }

        // debugger: stopped -> sleep without emulating (as in System_Pause: no catch-up on
        // resume, emulated time only stops), tracing or breakpoints -> debug loop
        int dmode = Dbg_SliceMode();
        if (dmode == DBG_SLICE_HALT) {
            Dbg_Park(true);
            SDL_DelayNS(2000000);
            now = next = t_ref = t_prev = m_t = SDL_GetTicksNS();
            ticks_done = 0;
            m_c = System.cycles; m_s = System.stop_cycles; m_i = System.instructions;
            System.mhz_x10 = 0;                 // title: nothing runs
            System.mips_x100 = 0;
            System.load_pct = 0;
            continue;
        }
        Dbg_Park(false);

        int64_t  slice = (int64_t)(fnom / 1000);
        int      c160k = pcc->cycles160k;
        int64_t  tc0   = pcc->tcycles;
        uint64_t c0    = System.cycles;
        uint64_t s0    = System.stop_cycles;
        bool     io0   = System.Io.Scsi.active;     // SCSI command in progress at the start of the slice

        if (Smp.n > 1)                      // s95: several CPUs, in turn
            Smp_Run(slice, dmode == DBG_SLICE_DEBUG);
        else if (dmode == DBG_SLICE_DEBUG)
            Cpu30_RunForDebug(CPU0, slice);
        else
            Cpu30_RunFor(CPU0, slice);

        if (System.sysreset_req) {          // SYSRESET (VMEchip SRESET) during the slice
            System.sysreset_req = false;
            fprintf(stderr, "SYSRESET: board reset\n");
            Io_Reset();                     // PCC, VMEchip, SCC (as the RESET switch)
            System_Reset();                 // CPU (vectors from the ROM), LANCE, SCSI
        }

#ifdef TRACE_HASH
        trace_snap_save();                  // s94: MVME_SNAP_SAVE
#endif

        uint64_t dc = System.cycles - c0;
        uint64_t ds = System.stop_cycles - s0;
        now = SDL_GetTicksNS();

        if (!turbo && no_pace) {
            next = now;                             // s84: MVME_TRACE_FAST
        } else if (!turbo) {
            next += EMU_SLICE_NS;
            if (next > now) {
                SDL_DelayNS(next - now);
                now = SDL_GetTicksNS();
            } else if (now - next > EMU_MAX_LATE_NS) {
                next = now;                         // too late: resynchronise
            }
        } else {
            // ticks actually produced during the slice (c160k constant during Cpu30_RunFor)
            ticks_done += (tc0 + (int64_t)dc - pcc->tcycles) / c160k;

            // STOP during a SCSI command: the processor waits for the emulated disk, which
            // advances with the STOP passes (Scsi_DoTimer, 8 cycles per pass). This is not
            // idle time: no nominal pacing, otherwise I/O phases (make depend) run at nominal
            // real-time speed and turbo gives them nothing.
            // s72: same for a serial transmission in progress: the driver refills the one-byte
            // transmit buffer from its TxIP interrupt within one character time; at nominal
            // speed it is too slow and the console ran at about a third of SERIAL_BAUD.
            // s73: also while a serial channel receives, and while the LANCE sends or receives
            // a frame or host frames wait for it (network throughput).
            bool io_wait = io0 || System.Io.Scsi.active || Serials_Busy() || Lance_Busy() || Smp_Busy(dc);
            if ((ds * 2 > dc) && !io_wait) {
                // mostly in STOP: at least the nominal speed, as in normal mode.
                // Sleep until the deadline; if the wake-up is late (macOS coalesces
                // timers, App Nap), the next slices run back to back without waiting
                // until caught up: never less than System.freq.
                next += EMU_SLICE_NS;
                if (next > now) {
                    SDL_DelayNS(next - now);
                    now = SDL_GetTicksNS();
                } else if (now - next > EMU_MAX_LATE_NS) {
                    next = now;
                }
            } else {
                next = now;                         // busy: faster than nominal, no credit
            }

            int64_t ticks_real = (int64_t)((now - t_ref) / EMU_TICK_NS);
            int64_t err = ticks_real - ticks_done;  // > 0: NetBSD behind real time
            // s78: guest time ahead of real time by more than 1 ms. Each slice produces at
            // least one PCC tick (6.25 us), so very short back-to-back slices (mostly STOP,
            // but io_wait set) pushed the guest clock ahead without limit (Linux idle: 10 s
            // of `sleep` in 1 s). Wait for real time instead (at most 1 ms per slice).
            if (err < -(int64_t)(EMU_SLICE_NS / EMU_TICK_NS)) {
                uint64_t ahead = (uint64_t)(-err) * EMU_TICK_NS;
                SDL_DelayNS(ahead < EMU_SLICE_NS ? ahead : EMU_SLICE_NS);
                now = SDL_GetTicksNS();
                ticks_real = (int64_t)((now - t_ref) / EMU_TICK_NS);
                err = ticks_real - ticks_done;
                next = now;
            }
            if (err > EMU_MAX_ERR_TICKS || err < -EMU_MAX_ERR_TICKS) {
                t_ref = now;                        // large discontinuity: resynchronise
                ticks_done = 0;
                err = 0;
            }
            // ticks to produce in the next slice: duration of this one + half of the error
            int64_t dt_ticks = (int64_t)((now - t_prev) / EMU_TICK_NS);
            int64_t want = dt_ticks + err / 2;
            if (want < 1) want = 1;
            int64_t nc = slice / want;
            if (nc < 1) nc = 1;
            if (nc > 0x7FFFFFFF) nc = 0x7FFFFFFF;
            System_SetTimeBase((int)nc);
        }
        t_prev = now;

        // display: MHz outside STOP, MIPS and load, per real second
        if (now - m_t >= EMU_MEASURE_NS) {
            double dt = (double)(now - m_t);
            double total = (double)(System.cycles - m_c);
            double busy = total - (double)(System.stop_cycles - m_s);
            System.mhz_x10   = (DWORD)(busy * 1e9 / dt / 1e5);
            System.load_pct  = (total > 0) ? (DWORD)(busy * 100.0 / total + 0.5) : 0;
            System.mips_x100 = (DWORD)((double)(System.instructions - m_i) * 1e9 / dt / 1e4);
            m_t = now;
            m_c = System.cycles; m_s = System.stop_cycles; m_i = System.instructions;
        }
    }
    return 0;
}

void System_StartEmu(void) {
    if (emu_thread) return;
    emu_lock = SDL_CreateMutex();
    emu_cond = SDL_CreateCondition();
    SDL_SetAtomicInt(&emu_pause_req, 0);
    emu_quit = false;
    emu_paused = false;
    emu_pause_depth = 0;
    emu_thread = SDL_CreateThread(emu_main, "mvme147-cpu", NULL);
    if (!emu_thread)
        fprintf(stderr, "Emulation thread: %s\n", SDL_GetError());
}

void System_StopEmu(void) {
    if (!emu_thread) return;
    SDL_LockMutex(emu_lock);
    emu_quit = true;
    SDL_BroadcastCondition(emu_cond);
    SDL_UnlockMutex(emu_lock);
    SDL_WaitThread(emu_thread, NULL);
    emu_thread = NULL;
    SDL_DestroyCondition(emu_cond);
    SDL_DestroyMutex(emu_lock);
    emu_cond = NULL;
    emu_lock = NULL;
}

// To be called from the main thread around any action that changes the
// emulation state (config, disks, reset, debugger). Can be nested.
void System_Pause(void) {
    if (!emu_thread) return;
    if (emu_pause_depth++ > 0) return;
    SDL_LockMutex(emu_lock);
    SDL_SetAtomicInt(&emu_pause_req, 1);
    while (!emu_paused)
        SDL_WaitCondition(emu_cond, emu_lock);
    SDL_UnlockMutex(emu_lock);
}

void System_Resume(void) {
    if (!emu_thread || emu_pause_depth == 0) return;
    if (--emu_pause_depth > 0) return;
    SDL_LockMutex(emu_lock);
    SDL_SetAtomicInt(&emu_pause_req, 0);
    SDL_BroadcastCondition(emu_cond);
    SDL_UnlockMutex(emu_lock);
}

// "~" or "~/..." -> $HOME/... (expand: 1024 bytes). Any other path is copied unchanged
// (spaces, $ and wildcards included: wordexp, used before, split or expanded them).
// false if the path starts with "~" and HOME is unknown, or if the result is too long.
bool expandPath(const char *path, char *expand) {
    if ((path[0] == '~') && ((path[1] == '/') || (path[1] == 0))) {
        const char *home = getenv("HOME");
        if ((home == NULL) || (home[0] == 0))
            return false;
        return snprintf(expand, 1024, "%s%s", home, path + 1) < 1024;
    }
    return snprintf(expand, 1024, "%s", path) < 1024;
}

// same, path left unchanged when it cannot be expanded (for fopen / open)
const char *expandPathOr(const char *path, char *expand) {
    if (!expandPath(path, expand))
        snprintf(expand, 1024, "%s", path);
    return expand;
}

bool initSystemConfig(void) {
    System.size_ramIN = 0x01000000;         // 16 MB
    System.size_ramVMEL = 0x00000000;       // 0 MB
    System.syncTime = false;

    System.freq = 33000000;
    System.serial_baud = 19200;
    System.puTest = true;
    System.is68881 = true;
    Net_ConfigDefaults();                   // NET_SLIRP_DHCP, NET_SLIRP_HOSTNAME, NET_HOSTFWD_xxx of net.h
#ifdef MC68882
    System.is68882 = true;      // compile-time default, otherwise the FPU line of the config file
#else
    System.is68882 = false;
#endif
    if (System.configName == NULL) {
        System.configName = malloc(1024);
        const char *env = getenv("MVME_CONFIG");    // s84: per-run configuration file
        if (env && *env) {
            if (!expandPath(env, System.configName))
                snprintf(System.configName, 1024, "%s", env);
        } else if (!expandPath(CONFIG_FILE_DEFAULT, System.configName)) {
            sprintf(System.configName, "%s", CONFIG_FILE_FALLBACK);
        }
    }
    if (System.homePath == NULL) {
        System.homePath = malloc(1024);
        sprintf(System.homePath, "%s", getenv("HOME"));
    }
    return true;
}

static char configBuf[1024];
static size_t configIdx = 0;
static size_t configHigh = 0;

static bool nextByte(FILE *fd, BYTE *chr) {
    if (configIdx == configHigh) {  // should read file ...
        configHigh = fread(configBuf, 1, 1024, fd);
        configIdx = 0;
        if (configHigh == 0) return false;  // end of data
    }
    if (configIdx < configHigh) {
        *chr = configBuf[configIdx++];
        return true;
    } else {
        return false;
    }
}

// s82: whole rest of the line after the keyword (spaces kept, trailing ones removed), for
// the LINUX_CMDLINE line; `param` stops at the first space as before
static char cfgRest[1024];

static bool readLine(FILE *fd, char *word, char *param) {
    int r_idx = 0;
    word[0] = 0x00;
    int w_idx = 0;
    param[0] = 0x00;
    int p_idx = 0;
    bool comment = false;
    bool inword = true;
    bool inparam = false;
    bool finish  = false;
    BYTE byte;
    bool res = false;
    bool isspace = false;
    do {
        if (!nextByte(fd, &byte)) {
            if ((w_idx == 0) && (p_idx == 0)) { // nothing for the next line ...
                res = false;
                finish = true;
                break;
            } else {
                res = true;                    // some stuff read ...
                finish = true;
                break;
            }
        }
        if (byte == 9) byte = 32;
        if (byte == 13) byte = 10;
        if (!comment && !inword && (byte != 10) && ((r_idx > 0) || (byte != 32)) &&
            (r_idx < (int)sizeof(cfgRest) - 1))
            cfgRest[r_idx++] = byte;                // rest of the line (LINUX_CMDLINE)
        if (byte != 32) isspace = false;
        switch (byte) {
            case 10:
            case 13:    // end of line ?
                if ((p_idx == 0) && (w_idx == 0)) { // start of line, continue for next line
                    comment = false;
                } else {
                    if (!comment) {
                        finish = true;
                        res = true;
                    }
                }
                break;
            case ' ':
                if (!isspace) {
                    if (!comment) {
                        if (inword) {   // word finished
                            inword = false;
                            inparam = true;
                        } else {
                            if (inparam) {  // param finished
                                inparam = false;
                            }
                        }
                    }
                    isspace = true;
                }
                break;
            case '#':   // skip comment
                if ((p_idx == 0) && (w_idx == 0) && inword)
                    comment = true;
                break;
            default:
                if (!comment) {
                    if (inword) {
                        word[w_idx++] = byte;
                    }
                    if (inparam) {
                        param[p_idx++] = byte;
                    }
                } else {    // search end of line
                    
                }
                break;
        }
    } while (!finish);
    word[w_idx++] = 0x00;
    param[p_idx++] = 0x00;
    while ((r_idx > 0) && (cfgRest[r_idx - 1] == ' ')) r_idx--;
    cfgRest[r_idx] = 0x00;
    return res;
}

// TRACE_MODE: frozen configuration (build_options.h), applied after every configuration
// load (start-up, UI Load Config) and by the UI, whatever the config file says
void System_TraceConfig(void) {
#ifdef TRACE_MODE
    // s84: only what would make a run non-deterministic is forced here; CPUFREQ, RAM,
    // RAML, ROM banks, RTC_BASE, SERIAL_BAUD and the LINUX_* lines come from the
    // configuration file of each reference (MVME_CONFIG), unless one of the TRACE_*
    // overrides of build_options.h is defined.
#ifdef TRACE_CPUFREQ
    System.freq = TRACE_CPUFREQ * 1000000;         // System.freq is in Hz
#endif
    System.turbo = false;
#ifdef TRACE_ROM_BANK1
    snprintf(System.romFile[0], sizeof(System.romFile[0]), "%s", TRACE_ROM_BANK1);
#endif
#ifdef TRACE_ROM_BANK2
    snprintf(System.romFile[1], sizeof(System.romFile[1]), "%s", TRACE_ROM_BANK2);
#endif
#ifdef TRACE_RTC_BASE
    System.rtcBase = (TRACE_RTC_BASE == 1968) ? 0 : TRACE_RTC_BASE;   // as the RTC_BASE line
#endif
    System.fbWidth = 0;                             // no framebuffer (host events)
    for (int i = 0; i < 7; i++)
        System.scsiMmap[i] = false;                 // disks in RAM: the images are never written
#ifdef TRACE_RAM_KB
    System.size_ramIN = (DWORD)TRACE_RAM_KB * 1024u;
#endif
#ifdef TRACE_RAML_KB
    System.size_ramVMEL = (DWORD)TRACE_RAML_KB * 1024u;
#endif
#ifdef TRACE_SERIAL_BAUD
    System.serial_baud = TRACE_SERIAL_BAUD;
#endif
    TERMINAL *t[4] = { &System.TermA, &System.TermB, &System.TermC, &System.TermD };
    for (int i = 0; i < 4; i++) {                   // SDL only, no pty
        t[i]->isSDL = true;
        t[i]->isPseudo = false;
        t[i]->ptty[0] = 0;
    }
    fprintf(stderr, "TRACE_MODE: %u MHz, RAM %u KB, VME RAM %u KB, serial %u baud, Linux boot %d, turbo off, serials on SDL\n",
            (unsigned)(System.freq / 1000000), (unsigned)(System.size_ramIN / 1024),
            (unsigned)(System.size_ramVMEL / 1024), (unsigned)System.serial_baud, System.linuxBoot ? 1 : 0);
#endif
}

bool loadSystemConfig(char *name) {
    char xname[1024];
    FILE *fd = fopen(expandPathOr(name, xname), "rt");
    System.pasteRate = 100;                         // no PASTE_RATE line (or no file): 100 characters/s
    System.keymap = 0;                              // s85: no KEYMAP line: host layout
    System.keySymbolic = false;                     // s85: no KEY_INPUT line: physical
    if (fd) {
        System.romFile[0][0] = 0;                   // no ROM_BANKx line: empty bank
        System.romFile[1][0] = 0;
        System.dumpConsole[0] = 0;                  // no DUMP_CONSOLE line: no dump
        System.fbWidth = 0;                         // no FRAMEBUFFER line: none
        System.ncpu = 1;                                // no NCPU line: one CPU
        System.smpThreads = false;                      // no SMP_THREADS line: CPUs in turn
        for (int i = 0; i < 7; i++)
            System.scsiMmap[i] = false;             // no SCSIMODE line: RAM copies
        Net_ConfigDefaults();                       // no NET_xxx line: net.h defaults
        Linux_ConfigDefaults();                     // no LINUX_xxx line: build_options.h defaults
        System.rtcFixedDate = 0;                    // no RTC_FIXED_DATE line: RTC_FIXED of build_options.h
        static char lunPath[7][1024];               // LUNn lines: images loaded after the whole file is read
        bool lunSeen[7] = { false };                // (SCSIMODE may come after them)
        char word[1024];
        char param[1024];
        while (readLine(fd, word, param)) {
            if (word[0] && param[0]) {
                if (strcmp("RAM", word) == 0) {
                    System.size_ramIN = (DWORD)strtoul(param, NULL, 10) * 1024u;
                } else if (strcmp("RAML", word) == 0) {
                    System.size_ramVMEL = (DWORD)strtoul(param, NULL, 10) * 1024u;
                } else if (strcmp("NCPU", word) == 0) {       // s95
                    int n = atoi(param);
                    if (n >= 1 && n <= SMP_MAX)
                        System.ncpu = n;
                    else
                        fprintf(stderr, "NCPU %s : 1 to %d expected\n", param, SMP_MAX);
                } else if (strcmp("SMP_THREADS", word) == 0) {        // s98
                    System.smpThreads = atoi(param) != 0;
                } else if (strcmp("CPUFREQ", word) == 0) {
                    System.freq = atoi(param);
                } else if (strcmp("CTRLH", word) == 0) {
                    System.ctrlH_del = atoi(param) ? true : false;
                } else if (strcmp("SERIAL_BAUD", word) == 0) {
                    System.serial_baud = (DWORD)atoi(param);
                } else if (strcmp("TURBO", word) == 0) {
                    System.turbo = atoi(param) ? true : false;
                } else if (strcmp("PUTEST", word) == 0) {
                    System.puTest = atoi(param) ? true : false;
                } else if (strcmp("SYMBOLS", word) == 0) {
                    snprintf(System.symFile, sizeof(System.symFile), "%s", param);
                } else if (strcmp("DUMP_CONSOLE", word) == 0) {  // console output copied to a file
                    snprintf(System.dumpConsole, sizeof(System.dumpConsole), "%s", param);
                } else if (strcmp("FRAMEBUFFER", word) == 0) {  // none or WxHxD
                    Fb_ParseConfig(param);
                } else if (strcmp("RTC_BASE", word) == 0) {    // MK48T02 year base: 1968 (NetBSD), 1970 (Linux), 1900 (OS-9)
                    int b = atoi(param);
                    if (b >= 1900 && b <= 2099) System.rtcBase = (b == 1968) ? 0 : b;
                    else fprintf(stderr, "RTC_BASE %s ignored (1900..2099)\n", param);
                } else if (strcmp("RTC_FIXED_DATE", word) == 0) {  // s84: start date of RTC_FIXED builds
                    // seconds since 1970 (UTC), or YYYY-MM-DD (00:00 UTC); only used with RTC_FIXED
                    int y, mo, d;
                    if (sscanf(param, "%d-%d-%d", &y, &mo, &d) == 3) {
                        struct tm t = { 0 };
                        t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d;
                        System.rtcFixedDate = (long long)timegm(&t);
                    } else {
                        System.rtcFixedDate = atoll(param);
                    }
                    if (System.rtcFixedDate < 0) System.rtcFixedDate = 0;
                } else if (strcmp("LINUX_BOOT", word) == 0) {  // s82: Linux at every reset, no 147Bug
                    System.linuxBoot = atoi(param) ? true : false;
                } else if (strcmp("LINUX_KERNEL", word) == 0) {
                    snprintf(System.linuxKernel, sizeof(System.linuxKernel), "%s", param);
                } else if (strcmp("LINUX_INITRD", word) == 0) {  // none: no initrd
                    snprintf(System.linuxInitrd, sizeof(System.linuxInitrd), "%s",
                             strcasecmp(param, "none") ? param : "");
                } else if (strcmp("LINUX_CMDLINE", word) == 0) { // the whole rest of the line
                    snprintf(System.linuxCmdline, sizeof(System.linuxCmdline), "%s", cfgRest);
                } else if (strcmp("LINUX_MEM_MAX", word) == 0) { // MB, 0 = all the RAM (3 GB max)
                    System.linuxMemMax = (DWORD)strtoul(param, NULL, 10);
                } else if (strcmp("KEYMAP", word) == 0) {      // s85: guest layout host, us, us-mac, fr, fr-mac
                    int k = Fb_KeymapParse(param);
                    if (k >= 0) System.keymap = k;
                    else fprintf(stderr, "KEYMAP %s ignored (host, us, us-mac, fr, fr-mac)\n", param);
                } else if (strcmp("KEY_INPUT", word) == 0) {   // s85: physical or symbolic
                    if (strcmp(param, "symbolic") == 0) System.keySymbolic = true;
                    else if (strcmp(param, "physical") == 0) System.keySymbolic = false;
                    else fprintf(stderr, "KEY_INPUT %s ignored (physical, symbolic)\n", param);
                } else if (strcmp("PASTE_RATE", word) == 0) {  // s83: characters/s, 0 = unlimited
                    System.pasteRate = (DWORD)strtoul(param, NULL, 10);
                } else if (Net_ConfigLine(word, param)) {     // NET_SLIRP_DHCP, NET_SLIRP_HOSTNAME, NET_HOSTFWD_TCP/_UDP
                } else if ((strcmp("ROM_BANK1", word) == 0) || (strcmp("ROM_BANK2", word) == 0)) {
                    int b = word[8] - '1';                     // ROM image file (at most 2 MB)
                    snprintf(System.romFile[b], sizeof(System.romFile[b]), "%s", param);
                } else if (strcmp("FPU", word) == 0) {
                    int m = atoi(param);
                    if ((m == 68881) || (m == 68882))
                        System.is68882 = (m == 68882);
                    else
                        fprintf(stderr, "FPU %s : 68881 ou 68882 attendu\n", param);
                } else if (strcmp("CLOCK", word) == 0) {
                    System.syncTime = atoi(param) ? true : false;
                } else if (strcmp("SCSIBUS", word) == 0) {
                    if (System.cfgRuntime) {            // bus already built: types applied at the next start
                        for (int i = 0; i < 7; i++) {
                            System.Io.ScsiLun[i] = param[i] - '0';
                            System.scsiNextPath[i][0] = 0;
                        }
                    } else {
                        Scsi_SetDevices(param);         // scsi_connect done
                    }
                } else if (strcmp("SCSIMODE", word) == 0) {    // 0 RAM copy, 1 mmap, one digit per lun 0-6
                    for (int i = 0; i < 7 && param[i]; i++)
                        System.scsiMmap[i] = (param[i] == '1');
                } else if (strcmp("SERIAL_A", word) == 0) {
                    fprintf(stderr, "Seen SERIAL_A %s\n", param);
                    System.TermA.isPseudo = (param[0] == '1') ? true : false;
                    System.TermA.isSDL = (param[1] == '1') ? true : false;
                    if (strlen(param) > 2) {
                        strcpy(System.TermA.ptty, &param[2]);
                    } else {
                        System.TermA.ptty[0] = 0x00;
                    }
                    fprintf(stderr, " used as %d %d %s\n", System.TermA.isPseudo ? 1 : 0, System.TermA.isSDL ? 1 : 0, System.TermA.ptty);
                } else if (strcmp("SERIAL_B", word) == 0) {
                    System.TermB.isPseudo = (param[0] == '1') ? true : false;
                    System.TermB.isSDL = (param[1] == '1') ? true : false;
                    if (strlen(param) > 2) {
                        strcpy(System.TermB.ptty, &param[2]);
                    } else {
                        System.TermB.ptty[0] = 0x00;
                    }
                } else if (strcmp("SERIAL_C", word) == 0) {
                    System.TermC.isPseudo = (param[0] == '1') ? true : false;
                    System.TermC.isSDL = (param[1] == '1') ? true : false;
                    if (strlen(param) > 2) {
                        strcpy(System.TermC.ptty, &param[2]);
                    } else {
                        System.TermC.ptty[0] = 0x00;
                    }
                } else if (strcmp("SERIAL_D", word) == 0) {
                    System.TermD.isPseudo = (param[0] == '1') ? true : false;
                    System.TermD.isSDL = (param[1] == '1') ? true : false;
                    if (strlen(param) > 2) {
                        strcpy(System.TermD.ptty, &param[2]);
                    } else {
                        System.TermD.ptty[0] = 0x00;
                    }
                } else if ((strncmp("LUN", word, 3) == 0) && (word[3] >= '0') && (word[3] <= '6') && (word[4] == 0)) {
                    int lun = word[3] - '0';
                    snprintf(lunPath[lun], sizeof(lunPath[lun]), "%s", param);
                    lunSeen[lun] = true;
                } else if (strncmp("BRAM", word, 4) == 0) {
                    int k = word[4] - '0';
                    if (k > 9) k -= 7;
                    k <<= 8;
                    int j = 0;
                    for (int i=0; i < 256; i++) {
                        BYTE a = param[j++] - '0';
                        if (a > 9) a -= 7;
                        BYTE b = param[j++] - '0';
                        if (b > 9) b -= 7;
                        if (k < 4088)
                            System.Io.bram[k++] = (a<<4) | b;
                    }
                } else {
                    fprintf(stderr, "unknown config param %s : %s\n", word, param);
                }
            }
        }
        System_TraceConfig();                       // TRACE_MODE only (before the clock: year base; SCSIMODE)
        for (int lun = 0; lun < 7; lun++) {         // images, with the SCSIMODE of the file
            if (!lunSeen[lun])
                continue;
            const char *param = lunPath[lun];
            if (!System.cfgRuntime) {
                Scsi_LoadDevice(lun, param);
            } else if ((System.Io.ScsiLun[lun] != 0) && (Scsi_DeviceType(lun) == System.Io.ScsiLun[lun])) {
                if (strcmp(Scsi_PathPtr(lun, true), param) != 0)    // same image: kept (unsaved changes)
                    Scsi_LoadDevice(lun, param);
            } else {
                strncpy(System.scsiNextPath[lun], param, sizeof(System.scsiNextPath[lun]) - 1);
            }
        }
        if (System.configName != name)
            strncpy(System.configName, name, 1023);
        Net_ConfigCheck();                          // Load Config: network changes wait for the next start
        if (System.syncTime)
            Io_Clock_Sync();
        fprintf(stderr, "config %s loaded\n", name);
        return true;
    }

    return false;
}

bool saveSystemConfig(char *name) {
    char xname[1024];
    FILE *fd = fopen(expandPathOr(name, xname), "wt");
    if (fd) {
        fprintf(fd, "# Config file for MVME/147 Emulator\n");
        
        fprintf(fd, "# Ram from 0x00000000 up to 0x01000000\n");
        fprintf(fd, "RAM %u\n", System.size_ramIN/1024);

        fprintf(fd, "# VME Ram from Ram up to 0xE0000000\n");
        fprintf(fd, "RAML %u\n", System.size_ramVMEL/1024);

        fprintf(fd, "# 68030 Frequency\n");
        fprintf(fd, "CPUFREQ %d\n", System.freq);

        fprintf(fd, "# Turbo : maximum speed (timers follow the effective frequency)\n");
        fprintf(fd, "TURBO %d\n", System.turbo ? 1 : 0);

        char fbuf[32];
        Fb_FormatConfig(fbuf, sizeof(fbuf), System.fbWidth, System.fbHeight, System.fbDepth);
        fprintf(fd, "# Framebuffer after the RAM (EMFB FFFE8000, EMKM FFFE9000): none or WxHxD (D = 8, 16, 32)\n");
        fprintf(fd, "FRAMEBUFFER %s\n", fbuf);

        fprintf(fd, "# 147Bug confidence test at power up and RESET (PCC PURESET)\n");
        fprintf(fd, "PUTEST %d\n", System.puTest ? 1 : 0);

        if (System.symFile[0]) {
            fprintf(fd, "# Debugger: kernel symbols (GNU ld map file of the kernel)\n");
            fprintf(fd, "SYMBOLS %s\n", System.symFile);
        }
        if (System.dumpConsole[0]) {
            fprintf(fd, "# Debugger: copy of the console output (SCC1 A) to a file, rewritten at each start\n");
            fprintf(fd, "DUMP_CONSOLE %s\n", System.dumpConsole);
        }

        fprintf(fd, "# ROM banks: FF800000 (147Bug) and FFA00000 (secondary), image files of at most 2 MB\n");
        fprintf(fd, "# (no line: empty bank, reads FF)\n");
        if (System.romFile[0][0]) fprintf(fd, "ROM_BANK1 %s\n", System.romFile[0]);
        if (System.romFile[1][0]) fprintf(fd, "ROM_BANK2 %s\n", System.romFile[1]);

        Net_ConfigSave(fd);

        fprintf(fd, "# MK48T02 year base: 1968 (NetBSD/mvme68k), 1970 (Linux), 1900 (OS-9), or any year\n");
        fprintf(fd, "RTC_BASE %d\n", System.rtcBase ? System.rtcBase : 1968);
        if (System.rtcFixedDate) {                  // s84: only for RTC_FIXED / TRACE_MODE builds
            fprintf(fd, "# start date of the clock in RTC_FIXED / TRACE_MODE builds (seconds since 1970, UTC)\n");
            fprintf(fd, "RTC_FIXED_DATE %lld\n", System.rtcFixedDate);
        }

        fprintf(fd, "# Linux loader: LINUX_BOOT 1 = Linux at every reset without 147Bug; kernel = vmlinux\n");
        fprintf(fd, "# (uncompressed ELF); initrd or none; LINUX_CMDLINE takes the rest of the line;\n");
        fprintf(fd, "# LINUX_MEM_MAX in MB, 0 = all the RAM (capped at 3 GB)\n");
        fprintf(fd, "LINUX_BOOT %d\n", System.linuxBoot ? 1 : 0);
        if (System.linuxKernel[0])
            fprintf(fd, "LINUX_KERNEL %s\n", System.linuxKernel);
        fprintf(fd, "LINUX_INITRD %s\n", System.linuxInitrd[0] ? System.linuxInitrd : "none");
        if (System.linuxCmdline[0])
            fprintf(fd, "LINUX_CMDLINE %s\n", System.linuxCmdline);
        fprintf(fd, "LINUX_MEM_MAX %u\n", (unsigned)System.linuxMemMax);

        fprintf(fd, "# Framebuffer paste (Ctrl+Shift+V) in characters per second, 0 = unlimited\n");
        fprintf(fd, "# (X11: keep it below what the X client consumes, or the X server swallows the memory)\n");
        fprintf(fd, "PASTE_RATE %u\n", (unsigned)System.pasteRate);
        fprintf(fd, "# Framebuffer keyboard (s85): guest layout for the paste and the symbolic typing\n");
        fprintf(fd, "# (host, us, us-mac, fr, fr-mac); KEY_INPUT physical (key positions) or symbolic (characters)\n");
        fprintf(fd, "KEYMAP %s\n", Fb_KeymapName(System.keymap));
        fprintf(fd, "KEY_INPUT %s\n", System.keySymbolic ? "symbolic" : "physical");

        fprintf(fd, "# Number of CPUs (1 to %d), applied at start-up and RESET. 1: standard MVME147. More: SMP controller at\n", SMP_MAX);
        fprintf(fd, "# FFFEA000, only CPU 0 runs until the guest starts the others (kernel with SMP support needed)\n");
        fprintf(fd, "NCPU %d\n", System.ncpu > 1 ? System.ncpu : 1);
        fprintf(fd, "# With several CPUs: 0 they run in turn, in one host thread (reproducible, no speed gain);\n");
        fprintf(fd, "# 1 each CPU has its host thread. The debugger always uses the turns\n");
        fprintf(fd, "SMP_THREADS %d\n", System.smpThreads ? 1 : 0);

        fprintf(fd, "# FPU model : 68881 or 68882 (FSAVE frame sizes)\n");
        fprintf(fd, "FPU %d\n", System.is68882 ? 68882 : 68881);

        fprintf(fd, "# Serial line speed (character timing, all 4 ports), 0 = instantaneous\n");
        fprintf(fd, "SERIAL_BAUD %u\n", System.serial_baud);

        fprintf(fd, "# Backspace <-> Delete\n");
        fprintf(fd, "CTRLH %d\n", System.ctrlH_del ? 1 : 0);

        fprintf(fd, "# Synchronize clock\n");
        fprintf(fd, "CLOCK %d\n", System.syncTime ? 1 : 0);

        fprintf(fd, "# Serials Pseudo/SDL/namedTTY\n");
        fprintf(fd, "SERIAL_A %d%d", System.TermA.isPseudo ? 1 : 0, System.TermA.isSDL ? 1 : 0);
        if (System.TermA.ptty[0]) fprintf(fd, "%s", System.TermA.ptty);
        fprintf(fd, "\n");
        fprintf(fd, "SERIAL_B %d%d", System.TermB.isPseudo ? 1 : 0, System.TermB.isSDL ? 1 : 0);
        if (System.TermB.ptty[0]) fprintf(fd, "%s", System.TermB.ptty);
        fprintf(fd, "\n");
        fprintf(fd, "SERIAL_C %d%d", System.TermC.isPseudo ? 1 : 0, System.TermC.isSDL ? 1 : 0);
        if (System.TermC.ptty[0]) fprintf(fd, "%s", System.TermC.ptty);
        fprintf(fd, "\n");
        fprintf(fd, "SERIAL_D %d%d", System.TermD.isPseudo ? 1 : 0, System.TermD.isSDL ? 1 : 0);
        if (System.TermD.ptty[0]) fprintf(fd, "%s", System.TermD.ptty);
        fprintf(fd, "\n");

        fprintf(fd, "# SCSI BUS devices\n");
        fprintf(fd, "SCSIBUS ");
        for (int lun = 0; lun < 7; lun++) {
            fprintf(fd, "%d", System.Io.ScsiLun[lun]);
        }
        fprintf(fd, "\n");
        fprintf(fd, "# Disk / CD-ROM images: 0 copy in RAM, 1 mapped on the file (disk read / write, CD-ROM read only); ignored for tapes\n");
        fprintf(fd, "SCSIMODE ");
        for (int lun = 0; lun < 7; lun++)
            fprintf(fd, "%d", System.scsiMmap[lun] ? 1 : 0);
        fprintf(fd, "\n");
        for (int lun = 0; lun < 7; lun++) {
            fprintf(fd, "# Scsi lun %d : file image\n", lun);
            if (Scsi_DeviceType(lun) == System.Io.ScsiLun[lun])
                fprintf(fd, "LUN%d %s\n", lun, Scsi_PathPtr(lun, true));
            else                                        // type changed in the UI: image chosen for the next start
                fprintf(fd, "LUN%d %s\n", lun, System.scsiNextPath[lun]);
        }
        
        fprintf(fd, "# Battery backed ram");
        for (int i = 0; i < 4096; i++) {
            if ((i % 256) == 0) {
                fprintf(fd, "\nBRAM%X ", i >> 8);
            }
            fprintf(fd, "%02X", System.Io.bram[i]);
        }
        fprintf(fd, "\n");
        fprintf(fd, "# End of config file\n");
        fclose(fd);
        if (System.configName != name)
            strncpy(System.configName, name, 1023);
        fprintf(stderr, "config %s saved\n", name);
        return true;
    }
    return false;
}

void System_Reset(void) {
    System.linuxRunning = false;
    Fb_Reset();
    Smp_Reset();                                    // s95: secondaries stopped
    Cpu30_Reset(CPU0);
    Lance_Reset();
    Scsi_Reset();
    // s80 / s82: Linux at reset, without 147Bug. s84: also in TRACE_MODE (Linux reference),
    // LINUX_BOOT now comes from the reference's configuration file
    if (System.linuxBoot || System.linuxBootOnce) {
        System.linuxBootOnce = false;
        Linux_DirectBoot();
    }
}

// full reset from the UI (RESET, memory size, FPU, Load Config): to be called with
// the emulation paused (System_Pause). The page caches (pointers into the old RAM)
// are flushed by Cpu30_Reset (Mmu30_AtcFlushAll).
void System_Restart(void) {
    Bus_LoadRoms();                                 // ROM_BANKx files changed by Load Config
    initSystem(System.size_ramIN, System.size_ramVMEL);
    Io_Patch();
    Io_Reset();                                     // PCC (including ABORT: pending NMI removed, otherwise taken
                                                    // right after the restart), VMEchip, SCC
    Pcc_PowerUp(System.puTest);                     // confidence test at restart if requested
    System_Reset();
}
